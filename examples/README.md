# Example profiles

`config.json` in this folder contains five ready-to-read profiles, one per
common checksum pattern. They are **templates**, not drop-in configs for a real
ECU — the offsets, sizes, and algorithm parameters are illustrative and must be
adjusted to your file. Every example here has been verified to validate and
correct on synthetic data, so the *shapes* are known-good; only the *values* are
yours to fill in.

To try one, open the plugin's **Configure…** dialog and use **Import…** to load
this `config.json`, or copy it to the plugin's settings folder (see the main
README). Then pick a profile and adapt it with **Edit** on each definition.

## What each example demonstrates

**1 — CRC-32 footer.** The classic case: a standard CRC-32 over everything up to
the last four bytes, with the CRC stored big-endian in those last four bytes.
`verify: stored`, `correct: store`. Start here for "one CRC over the whole
image."

**2 — 16-bit byte sum.** A plain additive checksum: every byte summed, truncated
to 16 bits, stored little-endian at the end. `kind: sum`, `wordWise: false`.
Good template for simple sum/xor blocks.

**3 — Checksum complement (sum to zero).** A 32-bit word-wise sum over a block
that must total zero, achieved by adjusting one *compensation word* inside the
block. `verify: sumzero`, `correct: compensation`. Note `wordWise: true` with the
sum width equal to the compensation-word width — that is what lets the correction
hit the target exactly.

**4 — Self-checking CRC.** Instead of storing the CRC, a *patch word* inside the
region is GF(2)-solved so the CRC residue equals a fixed constant (here `0x0`).
`verify: constant`, `correct: crcsolve`. The patch word must lie inside a region.

**5 — Memory-address mapping.** Same as example 1, but the region and store are
written as CPU addresses (`mode: memory`) and a `mapping` segment translates
`0x80000000 → file 0x0` for the image size. Use this when your tooling thinks in
addresses rather than file offsets.

## Suggestions for building your own preset

**Start from the closest example and change values, not structure.** Pick the
example whose pattern matches your checksum, then adjust the region, store
offset, width, and algorithm. The structure (verify/correct pairing) is the part
that is easy to get subtly wrong, so reuse it.

**Make matching specific.** A profile applies to the first file whose Match rules
fit, so avoid matching "everything." The most reliable matcher is a **magic**:
a few fixed bytes at a known offset (set Magic offset + bytes). Add a size range
as a second guard. Match on the function/section name only if your host provides
a stable one.

**Find the values methodically.** The file size you can read directly. The store
offset is wherever the checksum sits — often the end of a block or a known table.
The region is the span the checksum covers. If you do not know the algorithm,
pick a **Preset** (CRC-32 and the CRC-16 variants cover most cases) and use the
dialog's analysis: the plugin shows the *computed* value next to the *stored*
one. When a preset's computed value matches what is stored, you have found the
algorithm and the region. Try one variable at a time.

**Mind `excludeStoreFromRegion`.** If the checksum's own bytes fall *inside* the
region it covers, leave this on (the default) so those bytes are treated as zero
while computing. If the checksum is stored *outside* the region (as in examples 1
and 2), it makes no difference.

**Compensation vs. store.** Use `correct: store` when the checksum is simply
written somewhere. Use `correct: compensation` when the format keeps a "filler"
word so the whole block sums to a target — and remember it only works for
`sum`/`xor`, ideally word-wise with the sum width equal to the compensation
width. Use `correct: crcsolve` for CRCs where a word is tuned to force a residue;
the solved word must be inside a region.

**Work safely.** Use the host's analysis (read-only) to confirm a definition is
recognized and reports the right computed/stored values *before* you correct
anything, and keep a backup of the original file. Correction rewrites bytes.

**Reach the rest through Edit JSON.** The structured form shows the first magic,
the first mapping segment, and the first region. Files that need several of any
of those are fully supported — add them via **Edit JSON…**; nothing you enter in
the form is lost when you switch.

**Scope.** This plugin handles standard integrity checksums (CRC, sum, xor,
Fletcher, Adler-32) and their correction.
