<!-- SPDX-License-Identifier: 0BSD -->
# Generic Checksum plugin (configurable)

A TuningEditor checksum/detection plugin that you drive entirely from a JSON
configuration — no code changes — so you can verify and correct integrity
checksums on firmware images the built-in plugins don't cover. It is also the
canonical worked example for the plugin ABI; see
[`PLUGIN_DEVELOPMENT.md`](PLUGIN_DEVELOPMENT.md).

It computes and repairs **integrity checksums**. and reports if the file is stock when
it can't tell whether an image is stock it reports the originality as *unknown*.

## What it can do

* **Algorithms:** Sum, XOR, parameterized CRC (any width 8/16/32 with
  poly/init/refin/refout/xorout, plus named presets like `CRC-32`, `CRC-16/MODBUS`,
  `CRC-32C`), Fletcher-16/32, Adler-32. (CRC-64 is planned.)
* **Addressing:** regions and store locations may be plain **file offsets** or
  **memory addresses** translated through a per-profile linear mapping — so you
  can paste the CPU addresses an ECU's checksum table actually uses.
* **Verification:** value-equals-stored, value-equals-constant (Bosch-style fixed
  target), or region-sums-to-zero.
* **Correction:** write the computed value to a store slot; adjust a
  compensation word (Sum/XOR); or GF(2)-solve a CRC compensation word so the CRC
  lands on a fixed target.
* **Profiles:** match rules (size range, magic bytes at an offset, function-name
  filter) select which profile applies to a file; the first match wins and its
  name becomes the detected identity.

## Build

Plain C++17, plus raw Win32 for the optional config dialog.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

This produces `generic_checksum.dll`.

## Install

Drop the built library into the host's `plugins/` directory (next to the
application), then use **Help → Installed Plugins → Rescan** (or restart). The
plugin appears as *Generic Checksum (configurable)*.

## Configure

On Windows, select the plugin in the Plugin Manager and click **Configure…**.
A native structured editor opens on your `config.json`:

- a **Profile** picker (New / Delete / rename) with the profile's **Match**
  rules (size range, function filter, magic bytes) and first **Mapping** segment;
- a **table of checksum definitions** with **Add / Edit / Remove / Up / Down**;
- a **definition editor** with dropdowns for the algorithm (12 presets plus
  *custom*), kind, width, verify mode, correct mode, and address modes, and
  fields for poly/init/xor-out, region, store, constant, and compensation word.

For advanced cases the structured form keeps simple (multiple magics, multiple
regions, or extra mapping segments), use **Edit JSON…** to edit the raw document
directly — those extra elements are preserved in the model, not discarded.
**Import…**, **Export…**, and **Open Folder** round out the buttons. Every field
has a hover **tooltip**, and the **Help** button opens a short quick-start
walkthrough. Saving a changed config prompts the host to re-analyze affected
files. The file lives at:

```
%USERPROFILE%\Documents\TuningEditor\PluginSettings\generic-checksum\config.json
```

You can also point the plugin at a specific file with the
`TE_GENERIC_CHECKSUM_CONFIG` environment variable (full path to a
`config.json`) — handy for testing or shared configs.

See `examples/config.json` for five ready-to-read starter profiles (one per
common checksum pattern) and `examples/README.md` for guidance on adapting them
to a real file.

## Configuration format

`config.json` is a list of profiles. Wide integers are written as hex strings
for readability; enums are lowercase strings; widths are plain numbers.

```json
{
  "schemaVersion": 1,
  "profiles": [
    {
      "name": "My ECU",
      "match": {
        "sizeMin": "0x100000", "sizeMax": "0x200000",
        "magics": [ { "offset": "0x0", "text": "VENDORTAG" } ],
        "functionFilter": "flash"
      },
      "mapping": [
        { "baseAddr": "0x80000000", "fileOff": "0x0", "size": "0x200000" }
      ],
      "defs": [
        {
          "name": "Flash CRC",
          "algo": { "kind": "crc", "width": 32, "poly": "0x04C11DB7",
                    "init": "0xFFFFFFFF", "refIn": true, "refOut": true,
                    "xorOut": "0xFFFFFFFF" },
          "regions": [ { "mode": "memory", "start": "0x80080000", "length": "0x40000" } ],
          "store":   { "mode": "memory", "offset": "0x800C0000", "width": 32 },
          "verify": "stored",
          "correct": "store",
          "enabled": true
        }
      ]
    }
  ]
}
```

### Field reference

**Profile**
* `name` — shown as the detected identity.
* `match` — when this profile applies:
  * `sizeMin` / `sizeMax` — inclusive file-size bounds (`0x0` = no bound).
  * `magics` — list of `{ offset, bytesHex | text }`; **all** must match.
  * `functionFilter` — case-insensitive substring of a section's function name
    (empty = any).
* `mapping` — list of `{ baseAddr, fileOff, size }` segments. Empty means
  identity (memory address == file offset, i.e. file-offset mode). Supply this
  when your regions use `"mode": "memory"`.
* `defs` — the checksum definitions.

**Definition (`defs[]`)**
* `name` — label shown in the Checksum view.
* `algo` — `{ kind, width, ... }`:
  * `kind`: `sum` | `xor` | `crc` | `fletcher` | `adler32`.
  * `width`: 8/16/32 (Adler-32 is always 32).
  * CRC: `poly`, `init`, `refIn`, `refOut`, `xorOut`.
  * Sum/XOR: `wordWise` (sum/xor word-sized elements vs bytes), `bigEndian`;
    Sum also has `twosComplement` (return the negated sum so the region
    zero-sums).
* `regions` — one or more `{ mode, start, length }` spans. `mode` is `file` or
  `memory`.
* `store` — `{ mode, offset, width, bigEndian }`: where the value is read for
  verification and written for store-value correction.
* `verify` — `stored` (== value at `store`), `constant` (== `constantTarget`),
  or `sumzero` (region reduces to 0).
* `constantTarget` — the fixed target for `verify: "constant"`.
* `correct` — `store` (write computed to `store`), `compensation` (adjust the
  compensation word; Sum/XOR), or `crcsolve` (GF(2)-solve the compensation word;
  CRC only).
* `compensation` — `{ mode, offset, width, bigEndian }`: the word adjusted by
  `compensation`/`crcsolve` corrections. For `crcsolve` it must lie inside a
  region.
* `excludeStoreFromRegion` — when the store slot lies inside a region, treat
  those bytes as zero while computing (default `true`).
* `enabled` — set `false` to keep a definition in the file but skip it.

## Notes and limits

* Each reported checksum covers one contiguous span in the host's view. A
  definition may list several regions (computed internally over their
  concatenation in order) but is reported as a single span with a note. True
  multi-region reporting would need an ABI addition.
* Compensation-word correction for Sum/XOR assumes the word contributes its full
  value (i.e. word-wise) and is always re-verified afterwards, so a configuration
  that can't converge is reported as skipped rather than silently wrong.

## License

0BSD — see [`LICENSE`](LICENSE). Use it as the starting point for your own
plugin without attribution.
