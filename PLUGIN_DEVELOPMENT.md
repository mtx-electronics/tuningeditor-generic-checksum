<!-- SPDX-License-Identifier: 0BSD -->
# Writing a TuningEditor checksum plugin

This guide distills everything you need to write a plugin for the TuningEditor
checksum/detection ABI. The `generic-checksum` plugin in this folder is a
complete worked example; the `skeleton/` folder is the smallest thing that
loads.

A plugin is a single native shared library (`.dll` on Windows,
`.so`/`.dylib` elsewhere) that the host loads from its `plugins/` directory. The
entire contract is a C ABI declared in **`te_plugin.h`** — you include that one
header and export a handful of `extern "C"` functions. There is no Qt or C++
ABI coupling, so you can build with any compiler and any toolchain.

## The exports

Six functions are **mandatory**. One is **optional**.

| Export | Purpose |
| --- | --- |
| `te_plugin_abi_version` | Returns `TE_PLUGIN_ABI_MAJOR` you built against. The host refuses to load on a major mismatch. |
| `te_plugin_describe` | Returns a static `TEPluginDescriptor`: id, name, vendor, version, capability bits, optional family tags. |
| `te_analyze` | Reads sections, returns a `TEAnalysisResult`: detected identity, the checksums found, and their valid/invalid status. |
| `te_free_analysis` | Frees what `te_analyze` returned. |
| `te_correct` | Recomputes/repairs checksums into a mutable copy of the data, returns a `TECorrectionResult` report. |
| `te_free_correction` | Frees what `te_correct` returned. |
| `te_plugin_configure` *(optional)* | Draws your own native settings dialog. Advertise it with `TE_CAP_CONFIGURE`. |

Each export uses the `TE_PLUGIN_CALL` calling convention and the
`TE_PLUGIN_EXPORT` visibility macro from the header. Build with hidden
visibility (`-fvisibility=hidden` / `/permissive-`) so *only* these symbols are
exported — see the `CMakeLists.txt`.

## Memory ownership — the one rule that matters

> The **host** owns every input. The **plugin** allocates every result and frees
> it in the matching `te_free_*`.

Concretely:

* Input structs and buffers (`TEAnalyzeInput`, `TESection`, `TECorrectInput`,
  `TEMutableSection`) belong to the host. Do not free them and do not keep
  pointers to them after the call returns.
* Everything you put in a `TEAnalysisResult` / `TECorrectionResult` — the struct
  itself, every array, every string — must be allocated by you and released in
  `te_free_analysis` / `te_free_correction`. Allocate and free with the *same*
  allocator inside your module (this example uses `malloc`/`free`).

Getting this wrong is the most common plugin bug. The example frees each string
field, then each array, then the struct, in the free functions — copy that
shape.

## Analyze vs. correct

`te_analyze` is read-only. Sections arrive as `TESection` with a read-only
`active_data` (the working bytes) and an optional `ref_data` (a reference
version, when the collection has one). Use whichever you need to identify the
ECU and locate checksums.

`te_correct` receives `TEMutableSection` whose `active_data` is a **host-owned
mutable copy**. Write your corrected bytes directly into it; do not reallocate
it. The host does verify-then-commit, so it re-runs analysis on your output
before keeping it. Honor `TE_CORRECT_DRY_RUN`: when set, produce the change
report but leave the buffer untouched (the example corrects a scratch copy in
that case).

`TESelection` tells you which checksum ids to correct; an empty selection
(`cs_ids == NULL`, `cs_id_count == 0`) means "all that you support". The ids are
the `cs_id` values you handed back from `te_analyze` over the same data, so keep
your enumeration order stable between the two calls.

## Detection, identity, and the originality verdict

`te_analyze` reports a `TEEcuIdentity` (any field may be `NULL`) and a
`reference_originality` verdict (`TEOriginality`). The verdict is advisory: set
`TE_ORIG_MODIFIED` if you can see the image is no longer stock (e.g. an erased
signature), `TE_ORIG_ORIGINAL` if it looks pristine, or `TE_ORIG_UNKNOWN` when
you cannot tell. The generic plugin always reports `UNKNOWN` because a
user-defined config carries no notion of "stock". This field is a verification
aid — it never forges or hides anything.

## Threading

Calls are **not** required to be reentrant; the host serializes calls into a
given plugin behind a lock. You do not need internal locking for the ABI calls
themselves. Do keep global state minimal — the example keeps none across calls
and simply re-reads its config each time.

## The optional configuration dialog

If you export `te_plugin_configure` and set `TE_CAP_CONFIGURE`, the host shows a
"Configure…" button. You receive the host window handle (an `HWND` on Windows)
to parent a **modal** dialog, and a UTF-8 `config_dir` you may use for storage.
Draw your **own** native UI — do **not** create a second Qt instance or
`QApplication`. Return `TE_CONFIG_CHANGED` if the user saved a change (the host
will offer to re-analyze affected files), `TE_CONFIG_UNCHANGED` otherwise, or
`TE_CONFIG_ERROR` on failure.

Because `te_analyze`/`te_correct` are not handed the directory, derive your
config location deterministically (the example uses the same per-user path the
host passes to `configure`, with an env-var override for testing).

## Testing without the host

You do not need the GUI to test a plugin. Build it as a shared library, then
`dlopen`/`LoadLibrary` it and drive the C ABI directly with synthetic sections —
exactly what `tests/` does here. The portable core (algorithms, solver, mapping,
config) is plain C++ and unit-tests in isolation; the ABI layer is then a thin
marshalling shell you can smoke-test end to end. Running the harness under
AddressSanitizer with leak detection catches ownership mistakes immediately.
