"""Read Underground PS2 USA track sections from an indexed console source.

Use Track(source, 1001).section("Z17") for a single converted section.
A separate TEX1001TRACK.BIN uses convert_section(source.read(path)).
Both return (bytes, resident_size). Geometry callbacks receive a root
and its absolute input and output offsets. Texture callbacks receive
one standalone root and return a standalone root.

Only static geometry is decoded here. The host track reader only accepts
a 24-byte vertex. Skinned crowds require blend data (see docs/TRACK.md).
No original game files are written by these functions.
"""

import math
from struct import Struct, iter_unpack, pack, pack_into, unpack_from

if __package__:
    from . import pmesh, psdata, world
else:
    import pmesh
    import psdata
    import world


class SkinnedGeometry(ValueError):
    """A PS2 animated solid cannot be represented as a static 24-byte vertex."""


_VERTEX = Struct("<3f4B2f")
_STATIC = {0, 0x40, 0x1000, 0x8000}
_SOLID = 0x80134010
_GEOMETRY = 0x80134100


def _static_packet(data, n, count, key):
    # Same strip restart and VIF command sequence as pmesh for unlit
    # vertices. Track data carries RGBA and does not need derived normals.
    cursor = 0

    def take(addr, entries, command, size):
        nonlocal cursor
        if cursor + 4 + size > len(data) or unpack_from("<HBB", data, cursor) != (
            addr,
            entries,
            command,
        ):
            raise ValueError(f"invalid static VIF command at {cursor}")
        cursor += size + 4
        return data[cursor - size : cursor]

    if not 3 <= n <= 30 or take(0x8000, 1, 0x6E, 4) != bytes(
        (n, (n - 1) // 4, n * 3, key * 4 & 255)
    ):
        raise ValueError("invalid static VIF vertex count or material")
    faces = pmesh._faces(n, count, unpack_from("<4I", take(0xC001, 1, 0x6C, 16)))
    bounds = unpack_from("<6f", take(0xC002, 2, 0x68, 24))
    groups, tail = divmod(n, 4)
    positions = []
    if groups:
        for row in iter_unpack("<12f", take(0xC004, groups * 3, 0x6C, groups * 48)):
            positions.extend(zip(row[:4], row[4:8], row[8:]))
    if tail:
        row = unpack_from(
            f"<{tail * 3}f", take(0xC004 + groups * 3, 3, 0x60 + (tail - 1) * 4, 12 * tail)
        )
        positions.extend(zip(row[:tail], row[tail : 2 * tail], row[2 * tail :]))
    for axis, values in enumerate(zip(*positions)):
        # A fixed car-scale tolerance rejects rounded f32 values at the
        # city perimeter. Allow one additional f32 unit at world scale.
        if (
            not all(map(math.isfinite, values))
            or not math.isclose(bounds[axis], min(values) - 0.01, rel_tol=2**-23, abs_tol=2e-5)
            or not math.isclose(bounds[axis + 3], max(values) + 0.01, rel_tol=2**-23, abs_tol=2e-5)
        ):
            raise ValueError("PS2 track packet positions outside bounds")

    uv = []
    for u, v, w, t in iter_unpack("<4f", take(0xC01C, n // 2, 0x6C, (n // 2) * 16)):
        uv.extend(((u, v), (t, w)))
    if n % 2:
        uv.append(unpack_from("<2f", take(0xC01C + n // 2, 1, 0x64, 8)))
    colors = take(0xC02C, n, 0x6E, n * 4)
    take(0, 0, 0x14, 0)
    if len(data) - cursor != -cursor % 16 or any(data[cursor:]):
        raise ValueError("bad static VIF tail")
    vertices = []
    for i, (u, v) in enumerate(uv):
        r, g, b, a = colors[4 * i : 4 * i + 4]
        if not math.isfinite(u) or not math.isfinite(v) or a > 127:
            raise ValueError("invalid track UV or alpha")
        # D3DCOLOR stores BGRA. PS2 uses seven alpha bits. Preserve the
        # opaque endpoint and the known high bits on translucent vertices.
        vertices.append(_VERTEX.pack(*positions[i], b, g, r, 255 if a == 127 else 2 * a, u, v))
    return vertices, faces, positions


def _draw(data, chunk, tex_count, key_count, face_limit, bounds):
    items = pmesh._chunks(data, chunk[1], chunk[2], 3)
    if [k for k, _, _ in items] != [0x134A00, 0x134A01, 0x134A02]:
        raise ValueError("unsupported PS2 track draw layout")
    header = pmesh._array(data, items[0], 16, 20)
    strips = pmesh._array(data, items[1], 16, 16)
    blob = pmesh._array(data, items[2], 16, 16)
    if len(header) != 20:
        raise ValueError("invalid PS2 track draw header")
    fmt, flags, count, size, r0, r1 = unpack_from("<HH4I", header)
    if (
        fmt != 24
        or flags not in _STATIC
        or r0
        or r1
        or count > 4096
        or len(strips) != count * 16
        or len(blob) != size
    ):
        raise ValueError("invalid PS2 static packet directory")
    if not count and (size or flags or face_limit or tex_count or key_count):
        raise ValueError("invalid empty PS2 track mesh")

    vertices, materials, indices = bytearray(), bytearray(), bytearray()
    ids = {}
    cursor = first = combined = 0
    previous = None
    points = []

    def finish():
        _group, texture, key, mode = previous
        axes = tuple(zip(*points))
        materials.extend(
            pack(
                "<3fI3fII16xII",
                *map(min, axes),
                len(indices) // 2 - first,
                *map(max, axes),
                texture,
                key,
                first,
                mode,
            )
        )

    for mode, n, faces, offset, units, group, texture, key in pmesh._STRIP.iter_unpack(strips):
        end = cursor + units * 16
        if mode not in _STATIC or offset * 16 != cursor or end > size or not units:
            raise ValueError("invalid PS2 static packet range or mode")
        if texture >= tex_count or (key != 255 and key >= key_count):
            raise ValueError("invalid static material binding")
        combined |= mode
        current = group, texture, key, mode
        if previous != current:
            if previous is not None:
                finish()
            if group != len(materials) // 60:
                raise ValueError("nonconsecutive PS2 material groups")
            previous = current
            first = len(indices) // 2
            points.clear()
        packet, triangles, positions = _static_packet(blob[cursor:end], n, faces, key)
        cursor = end
        for axis, values in enumerate(zip(*positions)):
            if min(values) < bounds[axis] - 1e-5 or max(values) > bounds[axis + 3] + 1e-5:
                raise ValueError("PS2 track vertex outside solid bounds")
        points.extend(positions)
        local = []
        for vertex in packet:
            index = ids.get(vertex)
            if index is None:
                index = len(ids)
                if index >= 65536:
                    raise ValueError("track mesh exceeds 16-bit index range")
                ids[vertex] = index
                vertices.extend(vertex)
            local.append(index)
        for i, j, k in triangles:
            indices.extend(pack("<3H", local[i], local[j], local[k]))
    if previous is not None:
        finish()
    if cursor != size or combined != flags or len(indices) // 6 > face_limit:
        raise ValueError("inconsistent PS2 track mesh totals")
    meta = bytearray(64)
    pack_into("<3I", meta, 8, 16, flags, len(materials) // 60)
    pack_into("<I", meta, 36, len(indices) // 6)
    pack_into("<I", meta, 52, len(ids))
    indices.extend(bytes(-len(indices) % 4))
    return meta, vertices, materials, indices


def _solid(out, data, chunk, key):
    items = pmesh._chunks(data, chunk[1], chunk[2], 4)
    # TRFE_ROAD02_A in FrontB carries four TRFE_ROAD02_FLARE matrices.
    markers = b""
    if len(items) == 4 and items[-2][0] == 0x13401A:
        markers = pmesh._array(data, items.pop(-2), 16, 80)
        if (key != 0x511B60F7 or len(markers) != 4 * 80
                or any(h != 0x41C64B20 for h, in iter_unpack("<I76x", markers))
                or any(not all(map(math.isfinite, matrix)) for matrix in iter_unpack("<16x16f", markers))):
            raise ValueError("invalid tunnel marker array")
    tags = [k for k, _, _ in items]
    if tags not in ([0x134011, 0x134012, _GEOMETRY], [0x134011, 0x134012, 0x134013, _GEOMETRY]):
        raise ValueError("unsupported solid children")
    header = bytearray(pmesh._array(data, items[0], 16, 176))
    if len(header) != 176:
        raise ValueError("invalid track solid header")
    kind, stored, ft, vt, bones, nt, nk, reserved = unpack_from("<IIHH4B", header, 12)
    if kind not in (0x13, 0x400013) or stored != key or reserved:
        raise ValueError("invalid solid type or hash")
    if bones:
        raise SkinnedGeometry(f"skinned PS2 solid {key:08X} has {bones} bones")
    name, nul, _ = header[148:].partition(b"\0")
    bounds = unpack_from("<3f4x3f", header, 32)
    # Authored empty models retain their directory slot with inverted
    # FLT_MAX bounds. Require the exact sentinel and an empty draw.
    maximum = float.fromhex("0x1.fffffep127")
    empty = not (ft or vt or nt or nk)
    if (
        not name
        or not nul
        or any(c < 32 or c > 126 for c in name)
        or not all(map(math.isfinite, bounds + unpack_from("<16f", header, 64)))
        or (empty and bounds != (maximum,) * 3 + (-maximum,) * 3)
        or (not empty and any(a > b for a, b in zip(bounds[:3], bounds[3:])))
    ):
        raise ValueError("invalid solid name, transform or bounds")
    if nk and len(items) != 4:
        raise ValueError("missing material keys")
    for part, count in zip(items[1:-1], (nt, nk)):
        table = pmesh._array(data, part, 1, 8)
        if len(table) != count * 8 or any(v for _, v in iter_unpack("<II", table)):
            raise ValueError("invalid PS2 solid references")

    meta, vertices, groups, indices = _draw(data, items[-1], nt, nk, ft, bounds)
    # Counts are capacities. J30 and D1 even reserve unused vertices.
    if len(vertices) > vt * _VERTEX.size or bool(vt) != bool(vertices):
        raise ValueError("inconsistent PS2 vertex declaration")
    pack_into("<HH", header, 20, unpack_from("<I", meta, 36)[0], 0)
    pmesh._pad(out, 16)
    start = len(out)
    pmesh._append(out, _SOLID, b"")
    pmesh._append(out, 0x134011, header, 16)
    for tag, a, b in items[1:-1]:
        pmesh._append(out, tag, data[a:b])
    if markers:
        pmesh._append(out, 0x13401A, markers, 16)
    draw = len(out)
    pmesh._append(out, _GEOMETRY, b"")
    pmesh._append(out, 0x134900, meta, 16)
    pmesh._append(out, 0x134B01, vertices, 128)
    pmesh._append(out, 0x134B02, groups, 16)
    pmesh._append(out, 0x134B03, indices, 16)
    pack_into("<I", out, draw + 4, len(out) - draw - 8)
    pack_into("<I", out, start + 4, len(out) - start - 8)


def _geometry(data):
    if not 16 <= len(data) <= world.MAX_SECTION:
        raise ValueError("invalid track geometry size")
    if unpack_from("<II", data) != (world.MESH, len(data) - 8):
        raise ValueError("expected one PS2 track geometry root")
    parts = pmesh._chunks(data, 8, len(data), 4098)
    if (
        len(parts) < 3
        or parts[0][0]
        or parts[1][0] != 0x80134001
        or any(k != _SOLID for k, _, _ in parts[2:])
    ):
        raise ValueError("invalid embedded PS2 directory")
    if any(data[16 : parts[0][2]]):
        raise ValueError("nonzero PS2 mesh padding")
    _, begin, end = parts[1]
    directory = pmesh._chunks(data, begin, end, 3)
    if [tag for tag, _, _ in directory] != [0x134002, 0x134003, 0x80134008]:
        raise ValueError("unsupported track directory fields")
    if directory[2][1] != directory[2][2]:
        raise ValueError("unexpected embedded PS2 directory data")
    info = pmesh._array(data, directory[0], 1, 128)
    hashes = pmesh._array(data, directory[1], 1, 8)
    if (
        len(info) != 128
        or unpack_from("<I", info, 12)[0] != len(parts) - 2
        or len(hashes) != 8 * (len(parts) - 2)
    ):
        raise ValueError("inconsistent track solid count")
    out = bytearray(pack("<4I", world.MESH, 0, 0, 0))
    # Preserve the source bank information. Embedded directories have
    # no 0x134004 list of absolute solid offsets to rewrite.
    out.extend(data[begin - 8 : end])
    previous = -1
    for part, (key, spare) in zip(parts[2:], iter_unpack("<II", hashes)):
        if spare or key < previous:
            raise ValueError("invalid PS2 solid hash table")
        previous = key
        _solid(out, data, part, key)
        if len(out) > world.MAX_SECTION:
            raise ValueError("converted geometry too large")
    pack_into("<I", out, 4, len(out) - 8)
    return bytes(out)


_relocate = world.at_zero(_geometry)


def convert_root(data: bytes, source_offset: int = 0, output_offset: int = 0) -> bytes:
    """Convert one embedded static geometry bank to a 128-byte aligned target."""
    if min(source_offset, output_offset) < 0:
        raise ValueError("negative geometry offset")
    return _relocate(data, source_offset, output_offset)


def convert_texture(data: bytes) -> bytes:
    """Return exactly one PC texture root, excluding standalone file padding."""
    packed = psdata.convert_textures(data)
    chunks = list(world._chunks(packed))
    if (
        not chunks
        or chunks[0][0] != world.TEXTURE
        or any(k or any(packed[a + 8 : b]) for k, a, b in chunks[1:])
    ):
        raise ValueError("unexpected PS2 texture adapter output")
    return packed[: chunks[0][2]]


def convert_section(
    data, *, mesh=convert_root, texture=convert_texture, source_offset=0, output_offset=0
):
    """Return one section and its resident size. Do not discard failed chunks."""
    return world.convert_section(
        data, mesh=mesh, texture=texture, source_offset=source_offset, output_offset=output_offset
    )


class Track:
    """Resolve PS2 ZDIR hashed paths and read only requested section ranges."""

    def __init__(self, source, number):
        if not isinstance(number, int) or not 1000 <= number <= 9999:
            raise ValueError("expected four-digit PS2 track number")
        self.source = source
        self.number = number
        name = f"Tracks/TRACKB{number}.lzc"
        size = source.size(name)
        if not 0 < size <= world.MAX_TABLE:
            raise ValueError("invalid TRACKB length")
        self.data = source.read(name)
        if len(self.data) != size:
            raise ValueError("short TRACKB read")
        self.table = world.read_table(self.data)
        matches = []
        for letter in "ABCEX":
            main = f"Tracks/STREAML1R{letter}"
            stream, pack_name = main + ".BUN", f"{main}_{number}.BUN"
            try:
                sizes = source.size(stream), source.size(pack_name)
            except KeyError:
                continue
            if sizes == self.table.sizes[1:]:
                matches.append((name, stream, pack_name))
        if len(matches) != 1:
            raise ValueError(f"cannot uniquely match PS2 archive sizes for {number}")
        self.names = matches[0]

    def normalize_table(self):
        """Diagnostic 56-byte directory for the unchanged PS2 stream offsets."""
        return world.normalize_table(self.data)

    def section(self, name, *, mesh=convert_root, texture=convert_texture, output_offset=0):
        """Convert a named or numbered section, never a partial section."""
        matches = [r for r in self.table.records if r.file and name in (r.name, r.number)]
        if len(matches) != 1:
            raise ValueError(f"no unique PS2 stream section for {name}")
        r = matches[0]
        raw = self.source.read(self.names[r.file], r.offset, r.size)
        if len(raw) != r.size:
            raise ValueError(f"short PS2 section read for {r.name}")
        return convert_section(
            raw, mesh=mesh, texture=texture, source_offset=r.offset, output_offset=output_offset
        )

    def size(self, name):
        return self.source.size(name)

    def read(self, name, offset=0, length=None):
        return self.source.read(name, offset, length)


def convert(source, number, *, mesh=convert_root, texture=convert_texture):
    """Require every root to convert. The default mesh reader rejects skinned crowds."""
    return world.convert(Track(source, number), number, mesh=mesh, texture=texture)
