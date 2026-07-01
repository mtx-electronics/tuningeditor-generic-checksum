// SPDX-License-Identifier: 0BSD
//
// generic_checksum_plugin.cpp — the ABI surface of the example plugin.
//
// This file is the *only* part that touches the host ABI (te_plugin.h). It is
// deliberately thin: it loads the user's config.json, runs the dependency-free
// engine (gc_engine), and marshals the results into the host's C structs. All
// the real work lives in the gc_* modules, which have no host or OS coupling.
//
// Memory ownership (per te_plugin.h): the host owns all inputs; the plugin
// allocates every result struct/array/string and frees them in the matching
// te_free_* call. We follow that contract exactly.
//
// What this demonstrates for plugin authors:
//   * the six mandatory exports + the optional te_plugin_configure,
//   * hidden-visibility symbols (only the ABI functions are exported),
//   * how to turn "detection" into TEEcuIdentity and checks into
//     TEChecksumEntry, and corrections into TECorrectionChange,
//   * graceful degradation: no/empty config → TE_ERR_NOT_RECOGNIZED.

#include "te_plugin.h"

#include "gc_engine.h"
#include "gc_config.h"
#include "gc_configpath.h"
#include "gc_algorithms.h"
#include "gc_locate.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace gc;

// ── small allocation helpers ─────────────────────────────────────────────────
namespace {

char *dupStr(const std::string &s)
{
    char *p = static_cast<char *>(std::malloc(s.size() + 1));
    if (p) std::memcpy(p, s.c_str(), s.size() + 1);
    return p;
}
char *dupOrNull(const std::string &s) { return s.empty() ? nullptr : dupStr(s); }

bool readFile(const std::string &path, std::string *out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf();
    *out = ss.str();
    return true;
}

// Load config.json (returns false if unreadable or unparsable).
bool loadCurrentConfig(Config *cfg)
{
    std::string text;
    if (!readFile(configFile(), &text)) return false;
    return loadConfig(text, cfg, nullptr);
}

// Find the first section whose active bytes match some profile.
// Returns the section array index and the matching profile, or false.
template <typename SectionT>
bool findMatch(const Config &cfg, const SectionT *secs, uint32_t n,
               uint32_t *outIdx, const Profile **outProf)
{
    for (uint32_t i = 0; i < n; ++i) {
        const SectionT &s = secs[i];
        if (!s.active_data || !s.active_len) continue;
        const std::string fn = s.function ? s.function : "";
        if (const Profile *p = selectProfile(cfg, s.active_data, s.active_len, fn)) {
            if (outIdx) *outIdx = i;
            if (outProf) *outProf = p;
            return true;
        }
    }
    return false;
}

// The write-back target offset for a definition (store slot or comp word).
uint64_t writeBackOffset(const Profile &prof, const ChecksumDef &d, size_t len)
{
    uint64_t off = 0;
    if (d.correct == CorrectMode::StoreValue) resolveStore(d.store, prof.mapping, len, &off);
    else                                      resolveStore(d.compensation, prof.mapping, len, &off);
    return off;
}

} // namespace

// ============================================================================
//  Mandatory exports
// ============================================================================
extern "C" {

TE_PLUGIN_EXPORT uint32_t TE_PLUGIN_CALL te_plugin_abi_version(void)
{
    return TE_PLUGIN_ABI_MAJOR;
}

TE_PLUGIN_EXPORT const TEPluginDescriptor *TE_PLUGIN_CALL te_plugin_describe(void)
{
    static const char *const kTags[] = { "generic", nullptr };
    static const TEPluginDescriptor desc = {
        TE_PLUGIN_ABI_MAJOR,
        TE_PLUGIN_ABI_MINOR,
        "generic-checksum",
        "Generic Checksum (configurable)",
        "TuningEditor Examples",
        "1.0.0",
        TE_CAP_DETECT | TE_CAP_CHECKSUM | TE_CAP_CONFIGURE,
        kTags
    };
    return &desc;
}

TE_PLUGIN_EXPORT TEAnalysisResult *TE_PLUGIN_CALL te_analyze(const TEAnalyzeInput *input)
{
    auto *res = static_cast<TEAnalysisResult *>(std::calloc(1, sizeof(TEAnalysisResult)));
    if (!res) return nullptr;
    res->reference_originality = TE_ORIG_UNKNOWN;   // generic plugin: no signature check

    if (!input || input->abi_major != TE_PLUGIN_ABI_MAJOR) { res->status = TE_ERR_BAD_INPUT; return res; }
    if (!input->sections || input->section_count == 0)     { res->status = TE_ERR_NO_SECTIONS; return res; }

    Config cfg;
    if (!loadCurrentConfig(&cfg) || cfg.profiles.empty()) {
        res->status  = TE_ERR_NOT_RECOGNIZED;
        res->message = dupStr("no generic-checksum config (configure the plugin first)");
        return res;
    }

    uint32_t secIdx = 0; const Profile *prof = nullptr;
    if (!findMatch(cfg, input->sections, input->section_count, &secIdx, &prof)) {
        res->status = TE_ERR_NOT_RECOGNIZED;
        return res;
    }

    const TESection &sec = input->sections[secIdx];
    const std::string fn = sec.function ? sec.function : "";
    EngineResult er = analyze(cfg, sec.active_data, sec.active_len, fn);

    res->status = TE_OK;
    res->identity.ecuBuild = dupOrNull(er.profileName);

    const uint32_t count = static_cast<uint32_t>(er.defs.size());
    if (count) {
        auto *arr = static_cast<TEChecksumEntry *>(std::calloc(count, sizeof(TEChecksumEntry)));
        if (!arr) { res->status = TE_ERR_INTERNAL; return res; }
        for (uint32_t i = 0; i < count; ++i) {
            const DefResult &d = er.defs[i];
            TEChecksumEntry &e = arr[i];
            e.cs_id             = i;
            e.section_index     = secIdx;
            e.block_index       = 0;
            e.algo              = TE_ALGO_OTHER;   // host displays algo_name instead
            e.region_start_addr = d.regionStartAddr;
            e.region_end_addr   = d.regionEndAddr;
            e.region_start_off  = d.regionStartOff;
            e.region_end_off    = d.regionEndOff ? d.regionEndOff - 1 : 0; // inclusive
            e.init_value        = 0;
            e.stored_value      = static_cast<uint32_t>(d.target);
            e.computed_value    = static_cast<uint32_t>(d.computed);
            e.status            = !d.resolved ? TE_CS_UNKNOWN
                                  : (d.valid ? TE_CS_VALID : TE_CS_INVALID);
            e.flags             = 0;
            e.store_offset      = (prof ? writeBackOffset(*prof, prof->defs[i], sec.active_len) : d.storeOff);
            e.algo_name         = dupOrNull(d.algoLabel);
            e.notes             = dupOrNull(d.note);
            e.value_bits        = static_cast<uint32_t>(d.valueBits);
        }
        res->checksums      = arr;
        res->checksum_count = count;
    }
    return res;
}

TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_analysis(TEAnalysisResult *r)
{
    if (!r) return;
    std::free(const_cast<char *>(r->message));
    std::free(const_cast<char *>(r->identity.ecuBuild));
    std::free(const_cast<char *>(r->reference_note));
    if (r->checksums) {
        for (uint32_t i = 0; i < r->checksum_count; ++i) {
            std::free(const_cast<char *>(r->checksums[i].algo_name));
            std::free(const_cast<char *>(r->checksums[i].notes));
        }
        std::free(const_cast<TEChecksumEntry *>(r->checksums));
    }
    std::free(const_cast<TEBlock *>(r->blocks));
    std::free(r);
}

TE_PLUGIN_EXPORT TECorrectionResult *TE_PLUGIN_CALL te_correct(TECorrectInput *input)
{
    auto *res = static_cast<TECorrectionResult *>(std::calloc(1, sizeof(TECorrectionResult)));
    if (!res) return nullptr;

    if (!input || input->abi_major != TE_PLUGIN_ABI_MAJOR) { res->status = TE_ERR_BAD_INPUT; return res; }
    if (!input->sections || input->section_count == 0)     { res->status = TE_ERR_NO_SECTIONS; return res; }

    Config cfg;
    if (!loadCurrentConfig(&cfg) || cfg.profiles.empty()) { res->status = TE_ERR_NOT_RECOGNIZED; return res; }

    uint32_t secIdx = 0; const Profile *prof = nullptr;
    if (!findMatch(cfg, input->sections, input->section_count, &secIdx, &prof)) {
        res->status = TE_ERR_NOT_RECOGNIZED;
        return res;
    }

    TEMutableSection &sec = input->sections[secIdx];
    const bool dryRun = (input->flags & TE_CORRECT_DRY_RUN) != 0;

    // Selection: cs_ids==NULL/0 means "all". cs_id == enabled-def index.
    auto selected = [&](uint32_t id) -> bool {
        if (!input->selection.cs_ids || input->selection.cs_id_count == 0) return true;
        for (uint32_t k = 0; k < input->selection.cs_id_count; ++k)
            if (input->selection.cs_ids[k] == id) return true;
        return false;
    };

    // For dry-run we correct a scratch copy so the host's buffer is untouched.
    std::vector<uint8_t> scratch;
    uint8_t *work = sec.active_data;
    if (dryRun) { scratch.assign(sec.active_data, sec.active_data + sec.active_len); work = scratch.data(); }

    std::vector<TECorrectionChange> changes;
    uint32_t id = 0, corrected = 0, skipped = 0;
    for (const ChecksumDef &d : prof->defs) {
        if (!d.enabled) continue;
        const uint32_t myId = id++;
        if (!selected(myId)) continue;

        const uint64_t wbOff = writeBackOffset(*prof, d, sec.active_len);
        const int wbBits = (d.correct == CorrectMode::StoreValue) ? d.store.width : d.compensation.width;
        auto readWB = [&](void) -> uint32_t {
            uint32_t v = 0; const int bytes = wbBits / 8;
            const bool be = (d.correct == CorrectMode::StoreValue) ? d.store.bigEndian : d.compensation.bigEndian;
            if (wbOff + bytes > sec.active_len) return 0;
            if (be) for (int b = 0; b < bytes; ++b) v = (v << 8) | work[wbOff + b];
            else    for (int b = bytes - 1; b >= 0; --b) v = (v << 8) | work[wbOff + b];
            return v;
        };

        const uint32_t oldVal = readWB();
        std::string note;
        const bool ok = correctDef(*prof, d, work, sec.active_len, &note);
        const uint32_t newVal = readWB();

        TECorrectionChange ch{};
        ch.cs_id        = myId;
        ch.section_index= secIdx;
        ch.store_offset = wbOff;
        ch.old_value    = oldVal;
        ch.new_value    = newVal;
        ch.result       = ok ? TE_CS_VALID : TE_CS_UNSUPPORTED;
        changes.push_back(ch);
        if (ok) ++corrected; else ++skipped;
    }

    if (!changes.empty()) {
        auto *arr = static_cast<TECorrectionChange *>(std::calloc(changes.size(), sizeof(TECorrectionChange)));
        if (!arr) { res->status = TE_ERR_INTERNAL; return res; }
        std::memcpy(arr, changes.data(), changes.size() * sizeof(TECorrectionChange));
        res->changes      = arr;
        res->change_count = static_cast<uint32_t>(changes.size());
    }
    res->corrected_count = corrected;
    res->skipped_count   = skipped;
    res->status          = TE_OK;
    return res;
}

TE_PLUGIN_EXPORT void TE_PLUGIN_CALL te_free_correction(TECorrectionResult *r)
{
    if (!r) return;
    std::free(const_cast<char *>(r->message));
    std::free(const_cast<TECorrectionChange *>(r->changes));
    std::free(r);
}

} // extern "C"
