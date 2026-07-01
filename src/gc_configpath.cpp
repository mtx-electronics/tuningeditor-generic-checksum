// SPDX-License-Identifier: 0BSD
//
// gc_configpath.cpp — see gc_configpath.h.

#include "gc_configpath.h"
#include <cstdlib>

#if defined(_WIN32)
#  include <windows.h>
#  include <shlobj.h>
#endif

namespace gc {

namespace {
#if defined(_WIN32)
const char  SEP   = '\\';
const char *SUBDIR = "TuningEditor\\PluginSettings\\generic-checksum";
#else
const char  SEP   = '/';
const char *SUBDIR = "TuningEditor/PluginSettings/generic-checksum";
#endif

// Read an environment variable as a string ("" if unset). Uses _dupenv_s on
// MSVC (which deprecates getenv) and plain getenv elsewhere.
std::string envValue(const char *name)
{
#if defined(_MSC_VER)
    char  *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf) {
        std::string v(buf);
        std::free(buf);
        return v;
    }
    return std::string();
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

// Strip the trailing "config.json" (and separator) from a full file path.
std::string parentOf(const std::string &file)
{
    const size_t pos = file.find_last_of("/\\");
    return pos == std::string::npos ? std::string(".") : file.substr(0, pos);
}

std::string documentsDir()
{
#if defined(_WIN32)
    PWSTR wpath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &wpath)) && wpath) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, nullptr, 0, nullptr, nullptr);
        std::string out(n > 0 ? n - 1 : 0, '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wpath, -1, out.data(), n, nullptr, nullptr);
        CoTaskMemFree(wpath);
        return out;
    }
    return ".";
#else
    const std::string home = envValue("HOME");
    return (home.empty() ? std::string(".") : home) + "/Documents";
#endif
}
} // namespace

std::string configDir()
{
    const std::string env = envValue("TE_GENERIC_CHECKSUM_CONFIG");
    if (!env.empty()) return parentOf(env);
    return documentsDir() + SEP + SUBDIR;
}

std::string configFile()
{
    const std::string env = envValue("TE_GENERIC_CHECKSUM_CONFIG");
    if (!env.empty()) return env;
    return configDir() + SEP + "config.json";
}

} // namespace gc
