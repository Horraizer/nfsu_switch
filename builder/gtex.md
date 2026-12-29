# GameCube Underground texture adapter

Call `gtex.convert(data)` with one GameCube TPK root at offset zero.
The result is one version 4 root for the runtime in `src/texture.cpp`.
The converter is pure Python and has no game paths or external dependencies.
For a file beginning with a TPK, read the little-endian payload size at +4
and pass exactly the first 8 + size bytes. Some BIN files have a separate
padding chunk after the root. Leave that sibling to the file assembler.
For a BUN, use the surrounding chunk directory to locate each root.

- JDLZ input produces a standalone JDLZ pack. The output directory retains
  the order used by `src/car_stream.h`. Its blob offsets are absolute
  from byte zero. If embedding such a pack, align the root to 128 and add
  the destination root offset to +4 of each 20-byte 0x33310003 entry.
- Raw input produces raw data. Each palette precedes the region of index
  and color chains. The +48 and +52 offsets are relative to the aligned
  data start. A raw root can move to any 128-byte aligned position without
  changing its contents. Update the parent sizes and any outer file index.
- An original zero-entry table stays empty. No stand-in texture is inserted.

## Records and pixel mapping

GC v3 has a 124-byte header with the path at +36, a 124-byte texture info
record, a 60-byte platform record and a single 0x33320001 data leaf.
The version 4 header moves the path to +32. Its +96 word and the new data
header's +12 word use the case-sensitive runtime bin_hash of that path.
Texture names can be truncated. Both the hash table and the info hashes
are copied directly, including the class hash. The adapter updates only
info +48 through +67 for locations and lengths. Dimensions, mip counts,
alpha modes and layer flags stay intact.

| Info +74 | GC format at platform +56 (big-endian) | Output |
| --- | --- | --- |
| 08, 80, 81 | 9, CI8 | P8, retaining each index and its role |
| 22 | 14, CMPR | DXT1 |
| 20 | 6, RGBA8 | A8R8G8B8 |

The info codes are hexadecimal. CI8 uses 8x4 tiles. All 256 palette entries
are big-endian RGB5A3. The high bit selects opaque RGB555 or A3RGB444.
Bit replication expands each component into the runtime's BGRA bytes,
including color channels at zero alpha. RGBA8 uses 4x4 AR and GB planes.
CMPR uses 8x8 tiles of four 4x4 blocks. The adapter reorders the blocks,
swaps RGB565 endpoint bytes and reverses the four two-bit selectors per
row. It preserves the endpoint ordering and transparent selector. The
runtime uses DXT1 interpolation. The resulting blended colors need not be
bit-identical to a GameCube GPU.

## Limits and checks

The adapter rejects malformed or unsupported roots with `ValueError`.

- One version 3 root, at most 64 MiB, with 4-byte extent alignment.
  Up to 4096 direct chunks per parsed container and 4096 records. Only
  0xB3310000, 0x33320001 and zero-filled alignment chunks up to 128 bytes
  are supported at root level. The data leaf is last, with 120 bytes of
  0x11 before the 128-byte aligned data. The directory requires 0x33310001,
  02, 04 and 05, with optional 03 for JDLZ. Unknown tables are rejected.
- Power-of-two dimensions from 1 through 4096 with matching log2 fields.
  Mip count is 1 through 1 + log2(max(width, height)). Each level halves
  the dimensions down to 1 and uses whole GC tiles. The output crops
  partial tiles to logical pixels or complete DXT blocks. Real samples
  had only one level. Smaller mip tails are covered by synthetic tests.
- The 56 bytes before the GX format must be zero. Only the type pairs
  above are handled. CI8 requires info +77 equal to 1, a 512-byte palette
  aligned to 32 and, for JDLZ, the palette immediately after the indices.
  Other formats require +77 equal to zero, no palette and +52 equal to
  0xFFFFFFFF. No alternate palette encoding is inferred.
- Input texture starts are 128-byte aligned. Ranges must be disjoint and
  in bounds. JDLZ entries are contiguous and have final words 256 and 0.
  The decoder stops at the declared output length as in the port. The
  encoder uses literals and distance-one matches. Repacked sizes may grow.
- The source chain plus expanded palette budget is 64 MiB per texture
  and 256 MiB per pack. Virtual source ranges and final output are each
  capped at 256 MiB. Outer archive limits still apply.

## Verification

Run `py -3.12 -B builder/test_gtex.py` for generated fixtures. For a
converted JDLZ root, use `nfsu_probe textures <file>` and compare the
valid count to the source table length divided by eight. For raw roots use
`nfsu_probe pack-set <file>` and require a complete set with no issues.
Both probes should show a matching path hash. These are metadata checks.
For a small JDLZ sample, `nfsu_probe export-textures <file> <fresh-dir> tga`
also decompresses and decodes the top levels. TGA bytes after the 18-byte
header are BGRA in top-down order.
