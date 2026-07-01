// SPDX-License-Identifier: 0BSD
//
// gc_engine.h — the heart that turns a Config + a firmware image into checksum
// results, and applies corrections. No Qt, no host ABI, no Windows: just the
// model plus the algorithm/solver/mapping modules. That keeps it unit-testable
// and makes the ABI glue in generic_checksum_plugin.cpp a thin marshalling
// layer.
//
// Verify semantics by mode:
//   EqualStored   — checksum over the region(s) must equal the value read from
//                   the store location. If the store location is inside a
//                   region and excludeStoreFromRegion is set, those bytes are
//                   treated as zero while computing (so storing the result is
//                   self-consistent).
//   EqualConstant — checksum over the region(s), AS-IS, must equal
//                   constantTarget. A compensation word inside the region is
//                   part of the input.
//   SumToZero     — checksum over the region(s), AS-IS, must equal zero.
//
// Correction semantics by mode:
//   StoreValue       — write the computed checksum to the store location.
//   CompensationWord — adjust the compensation word so a Sum/Xor hits the
//                      target (assumes the comp word contributes its full value,
//                      i.e. word-wise). Always verified afterwards.
//   CrcSolve         — GF(2)-solve the compensation word so the CRC hits the
//                      target. Always verified afterwards.

#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include "gc_model.h"

namespace gc {

// Result of evaluating one ChecksumDef against an image.
struct DefResult {
    std::string name;          // definition name (display)
    std::string algoLabel;     // e.g. "CRC-32"
    int         valueBits = 32;

    bool     resolved = false; // regions/store mapped within the file
    bool     valid    = false; // checksum currently satisfies its verify mode
    uint64_t computed = 0;     // checksum we computed over the region(s)
    uint64_t target   = 0;     // what it must equal (stored value or constant or 0)

    // For display (host shows CPU addresses where available).
    uint64_t regionStartAddr = 0, regionEndAddr = 0;  // first region, as addresses
    uint64_t regionStartOff  = 0, regionEndOff  = 0;  // first region, as file offsets
    uint64_t storeOff = 0;
    std::string note;          // multi-region info, mapping errors, etc.
};

struct EngineResult {
    bool        matched = false;   // a profile matched the file
    std::string profileName;
    std::vector<DefResult> defs;
};

// Pick the first profile whose match rule applies (nullptr if none).
const Profile *selectProfile(const Config &cfg, const uint8_t *data, size_t len,
                             const std::string &function);

// Evaluate every enabled definition of the matching profile (read-only).
EngineResult analyze(const Config &cfg, const uint8_t *data, size_t len,
                     const std::string &function);

// Apply the correction for one definition in place. Returns true if, after
// correction, the definition verifies. `prof` supplies the address mapping.
bool correctDef(const Profile &prof, const ChecksumDef &def,
                uint8_t *data, size_t len, std::string *note = nullptr);

} // namespace gc
