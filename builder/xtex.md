# Xbox Underground texture packs

`xtex.convert(data: bytes) -> bytes` accepts one little-endian Xbox
`B3300000` root starting at byte zero. Include the eight-byte chunk
header. Supply exactly `8 + payload_size` bytes. Files such as
`TEXTURES.BIN` can have a separate trailing zero chunk. The caller
handles siblings and updates enclosing chunk sizes. Conversion uses
NumPy and the source bytes alone.

## Layout

* The Xbox version 3 header has a 32-byte name and a path at +36.
  Version 4 uses a 28-byte name and the same path at +32. Compute the
  missing host path hash over the original case-sensitive path bytes.
* Keep the hash and texture info tables intact, including source order,
  texture and class hashes, mip sizes, alpha modes and layer fields.
  Translate the Xbox 60-byte format record to the host 32-byte record.
  Xbox source alpha is 0x302, with destination 1 or 0x303.
* DXT1 and DXT3 blocks are linear. A8R8G8B8 and P8 use compact Morton
  order per mip, with the x bit first. Keep all four bytes of each
  color together. The palette stays in its original BGRA order.
* Preserve raw or JDLZ storage, including empty tables. Raw P8 palettes
  have independent offsets. Compressed P8 palettes follow the indices,
  either immediately or after zero padding to 128 bytes. Re-encode
  linearized payloads with JDLZ literals and repeated-byte matches.
  The output length and individual blob addresses can change.

## Embedding

Extract an aligned raw root by slicing the enclosing file. Compressed
input expects file-absolute addresses relative to the supplied buffer.
For an embedded compressed root, first subtract its original file offset
from the little-endian word at +4 of every 20-byte `33310003` row.

Place a converted root at a multiple of 128 **in the destination file**.
A raw root then needs no internal relocation. For JDLZ, add the new
absolute root offset to that same +4 word of every `33310003` row.
Leave the virtual offsets in `33310004` unchanged. Recalculate positions
of subsequent roots and any required padding chunks.

The adapter raises `ValueError` for unsupported version, format or blend
fields, names that cannot fit, unknown extensions, bad ranges, overlap,
inconsistent tables and invalid mip or palette layouts. It expects the
Xbox data chunk header on a 128-byte boundary followed by 120 bytes of
0x11. The host reader limits include 4096 records, dimensions up to 4096,
a 64 MiB decompressed blob and a 256 MiB standalone pack.

## Verification

Run `py -3.12 -B builder/test_xtex.py` for synthetic tests. For the local
Xbox extracted tree and the built host probe, put the probe's runtime
libraries on PATH and run the following from the repository root.

```text
py -3.12 -B builder/test_xtex.py --verify XBOX_DIRECTORY NFSU_PROBE
```

This checks top-level roots in car texture and vinyl files and in GLOBAL
and FRONTEND packs. It compares both source tables and the probe's
per-texture reports, including alpha and layer fields. Temporary native
exports check the wheel P8 top levels against an independent Morton
address calculation and the ambulance DXT chains against the source
blocks. The test reads the original game files in place.
