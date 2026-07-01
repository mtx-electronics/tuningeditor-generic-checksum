// SPDX-License-Identifier: 0BSD
//
// gc_algorithms.cpp — implementation of the checksum families.
//
// The CRC is a textbook bit-by-bit Rocksoft implementation: correctness over
// speed, since clarity matters more than throughput for an example (a real
// high-volume plugin would build a 256-entry table from these same parameters).

#include "gc_algorithms.h"

#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace gc {

// ── small bit helpers ───────────────────────────────────────────────────────
namespace {

uint64_t widthMask(int width)
{
    if (width >= 64) return ~uint64_t(0);
    return (uint64_t(1) << width) - 1;
}

uint8_t reflect8(uint8_t b)
{
    b = static_cast<uint8_t>(((b & 0xF0) >> 4) | ((b & 0x0F) << 4));
    b = static_cast<uint8_t>(((b & 0xCC) >> 2) | ((b & 0x33) << 2));
    b = static_cast<uint8_t>(((b & 0xAA) >> 1) | ((b & 0x55) << 1));
    return b;
}

uint64_t reflectN(uint64_t v, int width)
{
    uint64_t r = 0;
    for (int i = 0; i < width; ++i) {
        r = (r << 1) | (v & 1);
        v >>= 1;
    }
    return r;
}

// Read one width-sized little/big-endian word at data[i..]. Caller guarantees
// that the element is fully in range.
uint64_t readWord(const uint8_t *data, size_t i, int bytes, bool bigEndian)
{
    uint64_t v = 0;
    if (bigEndian)
        for (int k = 0; k < bytes; ++k) v = (v << 8) | data[i + k];
    else
        for (int k = bytes - 1; k >= 0; --k) v = (v << 8) | data[i + k];
    return v;
}

} // namespace

// ── CRC (generic Rocksoft, bit-by-bit) ──────────────────────────────────────
static uint64_t crc(const AlgoSpec &s, const uint8_t *data, size_t len)
{
    const int      width = s.width;
    const uint64_t mask  = widthMask(width);
    const uint64_t top   = uint64_t(1) << (width - 1);
    uint64_t       reg   = s.init & mask;

    for (size_t n = 0; n < len; ++n) {
        uint8_t b = data[n];
        if (s.refIn) b = reflect8(b);
        // Align the byte to the top of the register (width >= 8).
        reg ^= (uint64_t(b) << (width - 8)) & mask;
        for (int k = 0; k < 8; ++k) {
            if (reg & top) reg = ((reg << 1) ^ s.poly) & mask;
            else           reg = (reg << 1) & mask;
        }
    }
    if (s.refOut) reg = reflectN(reg, width);
    return (reg ^ s.xorOut) & mask;
}

// ── Sum / Xor over byte- or word-sized elements ─────────────────────────────
static uint64_t sumOrXor(const AlgoSpec &s, const uint8_t *data, size_t len, bool isXor)
{
    const uint64_t mask  = widthMask(s.width);
    const int      bytes = s.wordWise ? (s.width / 8) : 1;
    uint64_t       acc   = 0;

    if (bytes <= 1) {
        for (size_t n = 0; n < len; ++n)
            acc = isXor ? (acc ^ data[n]) : (acc + data[n]);
    } else {
        size_t n = 0;
        for (; n + bytes <= len; n += bytes) {
            const uint64_t w = readWord(data, n, bytes, s.bigEndian);
            acc = isXor ? (acc ^ w) : (acc + w);
        }
        // Trailing bytes (region not a whole number of words): fold in as-is.
        for (; n < len; ++n)
            acc = isXor ? (acc ^ data[n]) : (acc + data[n]);
    }
    acc &= mask;
    if (!isXor && s.twosComplement)
        acc = (~acc + 1) & mask;   // negate → region + checksum == 0
    return acc;
}

// ── Fletcher 16 / 32 ─────────────────────────────────────────────────────────
static uint64_t fletcher(const AlgoSpec &s, const uint8_t *data, size_t len)
{
    if (s.width == 16) {
        // Fletcher-16: byte elements, modulo 255.
        uint32_t s1 = 0, s2 = 0;
        for (size_t n = 0; n < len; ++n) {
            s1 = (s1 + data[n]) % 255;
            s2 = (s2 + s1) % 255;
        }
        return (uint64_t(s2) << 8) | s1;
    }
    // Fletcher-32: 16-bit little-endian word elements, modulo 65535.
    uint32_t s1 = 0, s2 = 0;
    size_t n = 0;
    for (; n + 2 <= len; n += 2) {
        const uint32_t w = uint32_t(data[n]) | (uint32_t(data[n + 1]) << 8);
        s1 = (s1 + w) % 65535;
        s2 = (s2 + s1) % 65535;
    }
    if (n < len) {                       // odd trailing byte
        s1 = (s1 + data[n]) % 65535;
        s2 = (s2 + s1) % 65535;
    }
    return (uint64_t(s2) << 16) | s1;
}

// ── Adler-32 (RFC 1950) ──────────────────────────────────────────────────────
static uint64_t adler32(const uint8_t *data, size_t len)
{
    const uint32_t MOD = 65521;
    uint32_t a = 1, b = 0;
    for (size_t n = 0; n < len; ++n) {
        a = (a + data[n]) % MOD;
        b = (b + a) % MOD;
    }
    return (uint64_t(b) << 16) | a;
}

uint64_t computeChecksum(const AlgoSpec &spec, const uint8_t *data, size_t len)
{
    if (!data && len) return 0;
    switch (spec.kind) {
        case AlgoKind::Sum:      return sumOrXor(spec, data, len, /*isXor=*/false);
        case AlgoKind::Xor:      return sumOrXor(spec, data, len, /*isXor=*/true);
        case AlgoKind::Crc:      return crc(spec, data, len);
        case AlgoKind::Fletcher: return fletcher(spec, data, len);
        case AlgoKind::Adler32:  return adler32(data, len);
    }
    return 0;
}

bool AlgoSpec::operator==(const AlgoSpec &o) const
{
    return kind == o.kind && width == o.width && poly == o.poly && init == o.init
        && refIn == o.refIn && refOut == o.refOut && xorOut == o.xorOut
        && wordWise == o.wordWise && bigEndian == o.bigEndian
        && twosComplement == o.twosComplement;
}

// ── Named presets ────────────────────────────────────────────────────────────
namespace {

struct Preset { const char *name; AlgoSpec spec; };

// Parameters are the canonical Rocksoft values for each standard CRC, plus the
// non-CRC families. Verified against the standard "123456789" check vectors.
const std::array<Preset, 12> kPresets = {{
    { "CRC-8",              { AlgoKind::Crc,  8, 0x07,       0x00,       false, false, 0x00 } },
    { "CRC-16/CCITT-FALSE", { AlgoKind::Crc, 16, 0x1021,     0xFFFF,     false, false, 0x0000 } },
    { "CRC-16/XMODEM",      { AlgoKind::Crc, 16, 0x1021,     0x0000,     false, false, 0x0000 } },
    { "CRC-16/MODBUS",      { AlgoKind::Crc, 16, 0x8005,     0xFFFF,     true,  true,  0x0000 } },
    { "CRC-16/ARC",         { AlgoKind::Crc, 16, 0x8005,     0x0000,     true,  true,  0x0000 } },
    { "CRC-32",             { AlgoKind::Crc, 32, 0x04C11DB7, 0xFFFFFFFF, true,  true,  0xFFFFFFFF } },
    { "CRC-32/BZIP2",       { AlgoKind::Crc, 32, 0x04C11DB7, 0xFFFFFFFF, false, false, 0xFFFFFFFF } },
    { "CRC-32C",            { AlgoKind::Crc, 32, 0x1EDC6F41, 0xFFFFFFFF, true,  true,  0xFFFFFFFF } },
    { "ADLER-32",           { AlgoKind::Adler32, 32 } },
    { "FLETCHER-16",        { AlgoKind::Fletcher, 16 } },
    { "FLETCHER-32",        { AlgoKind::Fletcher, 32 } },
    { "SUM-32",             { AlgoKind::Sum, 32 } },
}};

std::string upper(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

bool presetByName(const std::string &name, AlgoSpec *out)
{
    const std::string key = upper(name);
    for (const Preset &p : kPresets)
        if (upper(p.name) == key) { if (out) *out = p.spec; return true; }
    return false;
}

int         presetCount()       { return static_cast<int>(kPresets.size()); }
const char *presetName(int i)
{
    return (i >= 0 && i < presetCount()) ? kPresets[i].name : nullptr;
}

std::string algoLabel(const AlgoSpec &spec)
{
    // Exact preset match → its canonical name.
    for (const Preset &p : kPresets)
        if (p.spec == spec) return std::string(p.name);

    // Otherwise synthesize a short description.
    char buf[96];
    switch (spec.kind) {
        case AlgoKind::Crc:
            std::snprintf(buf, sizeof buf, "CRC-%d poly=0x%llX%s%s", spec.width,
                          (unsigned long long)spec.poly,
                          spec.refIn ? " refin" : "", spec.refOut ? " refout" : "");
            break;
        case AlgoKind::Sum:
            std::snprintf(buf, sizeof buf, "SUM-%d%s%s", spec.width,
                          spec.wordWise ? " word" : " byte",
                          spec.twosComplement ? " 2c" : "");
            break;
        case AlgoKind::Xor:
            std::snprintf(buf, sizeof buf, "XOR-%d%s", spec.width,
                          spec.wordWise ? " word" : " byte");
            break;
        case AlgoKind::Fletcher:
            std::snprintf(buf, sizeof buf, "FLETCHER-%d", spec.width); break;
        case AlgoKind::Adler32:
            std::snprintf(buf, sizeof buf, "ADLER-32"); break;
    }
    return std::string(buf);
}

} // namespace gc
