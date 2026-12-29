# Track streams from console files

This library reads local Xbox and GameCube sources through console_source.
It returns bytes in memory and writes no files. Use Python 3.12 with the
builder directory on the import path. The Xbox example needs the mesh and
texture adapters from the same checkout.

    from pathlib import Path
    import console_source, world, xmesh, xtex

    source = console_source.open_source(Path(xbox_directory))
    converted = world.convert(source, 1001, mesh=xmesh.convert_root, texture=xtex.convert)
    track = source.read("Tracks/TEX1001TRACK.BIN")
    converted["Tracks/TEX1001TRACK.BIN"], _ = world.convert_section(
        track, mesh=xmesh.convert_root, texture=xtex.convert
    )

The mapping contains the uncompressed TRACKB image under its original
.lzc name, a shared STREAML1R archive, a track-specific archive and, after
the second call, the track texture file. Some track-specific archives are
empty. Retain them. The shared archive can appear for several tracks. Compare
the corresponding outputs before keeping a single copy.

## Table diagnostics

Run the fixture tests with Python from the repository root.

    py -3.12 -B builder/test_world.py -v

To inspect a real track without requiring a geometry adapter, read its
console table and fetch one section using the recorded range.

    data = source.read("Tracks/TRACKB1001.lzc")
    table = world.read_table(data)
    item = next(r for r in table.records if r.name == "Z17")
    section = source.read("Tracks/STREAML1RA.BUN", item.offset, item.size)
    widened = world.normalize_table(data)

The diagnostic image preserves the source offsets. Its resident sizes
conservatively include the entire source sections. Use nfsu_probe
track-zones and track-collision on an isolated copy of this image.
track-objects can read the original scenery. A valid table does not
establish that the original meshes or texture packs are PC-compatible.

## Layout

* Both consoles use 52-byte little-endian rows in 00034107. The PC
  record in include/nfsu/track_stream.h inserts a 32-bit resident size at
  byte 28. Preserve the following opaque word and zero runtime fields.
  File 0 is the special -- row. Files 1 and 2 index the shared and
  track-specific archives. Chunk 00034108 holds the three file lengths.
* Rebuild each stream in physical order, maintaining 2048-byte section
  starts. Inter-section gaps are complete type-zero chunks. Keep the
  original table order and section numbers. Widening adds padding after
  the size table to preserve alignment of subsequent collision data.
* If every row including the file-zero placeholder has flag 1, the
  console table requests everything. In the PC directory clear the
  permanent flag on that placeholder and numbered W, X, Y and Z rows.
  The host uses fixed sections and section lists alongside flagged
  roads. Crowd meshes need a separate skinned reader. All sections
  remain addressable. Other flag patterns pass through unchanged.
* Geometry adapters receive a complete 80134000 root and its absolute
  source and destination header offsets. For a converter that supports
  standalone embedded roots only, world.at_zero wraps a one-argument
  callable by extending the first type-zero child. Scenery 00034102
  mesh slots refer to the 00134003 keys. Keep each solid's 00134012
  texture hash list in material slot order.
* The texture adapter receives one B3300000 root at zero. In the output
  the root starts on a 128-byte boundary. A 33310003 blob address points
  into the section passed to the texture reader, so relocation adds the
  root's position within that section. Deduct only the B3320000 payload
  from the resident byte count. Following B0300100 animations remain.
* convert_section returns a pair containing the converted bytes and
  resident length. Without a callback for a root it raises ValueError.
  Non-geometry sections can be inspected with mesh=None.

## Boundaries

GameCube tables, scenery and texture-only sections can use the same
structural path with gtex.convert. GameCube car geometry has a 00134004
directory absent from embedded track solids. A dedicated geometry reader
for these solids is still required. The Xbox W sections include animated
crowd meshes. The static track-region probe also rejects the corresponding
skinned layout in the PC game. Use a skinned reader to assess those meshes.

A section may reference resources supplied by another section or bank.
Successful local decoding alone does not prove complete scene binding.
This adapter does not change retail asset checks or enable a console
installation as a game build input.
