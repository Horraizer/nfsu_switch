# GameCube track geometry

`gworld.convert_root(data, source_offset=0, output_offset=0)` takes the complete
bytes of one GameCube `0x80134000` track bank, including its chunk header.
Both offsets refer to that header in the surrounding stream. The function
returns one relocated root as bytes and never opens files. The source and
converted root each have a 64 MiB limit. Unknown layouts and inconsistent
tables, ranges, indices or counts raise `ValueError`.

Use the GameCube reader and texture converter alongside this adapter.

```python
import console_source
import gtex
import gworld
import world

source = console_source.open_source(iso_path)
files = world.convert(source, 1003, mesh=gworld.convert_root, texture=gtex.convert)
```

## Bank and solid records

The bank uses a little-endian header and hash table without a car directory.
Duplicate hashes and explicit empty meshes remain in their original order.
The adapter preserves the source header and texture and material-key lists.
It uses the chunk and alignment helpers in `gmesh.py`. The first output
child aligns the bank header to 16 bytes. The output geometry metadata,
materials and indices align to 16 bytes and the vertex data to 128 bytes.

Indexed scenery uses big-endian GX strips with four indices per corner.
Declarations `0103` and `0220` select 16-bit and 8-bit indices. The source
normal slot addresses one constant. The host track layout contains position,
BGRA color and UV. Seven-bit alpha expands by bit replication and the UV
scale is 1/4096. Winding alternates per triangle and resets for each strip.
A zero corner count requires a byte length for exactly 256 corners, as in
the CLIFFTEXT_01 strip. Material records cover the actual index spans.

## Crowd limitations

GX declaration `0004` has inline 20-byte corners. The low bytes of the
three position words store skeleton indices. The adapter removes those
bytes from the float coordinates, converts signed normal bytes in units of
1/64, and builds the per-material bone palettes read by `src/start_crowd.cpp`.
It splits runs at triangle boundaries when a palette would exceed 19 joints.

The fourth normal byte provides the secondary weight, interpreted in units
of 1/255. The primary gets the remainder. No separate third weight was
identified, so the third index is retained with zero influence. The inline
layout has no diffuse color field. The host uses white for neutral modulation.
Animation and lighting equivalence remain unverified.

## Checks

Run `py -3.12 -B builder/test_gworld.py -v` for synthetic tests. Use
`nfsu_probe track-region` on a relocated scenery bank to check the mesh table,
draw counts and index spans. The generic track reader supports 24-byte
vertices. The dedicated crowd reader uses 60-byte skinned vertices. A
whole-track probe that selects crowd banks can therefore report a stride
error. Keep those diagnostics and any unresolved scene or texture references
visible when checking the output. No missing resource is substituted.
