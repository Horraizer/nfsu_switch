"""Build a complete track library from one console_source.Source.

convert(source, emit) calls emit(path, bytes) once per canonical Tracks entry.
The caller owns staging and must discard the stage if any conversion fails.
"""

import re
import struct
from collections import OrderedDict
from dataclasses import replace
from hashlib import sha256
from io import BytesIO
from pathlib import Path

import banks
import world

_PS2 = "PlayStation 2 USA SLUS_208.11"
_PADDING = struct.pack("<II", 0, 4096) + bytes(4096)


def _manifest():
    lines = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
    names = [name for name in lines if name.lower().startswith("tracks/")]
    pairs = {}
    expected = set()
    for name in names:
        match = re.fullmatch(r"(Tracks/STREAML1R[A-Z])_([1-9][0-9]{3})\.BUN", name)
        if not match:
            continue
        family, number = match.groups()
        if number in pairs:
            raise ValueError(f"multiple stream families for {number}")
        paths = (
            f"Tracks/TRACKB{number}.lzc",
            family + ".BUN",
            name,
            f"Tracks/TEX{number}TRACK.BIN",
        )
        pairs[number] = paths
        expected.update(paths)
    if (
        len(pairs) != 31
        or len(names) != 98
        or set(names) != expected
        or len(names) != len(expected)
    ):
        raise ValueError("inconsistent track manifest")
    return pairs


def _catalog(source):
    """Validate source names and shared layouts before emitting any files."""
    groups = {}
    layouts = {}
    budget = 64 << 20
    for number, paths in _manifest().items():
        track, shared, pack, tex = paths
        if source.edition == _PS2:
            import pworld

            parsed = pworld.Track(source, int(number))
            names, table = parsed.names, parsed.table
        else:
            names = world._files(source, int(number))
            size = source.size(track)
            if not 0 < size <= world.MAX_TABLE:
                raise ValueError(f"invalid size for {track}")
            raw = source.read(track)
            if len(raw) != size:
                raise ValueError(f"short read for {track}")
            table = world.read_table(raw)
        if names != paths[:3]:
            raise ValueError(f"wrong stream family for {track}")
        for i, name in enumerate((shared, pack), 1):
            if source.size(name) != table.sizes[i]:
                raise ValueError(f"wrong size for {name}")
        if not 0 < source.size(tex) <= world.MAX_SECTION:
            raise ValueError(f"invalid size for {tex}")
        budget -= len(table.image)
        if budget < 0:
            raise ValueError("track tables exceed size limit")

        # Flags, directory order and auxiliary fields belong to each track.
        # The identity and physical range of every shared section must agree.
        layout = tuple(
            (r.number, r.name, r.offset, r.size) for r in world._ordered(table.records, 1)
        )
        if layouts.setdefault(shared, layout) != layout:
            raise ValueError(f"conflicting {shared} section layout in {track}")
        groups.setdefault(shared, []).append((paths, table))
    return groups


def _textures(convert):
    # The same packs occur in different streams. Cache the standalone result
    # before world places each blob at its new section-relative address.
    cache = OrderedDict()
    left = 64 << 20

    def lookup(data):
        nonlocal left
        key = sha256(data).digest()
        if key in cache:
            cache.move_to_end(key)
            return cache[key]
        result = convert(data)
        if len(result) <= world.MAX_SECTION:
            while cache and (left < len(result) or len(cache) >= 512):
                left += len(cache.popitem(last=False)[1])
            if left >= len(result):
                cache[key] = result
                left -= len(result)
        return result

    return lookup


def _standalone(source, name, texture):
    size = source.size(name)
    data = source.read(name)
    if len(data) != size or len(data) < 8:
        raise ValueError(f"short read for {name}")
    kind, length = struct.unpack_from("<II", data)
    stop = 8 + length
    if kind != world.TEXTURE or stop > size or data[stop:] not in (b"", _PADDING):
        raise ValueError(f"invalid track texture pack {name}")
    return world._adapt(kind, data[:stop], texture) + data[stop:]


def _gap(source, path, start, stop):
    # Account for every byte outside the indexed ranges. Only sector padding
    # may disappear when the new stream is packed.
    size = stop - start
    if not size:
        return
    if not 8 <= size <= world.MAX_SECTION:
        raise ValueError(f"invalid section gap in {path} at {start}")
    data = source.read(path, start, size)
    if len(data) != size or struct.unpack_from("<II", data) != (0, size - 8) or any(data[8:]):
        raise ValueError(f"unexpected unindexed data in {path} at {start}")


def _stream(source, path, table, file, emit, mesh, texture, scene):
    out = BytesIO()
    end = 0
    ranges = {}
    for row in world._ordered(table.records, file):
        _gap(source, path, end, row.offset)
        raw = source.read(path, row.offset, row.size)
        if len(raw) != row.size:
            raise ValueError(f"short read for {path} {row.name}")
        end = row.offset + row.size
        padding = world._padding(-out.tell(), 2048)
        offset = out.tell() + len(padding)
        try:
            data, kept = world.convert_section(
                raw, mesh=mesh, texture=texture, source_offset=row.offset, output_offset=offset
            )
            # Section starts are sector-aligned. GC scene payloads therefore
            # have the same alignment here as in the complete stream.
            if scene is not None:
                fixed = scene(data)
                if len(fixed) != len(data):
                    raise ValueError("scene adapter changed section length")
                data = fixed
        except ValueError as exc:
            raise ValueError(f"{path} {row.name} at {row.offset}: {exc}") from exc
        if offset + len(data) > world.MAX_STREAM:
            raise ValueError(f"converted stream too large: {path}")
        out.write(padding)
        out.write(data)
        ranges[row.number] = offset, len(data), kept
    _gap(source, path, end, table.sizes[file])
    emit(path, out.getvalue())
    return out.tell(), ranges


def _relocate(table, shared, pack):
    records = []
    for row in table.records:
        if row.file:
            stream = shared if row.file == 1 else pack
            offset, size, resident = stream[1][row.number]
            row = replace(row, offset=offset, size=size, resident=resident)
        records.append(row)
    sizes = table.sizes[0], shared[0], pack[0]
    data = world._encode(world.Table(table.image, tuple(records), sizes))
    # StartCrowd reads JDLZ even when the streaming probe accepts a raw table.
    if len(data) + (len(data) + 7) // 8 + 17 > world.MAX_TABLE:
        raise ValueError("converted TRACKB exceeds start scene size limit")
    return banks._literals(data)


def convert(source, emit):
    """Convert all manifest courses. Shared archives are built and emitted once."""
    scene = None
    if source.edition == _PS2:
        from pskin import convert_root, convert_texture
    elif source.edition == "Original Xbox 45410047":
        from xmesh import convert_root
        from xtex import convert as convert_texture
    elif source.edition == "GameCube USA GNDE69":
        from gscene import stream as scene
        from gtex import convert as convert_texture
        from gworld import convert_root
    else:
        raise ValueError("unsupported track edition")

    texture = _textures(convert_texture)
    for name, group in _catalog(source).items():
        shared = _stream(source, name, group[0][1], 1, emit, convert_root, texture, scene)
        for (track, _, path, tex), table in group:
            pack = _stream(source, path, table, 2, emit, convert_root, texture, scene)
            emit(track, _relocate(table, shared, pack))
            emit(tex, _standalone(source, tex, texture))
