// SPDX-License-Identifier: 0BSD
//
// gc_config.h — load/save the Config model to/from config.json.
//
// Layout choices (see gc_json.h): enums are lowercase strings; wide integers
// (addresses, polynomials, targets) are strings like "0x80000000" so the file
// is readable and lossless; small counts (width) are plain JSON numbers.
// Missing fields fall back to the struct defaults, so partial/older files load.

#pragma once
#include <string>
#include "gc_model.h"

namespace gc {

// Parse config.json text into *out. Returns false (with *err set) on JSON
// syntax errors. Unknown/missing fields are tolerated (defaults applied).
bool loadConfig(const std::string &jsonText, Config *out, std::string *err = nullptr);

// Serialize a Config to pretty-printed JSON.
std::string saveConfig(const Config &cfg);

} // namespace gc
