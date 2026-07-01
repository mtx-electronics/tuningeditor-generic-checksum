// SPDX-License-Identifier: 0BSD
//
// skeleton_plugin.cpp — the smallest TuningEditor plugin that loads cleanly.
//
// It implements only the six mandatory exports and recognizes nothing (every
// te_analyze returns TE_ERR_NOT_RECOGNIZED). Copy this file, change the
// descriptor, and start filling in te_analyze / te_correct. See
// ../PLUGIN_DEVELOPMENT.md for the full contract and ../src for a real example.
//
// Build (standalone):
//   c++ -std=c++17 -fPIC -fvisibility=hidden -shared -I../../../TuningEditor/src/plugin
//       skeleton_plugin.cpp -o skeleton.so

#include "te_plugin.h"
#include <cstdlib>
#include <cstring>

extern "C" {

TE_PLUGIN_EXPORT uint32_t TE_PLUGIN_CALL te_plugin_abi_version(void)
{
    return TE_PLUGIN_ABI_MAJOR;
}

TE_PLUGIN_EXPORT const TEPluginDescriptor *TE_PLUGIN_CALL te_plugin_describe(void)
{
    static const TEPluginDescriptor desc = {
        TE_PLUGIN_ABI_MAJOR,
        TE_PLUGIN_ABI_MINOR,
        "skeleton",                 // stable id
        "Skeleton (does nothing)",  // display name
        "Your Name Here",           // vendor
        "0.1.0",                    // your version
        TE_CAP_DETECT | TE_CAP_CHECKSUM,
        nullptr                     // no family tags
    };
    return &desc;
}

TE_PLUGIN_EXPORT TEAnalysisResult *TE_PLUGIN_CALL te_analyze(const TEAnalyzeInput *input)
{
    // Always allocate a result; the host frees it via te_free_analysis.
    auto *res = static_cast<TEAnalysisResult *>(std::calloc(1, sizeof(TEAnalysisResult)));
    if (!res) return nullptr;
    res->reference_originality = TE_ORIG_UNKNOWN;

    if (!input || input->abi_major != TE_PLUGIN_ABI_MAJOR) { res->status = TE_ERR_BAD_INPUT; return res; }

    // A real plugin would inspect input->sections here and, if it recognizes the
    // ECU, fill in res->identity, res->checksums (calloc'd array), etc.
    res->status = TE_ERR_NOT_RECOGNIZED;
    return res;
}

TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_analysis(TEAnalysisResult *r)
{
    if (!r) return;
    // Free every string/array you allocated, then the struct. (Nothing here.)
    std::free(r);
}

TE_PLUGIN_EXPORT TECorrectionResult *TE_PLUGIN_CALL te_correct(TECorrectInput *input)
{
    auto *res = static_cast<TECorrectionResult *>(std::calloc(1, sizeof(TECorrectionResult)));
    if (!res) return nullptr;
    if (!input || input->abi_major != TE_PLUGIN_ABI_MAJOR) { res->status = TE_ERR_BAD_INPUT; return res; }
    res->status = TE_ERR_NOT_RECOGNIZED;   // nothing to correct
    return res;
}

TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_correction(TECorrectionResult *r)
{
    if (!r) return;
    std::free(r);
}

} // extern "C"
