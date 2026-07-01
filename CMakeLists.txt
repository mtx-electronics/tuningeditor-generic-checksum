# SPDX-License-Identifier: 0BSD
#
# Build for the generic-checksum example plugin.
#
# Produces a single shared library (generic_checksum.dll on Windows,
# libgeneric_checksum.so elsewhere) implementing the TuningEditor plugin ABI.
# Drop the built artifact into the host's   <app>/plugins/   directory.
#
# Standalone usage:
#     cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#     cmake --build build
#
# Note: there is NO Qt dependency. The plugin is plain C++17 and (on Windows)
# raw Win32 for the optional configuration dialog.

cmake_minimum_required(VERSION 3.16)
project(generic_checksum_plugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Portable, OS-independent core (unit-testable without the host or a GUI).
set(GC_SOURCES
    src/gc_algorithms.cpp
    src/gc_crcsolve.cpp
    src/gc_locate.cpp
    src/gc_json.cpp
    src/gc_config.cpp
    src/gc_configpath.cpp
    src/gc_engine.cpp
    src/generic_checksum_plugin.cpp
)

# The native configuration dialog (te_plugin_configure) is Windows-only.
if(WIN32)
    list(APPEND GC_SOURCES src/gc_config_dialog_win32.cpp)
endif()

add_library(generic_checksum MODULE ${GC_SOURCES})
set_target_properties(generic_checksum PROPERTIES PREFIX "" OUTPUT_NAME "generic_checksum")

if(MSVC)
    target_compile_options(generic_checksum PRIVATE /W4 /permissive-)
else()
    target_compile_options(generic_checksum PRIVATE -Wall -Wextra)
endif()

if(WIN32)
    # Build as a Unicode target so the *A/*W resource macros (IDC_ARROW, etc.)
    # resolve to the wide variants that match our exclusive use of the …W APIs.
    target_compile_definitions(generic_checksum PRIVATE UNICODE _UNICODE)
    # SHGetKnownFolderPath/CoTaskMemFree (ole32 + shell32), common dialogs
    # (comdlg32), ShellExecute (shell32), ListView + InitCommonControlsEx
    # for the structured config dialog (comctl32).
    target_link_libraries(generic_checksum PRIVATE shell32 ole32 comdlg32 comctl32)
endif()
