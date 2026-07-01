// SPDX-License-Identifier: 0BSD
//
// gc_crcsolve.cpp — see gc_crcsolve.h.
//
// Method (linear algebra over GF(2)):
//   Let B(buf) be the CRC with the patch bits all zero. For each patch bit i,
//   flipping only that bit changes the CRC by a fixed vector L(e_i) =
//   CRC(buf with bit i set) XOR B — this is constant because CRC is affine.
//   So the CRC with an arbitrary patch x is  B XOR (XOR over set bits i of L_i).
//   We want that to equal `target`, i.e.  XOR_i L_i == target XOR B.
//   Build a GF(2) "XOR basis" from the columns L_i (carrying provenance = which
//   patch bits combined to make each basis vector), then reduce (target XOR B)
//   against the basis; the accumulated provenance is the solution x.
//
// Cost is O(width * len) CRC passes — fine for a one-shot correction; a
// throughput-sensitive plugin would instead derive L_i analytically.

#include "gc_crcsolve.h"
#include <vector>
#include <cstring>

namespace gc {

namespace {

void setBit(uint8_t *buf, size_t off, int bit) { buf[off + bit / 8] |= uint8_t(1u << (bit % 8)); }
void clrBit(uint8_t *buf, size_t off, int bit) { buf[off + bit / 8] &= uint8_t(~(1u << (bit % 8))); }
void putBit(uint8_t *buf, size_t off, int bit, int v)
{
    if (v) setBit(buf, off, bit); else clrBit(buf, off, bit);
}

} // namespace

bool solveCrcPatch(const AlgoSpec &spec, uint8_t *buf, size_t len,
                   size_t patchOff, int patchBytes, uint64_t target)
{
    if (spec.kind != AlgoKind::Crc) return false;
    if (!buf || patchBytes <= 0)    return false;
    if (patchOff + size_t(patchBytes) > len) return false;

    const int width    = spec.width;
    const int patchBits = patchBytes * 8;
    if (width <= 0 || width > 64) return false;

    // Preserve the original patch bytes so we can restore on failure.
    std::vector<uint8_t> saved(buf + patchOff, buf + patchOff + patchBytes);

    // 1. Base CRC with the patch zeroed.
    std::memset(buf + patchOff, 0, patchBytes);
    const uint64_t base = computeChecksum(spec, buf, len);

    // 2. Column L_i for each patch bit, and fold straight into an XOR basis.
    //    basis[p] holds (value whose highest set bit is p, provenance over
    //    patch bits). provenance is up to patchBits wide (<= 64).
    std::vector<uint64_t> basisVal(width, 0), basisProv(width, 0);
    for (int i = 0; i < patchBits; ++i) {
        setBit(buf, patchOff, i);
        uint64_t v = computeChecksum(spec, buf, len) ^ base;   // L_i
        clrBit(buf, patchOff, i);
        uint64_t prov = (uint64_t(1) << i);
        for (int p = width - 1; p >= 0; --p) {
            if (!((v >> p) & 1)) continue;
            if (!basisVal[p]) { basisVal[p] = v; basisProv[p] = prov; break; }
            v ^= basisVal[p]; prov ^= basisProv[p];
        }
        // v reduced to 0 → linearly dependent column, nothing to add.
    }

    // 3. Reduce (target XOR base) against the basis; accumulate provenance = x.
    uint64_t cur = (target ^ base) & ((width >= 64) ? ~uint64_t(0) : ((uint64_t(1) << width) - 1));
    uint64_t x   = 0;
    for (int p = width - 1; p >= 0; --p) {
        if (!((cur >> p) & 1)) continue;
        if (!basisVal[p]) {                 // a required bit no column can clear
            std::memcpy(buf + patchOff, saved.data(), patchBytes);
            return false;                   // unsolvable at this location
        }
        cur ^= basisVal[p];
        x   ^= basisProv[p];
    }

    // 4. Write the solution bits and verify.
    for (int i = 0; i < patchBits; ++i)
        putBit(buf, patchOff, i, int((x >> i) & 1));

    if (computeChecksum(spec, buf, len) != (target & ((width >= 64) ? ~uint64_t(0)
                                                       : ((uint64_t(1) << width) - 1)))) {
        std::memcpy(buf + patchOff, saved.data(), patchBytes);   // shouldn't happen
        return false;
    }
    return true;
}

} // namespace gc
