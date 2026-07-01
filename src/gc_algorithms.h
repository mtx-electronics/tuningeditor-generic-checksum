// SPDX-License-Identifier: 0BSD
//
// gc_algorithms.h — the checksum math for the generic-checksum example plugin.
//
// Everything here is plain, dependency-free C++17: no Qt, no Windows, no host
// headers.  That is deliberate — the math is the part you most want to unit
// test in isolation, and keeping it standalone makes the example easy to read.
//
// Supported families (v1):
//   * Sum      — additive sum of byte- or word-sized elements, width 8/16/32,
//                optional two's-complement (so the region sums to zero).
//   * Xor      — xor of byte- or word-sized elements, width 8/16/32.
//   * Crc      — a single generic engine driven by the Rocksoft model
//                (width, poly, init, refin, refout, xorout). Named presets on
//                top reproduce the common standard CRCs.
//   * Fletcher — Fletcher-16 / Fletcher-32.
//   * Adler32  — Adler-32 (RFC 1950).
//
// CRC-64 is intentionally out of scope for v1.

#pragma once
#include <cstdint>
#include <cstddef>
#include <string>

namespace gc {

enum class AlgoKind {
    Sum,
    Xor,
    Crc,
    Fletcher,
    Adler32,
};

// A fully-parameterized checksum specification.  One AlgoSpec describes exactly
// how to turn a byte span into a checksum value.  Not every field applies to
// every kind; the irrelevant ones are simply ignored (documented per field).
struct AlgoSpec {
    AlgoKind kind = AlgoKind::Crc;

    // Result width in bits. Sum/Xor: 8/16/32. Crc: 8/16/32. Fletcher: 16 or 32.
    // Adler32: always 32 (the field is ignored).
    int width = 32;

    // ── CRC (Rocksoft model) ────────────────────────────────────────────────
    uint64_t poly   = 0x04C11DB7;   // generator polynomial (normal, MSB-first form)
    uint64_t init   = 0xFFFFFFFFu;  // initial register value
    bool     refIn  = true;         // reflect each input byte
    bool     refOut = true;         // reflect the final register
    uint64_t xorOut = 0xFFFFFFFFu;  // value XORed into the final register

    // ── Sum / Xor ───────────────────────────────────────────────────────────
    bool wordWise       = false;    // false: byte elements; true: width-sized words
    bool bigEndian      = false;    // word byte-order when wordWise
    bool twosComplement = false;    // Sum only: return (-sum) so the region zero-sums

    // Equality helper (used by the host to detect config changes, etc.).
    bool operator==(const AlgoSpec &o) const;
    bool operator!=(const AlgoSpec &o) const { return !(*this == o); }
};

// Compute the checksum of [data, data+len) under `spec`.
// The result is masked to `spec.width` bits (Adler32 always 32).
uint64_t computeChecksum(const AlgoSpec &spec, const uint8_t *data, size_t len);

// Look up a named preset (case-insensitive). On success fills *out and returns
// true. Recognized names include the common CRCs plus "ADLER-32" and the
// Fletcher variants. Unknown names return false and leave *out untouched.
bool presetByName(const std::string &name, AlgoSpec *out);

// Number of built-in presets, and the i-th preset's canonical name (for UIs
// that want to populate a dropdown). Returns nullptr when i is out of range.
int         presetCount();
const char *presetName(int i);

// A human-readable label for a spec: the preset name if it matches one exactly
// (e.g. "CRC-32"), otherwise a synthesized description (e.g.
// "CRC-16 poly=0x1021"). Used for the host's algo_name display field.
std::string algoLabel(const AlgoSpec &spec);

} // namespace gc
