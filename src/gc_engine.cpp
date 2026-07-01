// SPDX-License-Identifier: 0BSD
//
// gc_engine.cpp — see gc_engine.h.

#include "gc_engine.h"
#include "gc_algorithms.h"
#include "gc_crcsolve.h"
#include "gc_locate.h"
#include <cstring>

namespace gc {

namespace {

uint64_t widthMask(int width)
{
    if (width >= 64) return ~uint64_t(0);
    return (uint64_t(1) << width) - 1;
}

uint64_t readValue(const uint8_t *data, uint64_t off, int width, bool bigEndian)
{
    const int bytes = width / 8;
    uint64_t v = 0;
    if (bigEndian) for (int i = 0; i < bytes; ++i) v = (v << 8) | data[off + i];
    else           for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | data[off + i];
    return v;
}

void writeValue(uint8_t *data, uint64_t off, int width, bool bigEndian, uint64_t v)
{
    const int bytes = width / 8;
    if (bigEndian) for (int i = bytes - 1; i >= 0; --i) { data[off + i] = uint8_t(v & 0xFF); v >>= 8; }
    else           for (int i = 0; i < bytes; ++i)       { data[off + i] = uint8_t(v & 0xFF); v >>= 8; }
}

// Build a contiguous buffer of all region bytes (in listed order). If
// zeroLen > 0, any byte whose file offset lies in [zeroOff, zeroOff+zeroLen) is
// copied as zero. Returns false if any region fails to resolve.
bool assembleRegions(const ChecksumDef &def, const Mapping &map,
                     const uint8_t *data, size_t len,
                     uint64_t zeroOff, uint64_t zeroLen,
                     std::vector<uint8_t> *out)
{
    out->clear();
    for (const Region &r : def.regions) {
        uint64_t off = 0, rlen = 0;
        if (!resolveRegion(r, map, len, &off, &rlen)) return false;
        for (uint64_t i = 0; i < rlen; ++i) {
            const uint64_t fo = off + i;
            const bool zero = zeroLen && fo >= zeroOff && fo < zeroOff + zeroLen;
            out->push_back(zero ? 0 : data[fo]);
        }
    }
    return true;
}

// Locate the compensation word inside the assembled buffer (so the CRC solver
// can patch it). Returns the index within the assembled buffer, or -1.
long long compIndexInAssembly(const ChecksumDef &def, const Mapping &map, size_t len,
                              uint64_t compFileOff)
{
    long long idx = 0;
    for (const Region &r : def.regions) {
        uint64_t off = 0, rlen = 0;
        if (!resolveRegion(r, map, len, &off, &rlen)) return -1;
        if (compFileOff >= off && compFileOff < off + rlen)
            return idx + static_cast<long long>(compFileOff - off);
        idx += static_cast<long long>(rlen);
    }
    return -1;
}

} // namespace

const Profile *selectProfile(const Config &cfg, const uint8_t *data, size_t len,
                             const std::string &function)
{
    for (const Profile &p : cfg.profiles)
        if (profileMatches(p.match, data, len, function))
            return &p;
    return nullptr;
}

static DefResult evalDef(const Profile &prof, const ChecksumDef &def,
                         const uint8_t *data, size_t len)
{
    DefResult dr;
    dr.name      = def.name;
    dr.algoLabel = algoLabel(def.algo);
    dr.valueBits = (def.algo.kind == AlgoKind::Adler32) ? 32 : def.algo.width;
    if (def.regions.size() > 1)
        dr.note = "multi-region (" + std::to_string(def.regions.size()) + " spans)";

    // Resolve display offsets/addresses for the first region.
    if (!def.regions.empty()) {
        uint64_t off = 0, rlen = 0;
        if (resolveRegion(def.regions.front(), prof.mapping, len, &off, &rlen)) {
            dr.regionStartOff = off; dr.regionEndOff = off + rlen;
            uint64_t a0 = 0, a1 = 0;
            offsetToAddr(prof.mapping, off, &a0);
            offsetToAddr(prof.mapping, off + (rlen ? rlen - 1 : 0), &a1);
            dr.regionStartAddr = a0; dr.regionEndAddr = a1;
        }
    }

    // Resolve store location.
    uint64_t storeOff = 0;
    const bool haveStore = resolveStore(def.store, prof.mapping, len, &storeOff);
    dr.storeOff = storeOff;

    // Decide whether to zero the store bytes while computing (EqualStored only).
    uint64_t zeroOff = 0, zeroLen = 0;
    if (def.verify == VerifyMode::EqualStored && def.excludeStoreFromRegion && haveStore) {
        zeroOff = storeOff; zeroLen = uint64_t(def.store.width) / 8;
    }

    std::vector<uint8_t> buf;
    if (!assembleRegions(def, prof.mapping, data, len, zeroOff, zeroLen, &buf)) {
        dr.resolved = false;
        dr.note = dr.note.empty() ? "region/store unmapped" : dr.note + "; unmapped";
        return dr;
    }
    dr.resolved = true;

    const uint64_t mask = widthMask(def.algo.kind == AlgoKind::Adler32 ? 32 : def.algo.width);
    dr.computed = computeChecksum(def.algo, buf.data(), buf.size()) & mask;

    switch (def.verify) {
        case VerifyMode::EqualStored:
            if (!haveStore) { dr.note += dr.note.empty() ? "store unmapped" : "; store unmapped"; return dr; }
            dr.target = readValue(data, storeOff, def.store.width, def.store.bigEndian)
                        & widthMask(def.store.width);
            dr.valid  = (dr.computed == (dr.target & mask));
            break;
        case VerifyMode::EqualConstant:
            dr.target = def.constantTarget & mask;
            dr.valid  = (dr.computed == dr.target);
            break;
        case VerifyMode::SumToZero:
            dr.target = 0;
            dr.valid  = (dr.computed == 0);
            break;
    }
    return dr;
}

EngineResult analyze(const Config &cfg, const uint8_t *data, size_t len,
                     const std::string &function)
{
    EngineResult res;
    const Profile *prof = selectProfile(cfg, data, len, function);
    if (!prof) return res;          // matched stays false
    res.matched = true;
    res.profileName = prof->name;
    for (const ChecksumDef &def : prof->defs) {
        if (!def.enabled) continue;
        res.defs.push_back(evalDef(*prof, def, data, len));
    }
    return res;
}

bool correctDef(const Profile &prof, const ChecksumDef &def,
                uint8_t *data, size_t len, std::string *note)
{
    const uint64_t mask = widthMask(def.algo.kind == AlgoKind::Adler32 ? 32 : def.algo.width);

    auto setNote = [&](const std::string &s) { if (note) *note = s; };

    switch (def.correct) {

    case CorrectMode::StoreValue: {
        uint64_t storeOff = 0;
        if (!resolveStore(def.store, prof.mapping, len, &storeOff)) { setNote("store unmapped"); return false; }
        uint64_t zeroOff = 0, zeroLen = 0;
        if (def.excludeStoreFromRegion) { zeroOff = storeOff; zeroLen = uint64_t(def.store.width)/8; }
        std::vector<uint8_t> buf;
        if (!assembleRegions(def, prof.mapping, data, len, zeroOff, zeroLen, &buf)) { setNote("region unmapped"); return false; }
        const uint64_t cs = computeChecksum(def.algo, buf.data(), buf.size()) & mask;
        writeValue(data, storeOff, def.store.width, def.store.bigEndian, cs);
        return true;   // by construction the stored value now matches
    }

    case CorrectMode::CompensationWord: {
        // Target the verify mode requires.
        const uint64_t target = (def.verify == VerifyMode::EqualConstant)
                                    ? (def.constantTarget & mask) : 0;
        uint64_t compOff = 0;
        if (!resolveStore(def.compensation, prof.mapping, len, &compOff)) { setNote("comp word unmapped"); return false; }
        // Current checksum over the region as-is.
        std::vector<uint8_t> buf;
        if (!assembleRegions(def, prof.mapping, data, len, 0, 0, &buf)) { setNote("region unmapped"); return false; }
        const uint64_t cur = computeChecksum(def.algo, buf.data(), buf.size()) & mask;
        const uint64_t curComp = readValue(data, compOff, def.compensation.width, def.compensation.bigEndian)
                                 & widthMask(def.compensation.width);
        uint64_t newComp = curComp;
        if (def.algo.kind == AlgoKind::Sum)
            newComp = (curComp + ((target - cur) & mask)) & widthMask(def.compensation.width);
        else if (def.algo.kind == AlgoKind::Xor)
            newComp = (curComp ^ (cur ^ target)) & widthMask(def.compensation.width);
        else { setNote("compensation only supports Sum/Xor"); return false; }
        writeValue(data, compOff, def.compensation.width, def.compensation.bigEndian, newComp);
        // Verify after.
        assembleRegions(def, prof.mapping, data, len, 0, 0, &buf);
        const bool ok = (computeChecksum(def.algo, buf.data(), buf.size()) & mask) == target;
        if (!ok) setNote("compensation did not converge (try word-wise sum/xor)");
        return ok;
    }

    case CorrectMode::CrcSolve: {
        if (def.algo.kind != AlgoKind::Crc) { setNote("CrcSolve requires a CRC algorithm"); return false; }
        const uint64_t target = (def.verify == VerifyMode::EqualConstant)
                                    ? (def.constantTarget & mask) : 0;
        uint64_t compOff = 0;
        if (!resolveStore(def.compensation, prof.mapping, len, &compOff)) { setNote("comp word unmapped"); return false; }
        const int compBytes = def.compensation.width / 8;
        const long long idx = compIndexInAssembly(def, prof.mapping, len, compOff);
        if (idx < 0) { setNote("comp word not inside region"); return false; }

        // Assemble, solve on the assembly, then copy the solved comp bytes back.
        std::vector<uint8_t> buf;
        if (!assembleRegions(def, prof.mapping, data, len, 0, 0, &buf)) { setNote("region unmapped"); return false; }
        if (size_t(idx) + compBytes > buf.size()) { setNote("comp word spans region edge"); return false; }
        if (!solveCrcPatch(def.algo, buf.data(), buf.size(), size_t(idx), compBytes, target)) {
            setNote("CRC solve failed at this location");
            return false;
        }
        std::memcpy(data + compOff, buf.data() + idx, compBytes);
        return true;
    }
    }
    return false;
}

} // namespace gc
