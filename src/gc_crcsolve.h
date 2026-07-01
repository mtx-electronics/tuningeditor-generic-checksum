// SPDX-License-Identifier: 0BSD
//
// gc_crcsolve.h — solve for a "patch"/compensation word so that the CRC of a
// region equals a desired target.
//
// Why this exists: when you edit data inside a CRC-protected region you can't
// just store the new CRC if the firmware expects a *fixed* target value (or if
// the CRC word itself lives inside the protected region). Instead you reserve a
// few bytes (the "compensation word") and solve for the value that drags the
// CRC back to the target. CRC is affine over GF(2), so the patch bits relate to
// the CRC output by a linear system we can solve by Gaussian elimination.
//
// This generalizes the EDC17 plugin's fixed CRC-32 solver to any Rocksoft CRC
// (any width/poly/refin/refout/xorout) and any patch location/size, by
// *measuring* each patch bit's effect through the real CRC function — so all
// reflection/xor parameters are handled automatically.

#pragma once
#include <cstdint>
#include <cstddef>
#include "gc_algorithms.h"

namespace gc {

// Solve so that computeChecksum(spec, buf, len) == target, by choosing the
// `patchBytes` bytes at buf[patchOff..]. On success, writes the solved bytes
// into buf and returns true (the CRC now equals target). On failure (out of
// range, non-CRC spec, or no solution exists for this location) buf is left
// unchanged and the function returns false.
//
// patchBytes is typically width/8 (e.g. 4 for CRC-32); patchBytes*8 must be
// >= the CRC width for a solution to exist in general.
bool solveCrcPatch(const AlgoSpec &spec, uint8_t *buf, size_t len,
                   size_t patchOff, int patchBytes, uint64_t target);

} // namespace gc
