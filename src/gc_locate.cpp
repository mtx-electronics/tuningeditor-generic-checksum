// SPDX-License-Identifier: 0BSD
//
// gc_locate.cpp — see gc_locate.h.

#include "gc_locate.h"
#include <cctype>
#include <cstring>

namespace gc {

namespace {

std::string lower(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool inRange(uint64_t v, uint64_t lo, uint64_t size) { return v >= lo && v < lo + size; }

} // namespace

bool addrToOffset(const Mapping &m, uint64_t addr, uint64_t *outOff)
{
    if (m.empty()) { if (outOff) *outOff = addr; return true; }   // identity
    for (const MapSegment &s : m) {
        if (s.size && inRange(addr, s.baseAddr, s.size)) {
            if (outOff) *outOff = addr - s.baseAddr + s.fileOff;
            return true;
        }
    }
    return false;
}

bool offsetToAddr(const Mapping &m, uint64_t off, uint64_t *outAddr)
{
    if (m.empty()) { if (outAddr) *outAddr = off; return true; }   // identity
    for (const MapSegment &s : m) {
        if (s.size && inRange(off, s.fileOff, s.size)) {
            if (outAddr) *outAddr = off - s.fileOff + s.baseAddr;
            return true;
        }
    }
    return false;
}

bool resolveRegion(const Region &r, const Mapping &m, size_t fileLen,
                   uint64_t *outOff, uint64_t *outLen)
{
    uint64_t off = 0;
    if (r.mode == AddrMode::FileOffset) off = r.start;
    else if (!addrToOffset(m, r.start, &off)) return false;

    if (off > fileLen || r.length > fileLen - off) return false;   // overflow-safe bound
    if (outOff) *outOff = off;
    if (outLen) *outLen = r.length;
    return true;
}

bool resolveStore(const StoreSpec &s, const Mapping &m, size_t fileLen, uint64_t *outOff)
{
    uint64_t off = 0;
    if (s.mode == AddrMode::FileOffset) off = s.offset;
    else if (!addrToOffset(m, s.offset, &off)) return false;

    const uint64_t bytes = uint64_t(s.width) / 8;
    if (off > fileLen || bytes > fileLen - off) return false;
    if (outOff) *outOff = off;
    return true;
}

bool profileMatches(const MatchRule &match, const uint8_t *data, size_t len,
                    const std::string &function)
{
    if (match.sizeMin && len < match.sizeMin) return false;
    if (match.sizeMax && len > match.sizeMax) return false;

    for (const MagicRule &mg : match.magics) {
        if (mg.bytes.empty()) continue;
        if (mg.offset + mg.bytes.size() > len) return false;
        if (std::memcmp(data + mg.offset, mg.bytes.data(), mg.bytes.size()) != 0)
            return false;
    }

    if (!match.functionFilter.empty()) {
        if (lower(function).find(lower(match.functionFilter)) == std::string::npos)
            return false;
    }
    return true;
}

} // namespace gc
