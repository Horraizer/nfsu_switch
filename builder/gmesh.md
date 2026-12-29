# GameCube car geometry

Pass one complete, offset-zero GameCube `CARS/<name>/GEOMETRY.BIN` as
`bytes` to `gmesh.convert(data)`. The result uses the PC chunk layout read by
`src/geometry.cpp` and `src/car_stream.h`. Conversion performs no file I/O.
Embedded track solids and other consoles are outside this adapter's scope.
Unknown layouts and invalid ranges raise `ValueError`. The input and output
limits are 32 MiB and 128 MiB.

## Encoding

The archive, hash tables, solid headers, markers and collision data use
little-endian fields. Each geometry container holds three big-endian buffers.

- `0x134800` has the flags, strip count, third-slot limit, blob size and
  offsets to positions, normals, colors and texture coordinates.
- `0x134801` has a record per triangle strip. The material group, texture
  slot, key slot and flags apply to every triangle in that strip.
- `0x134802` starts with the strips. Each corner indexes position, normal,
  color slot and UV independently. Formats `0x0102` and `0x0103` use 16-bit
  indices. Formats `0x0216` and `0x0220` use 8-bit indices.

The converter keys vertices by all four indices. It preserves the stored
component order, decodes signed normal bytes in units of 1/64 and signed UV
words in units of 1/4096, and restarts alternating winding at each strip.
A solid header can reserve more faces than the strips contain. Only actual
strip triangles contribute to the output counts.

Solids of type `0x400013` have a single shared source color even when their
third slot varies. Type `0x13` uses indexed colors. No PC vertex colors or
additional material flags are inferred. The auxiliary records, including the
empty GameCube `0x134019` table, stay in source form. This describes the
port's mesh input and makes no claim about reproducing console lighting.

Marker matrices and collision hulls are retained byte for byte. The port
requires a key-list chunk for unbound materials, so a missing zero-length
list is written explicitly. The known empty `ECLIPSE_KIT00_SPOILER_D`
placeholder is omitted with a warning after checking its identity and empty
buffers. No other part or LOD is substituted. Some model hashes referenced
by GameCube GLOBALB have no corresponding solid in the source car archive.

## Verification

Run `py -3.12 -B builder/test_gmesh.py` for synthetic coverage. On local
converted files, run the native probe with `meshes` and `part-markers`.
For a GameCube-only assembly check, supply the original GameCube GLOBALB
and the five converted archives, in order.

```text
nfsu_probe stock-scene GLOBALB.BUN RX7 A --place-wheels RX7.bin WHEELS.bin BRAKES.bin EXHAUST.bin PLATES.bin
```

Compare the model hashes from `nfsu_probe car-parts GLOBALB.BUN RX7` with
the verified directory hashes from `meshes` to check tuned references.
A matching hash establishes mesh availability only. The stock scene does
not exercise a tuned loadout.
