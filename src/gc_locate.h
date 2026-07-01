// SPDX-License-Identifier: 0BSD
//
// gc_locate.h — address↔offset mapping and profile matching.
//
// These two jobs are what let the plugin work on "many" files:
//   * Mapping resolves a memory address (what the firmware's checksum table
//     records) to a file offset (where the byte actually is in the .bin).
//     An empty mapping is the identity — i.e. plain file-offset mode.
//   * Matching decides which Profile applies to a given file, by size and/or
//     magic bytes at an offset and/or a function-name filter.

#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include "gc_model.h"

namespace gc {

// Translate a CPU address to a file offset using `m`. Returns false if the
// address falls outside every segment. An empty mapping is identity.
bool addrToOffset(const Mapping &m, uint64_t addr, uint64_t *outOff);

// Inverse: file offset → CPU address. Empty mapping is identity.
bool offsetToAddr(const Mapping &m, uint64_t off, uint64_t *outAddr);

// Resolve a Region to a concrete file span [outOff, outOff+region.length).
// Applies the mapping for MemoryAddress regions; identity for FileOffset.
// Returns false if unmapped or if the span would run past fileLen.
bool resolveRegion(const Region &r, const Mapping &m, size_t fileLen,
                   uint64_t *outOff, uint64_t *outLen);

// Same for a StoreSpec's offset (a single point; width/8 bytes must fit).
bool resolveStore(const StoreSpec &s, const Mapping &m, size_t fileLen,
                  uint64_t *outOff);

// Does profile `match` apply to this file? `function` is the section/function
// name the host supplied (may be empty). Case-insensitive substring for the
// function filter; exact bytes for magics; inclusive size bounds.
bool profileMatches(const MatchRule &match, const uint8_t *data, size_t len,
                    const std::string &function);

} // namespace gc
