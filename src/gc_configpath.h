// SPDX-License-Identifier: 0BSD
//
// gc_configpath.h — where the plugin reads/writes its config.json.
//
// te_analyze / te_correct are not handed a directory (only te_plugin_configure
// is), so the plugin derives a deterministic location itself. Resolution order:
//   1. Environment variable TE_GENERIC_CHECKSUM_CONFIG — a full path to a
//      config.json. Handy for tests/CI and power users.
//   2. The OS per-user location, matching what the host passes to configure:
//        Windows: %USERPROFILE%\Documents\TuningEditor\PluginSettings\generic-checksum
//        POSIX:   $HOME/Documents/TuningEditor/PluginSettings/generic-checksum
//      (POSIX is provided so the example builds and tests off-Windows; the
//      shipped plugin is Windows-only.)

#pragma once
#include <string>

namespace gc {

std::string configDir();    // directory, no trailing separator
std::string configFile();   // configDir() + separator + "config.json"

} // namespace gc
