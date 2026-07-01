// SPDX-License-Identifier: 0BSD
//
// gc_model.h — the plugin's configuration data model.
//
// This is the in-memory shape of what the user edits in the config dialog and
// what gets persisted to config.json. It is plain C++ with no I/O and no host
// types, so the engine and the tests can use it directly. JSON load/save lives
// in gc_config (a separate translation unit); the Win32 dialog edits these
// structs and hands them to the JSON writer.
//
// Vocabulary:
//   * A Config holds an ordered list of Profiles.
//   * A Profile has a MatchRule (when does this profile apply to a file?), a
//     Mapping (how do memory addresses translate to file offsets?), and an
//     ordered list of ChecksumDef (what to check/correct).
//   * A ChecksumDef names an AlgoSpec, one or more Regions to cover, a Store
//     location (where the value is read/written), a VerifyMode and a
//     CorrectMode.

#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "gc_algorithms.h"   // AlgoSpec, AlgoKind

namespace gc {

// How a start address / store offset is expressed.
enum class AddrMode {
    FileOffset,     // value is a raw offset into the .bin
    MemoryAddress,  // value is a CPU address, translated via the profile Mapping
};

// One linear segment of the address↔offset mapping:
//   file_offset = memory_address - baseAddr + fileOff   (for addr in segment)
struct MapSegment {
    uint64_t baseAddr = 0;   // CPU address where this flash block begins
    uint64_t fileOff  = 0;   // file offset where that block sits in the .bin
    uint64_t size     = 0;   // length of the block in bytes
};
// A whole mapping is a list of segments. An EMPTY mapping means identity
// (memory address == file offset), which is exactly file-offset mode.
using Mapping = std::vector<MapSegment>;

// A contiguous span the checksum covers. A ChecksumDef may list several.
struct Region {
    AddrMode mode   = AddrMode::FileOffset;
    uint64_t start  = 0;     // file offset or memory address per `mode`
    uint64_t length = 0;     // bytes
};

// Where the checksum value lives in the file (read for verify, written for
// store-value correction).
struct StoreSpec {
    AddrMode mode      = AddrMode::FileOffset;
    uint64_t offset    = 0;
    int      width     = 32; // value width in bits (8/16/32)
    bool     bigEndian = false;
};

enum class VerifyMode {
    EqualStored,    // computed == value read from the store location
    EqualConstant,  // computed == constantTarget (Bosch-style fixed target)
    SumToZero,      // region (including stored value) reduces to zero
};

enum class CorrectMode {
    StoreValue,       // write the computed checksum to the store location
    CompensationWord, // adjust a comp word (sum/xor arithmetic) to hit target
    CrcSolve,         // GF(2)-solve a CRC patch word to hit target
};

struct ChecksumDef {
    std::string         name;                 // shown in the Checksum view
    AlgoSpec            algo;                  // algorithm + parameters
    std::vector<Region> regions;              // one or more covered spans
    StoreSpec           store;                 // value location
    VerifyMode          verify  = VerifyMode::EqualStored;
    uint64_t            constantTarget = 0;    // used when verify == EqualConstant
    CorrectMode         correct = CorrectMode::StoreValue;
    StoreSpec           compensation;          // patch word for Compensation/CrcSolve
    bool                excludeStoreFromRegion = true; // skip store bytes when summing
    bool                enabled = true;
};

// When does a profile apply to a given file?
struct MagicRule {
    uint64_t             offset = 0;
    std::vector<uint8_t> bytes;               // exact bytes expected at offset
};
struct MatchRule {
    uint64_t               sizeMin = 0;       // 0 = no minimum
    uint64_t               sizeMax = 0;       // 0 = no maximum
    std::vector<MagicRule> magics;            // all must match (AND)
    std::string            functionFilter;    // empty = any; else case-insensitive substring
};

struct Profile {
    std::string              name;
    MatchRule                match;
    Mapping                  mapping;
    std::vector<ChecksumDef> defs;
};

struct Config {
    int                  schemaVersion = 1;
    std::vector<Profile> profiles;
};

} // namespace gc
