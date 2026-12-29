"""Convert a standalone GameCube Cars/*/GEOMETRY.BIN to the port's PC mesh layout.

Only the supplied archive is used. Directory and solid metadata are little
endian. The three GX chunks inside each solid have big-endian records.
"""

from math import isfinite
from struct import Struct, iter_unpack, pack, pack_into, unpack_from
import warnings


_ROOT = 0x80134000
_DIRECTORY = 0x80134001
_SOLID = 0x80134010
_GEOMETRY = 0x80134100
_HULL = 0x80034020
_MAX_INPUT = 32 << 20
_MAX_OUTPUT = 128 << 20
_MAX_MESHES = 4096
_STRIP = Struct(">IHH4BHH")
_INDEX = {
    0x0102: Struct(">4H"),
    0x0103: Struct(">4H"),
    0x0216: Struct(">4B"),
    0x0220: Struct(">4B"),
}
_VERTEX = Struct("<6f4s2f")
_TRIANGLE = Struct("<3H")
_FLAGS = {0, 0x8000, 0x4080, 0x4180, 0x4100, 0x5180, 0xC080, 0xC180, 0xDD80}


def _chunks(data, start, end, limit):
    """List direct children only. Every byte belongs to exactly one child."""
    result = []
    while start < end:
        if len(result) == limit or end - start < 8:
            raise ValueError(f"invalid chunk sequence at 0x{start:x}")
        tag, size = unpack_from("<II", data, start)
        start += 8
        if size > end - start:
            raise ValueError(f"chunk 0x{tag:x} at 0x{start - 8:x} exceeds parent")
        result.append((tag, start, start + size))
        start += size
    return result


def _array(data, chunk, align, stride):
    tag, start, end = chunk
    pad = -start % align
    if start + pad > end or data[start:start + pad] != b"\x11" * pad:
        raise ValueError(f"bad alignment in 0x{tag:x} at 0x{start:x}")
    if (end - start - pad) % stride:
        raise ValueError(f"partial {stride}-byte record in 0x{tag:x}")
    return memoryview(data)[start + pad:end]


def _append(out, tag, payload, align=1):
    pad = -(len(out) + 8) % align
    out.extend(pack("<II", tag, len(payload) + pad))
    out.extend(b"\x11" * pad)
    out.extend(payload)


def _pad(out, align):
    # A padding chunk has its own eight-byte header.
    if len(out) % align:
        _append(out, 0, bytes(-(len(out) + 8) % align))


def _check_hull(data, chunk):
    # These named collision solids are already in the PC encoding. Validate
    # the point and adjacency ranges before moving the whole aligned chunk.
    _, start, end = chunk
    items = _chunks(data, start, end, 6)
    if start % 16 != 8 or len(items) not in (3, 6):
        raise ValueError("unsupported collision hull layout")
    for i in range(0, len(items), 3):
        group = items[i:i + 3]
        if [t for t, _, _ in group] != [0x39200, 0x39201, 0x39202]:
            raise ValueError("unsupported collision hull chunks")
        header = _array(data, group[0], 16, 88)
        points = _array(data, group[1], 16, 48)
        links = _array(data, group[2], 16, 2)
        count = len(points) // 48
        if len(header) != 88 or not 0 < count <= 256:
            raise ValueError("invalid collision hull point count")
        for j in range(count):
            n, first = unpack_from("<HH", points, j * 48 + 8)
            if n > count or 2 * (first + n) > len(links):
                raise ValueError("invalid collision hull adjacency range")
            if not all(map(isfinite, unpack_from("<3f", points, j * 48 + 16))):
                raise ValueError("non-finite collision hull point")
            if any(k >= count for k in unpack_from(f"<{n}H", links, first * 2)):
                raise ValueError("invalid collision hull neighbor")


def _bank(data):
    top = _chunks(data, 0, len(data), 8)
    if not top or top[0][0] != _ROOT:
        raise ValueError("expected GameCube geometry root 0x80134000 at offset zero")
    other = [c for c in top[1:] if c[0]]
    if other and (len(other) != 1 or other[0][0] != _HULL):
        raise ValueError("unsupported extra top-level geometry chunks")
    if other:
        _check_hull(data, other[0])
        _, begin, end = other[0]
        hull = data[begin - 8:end]
    else:
        begin, hull = len(data) + 8, b""
    items = _chunks(data, 8, top[0][2], 2 * _MAX_MESHES + 2)
    if len(items) < 3 or items[0] != (0, 16, 16) or items[1][0] != _DIRECTORY:
        raise ValueError("unsupported geometry directory layout")
    fields = _chunks(data, 24, items[1][2], 4)
    if [c[0] for c in fields] != [0x134002, 0x134003, 0x134004, 0x80134008]:
        raise ValueError("expected solid header, hashes and directory")
    if fields[0][2] != 160 or fields[3][1] != fields[3][2]:
        raise ValueError("unsupported geometry archive header")
    info = bytearray(data[32:160])
    count, = unpack_from("<I", info, 12)
    if unpack_from("<III", info, 104) != (begin - 8, len(hull), 32):
        raise ValueError("expected GameCube solid alignment 32 and valid collision range")
    if not 0 < count <= _MAX_MESHES:
        raise ValueError(f"unsupported solid count {count}")
    hashes = _array(data, fields[1], 1, 8)
    directory = _array(data, fields[2], 1, 20)
    solids = [c for c in items[2:] if c[0]]
    if (len(hashes), len(directory), len(solids)) != (8 * count, 20 * count, count):
        raise ValueError("inconsistent solid directory counts")
    if any(any(memoryview(data)[a:b]) for t, a, b in top + items if not t):
        raise ValueError("nonzero geometry padding")
    result = []
    for i, (tag, start, end) in enumerate(solids):
        key, reserved = unpack_from("<II", hashes, 8 * i)
        entry = unpack_from("<5I", directory, 20 * i)
        if (tag != _SOLID or start % 32 != 8 or reserved
                or (result and key <= result[-1][0])
                or entry != (key, start - 8, end - start + 8, 0, 0)):
            raise ValueError(f"invalid solid directory record {i} at 0x{start - 8:x}")
        result.append((key, start, end))
    return info, result, hull


def _gx(data, chunk, dynamic, texture_count, key_count, face_limit, vertex_limit):
    _, start, end = chunk
    children = _chunks(data, start, end, 4)
    tags = [c[0] for c in children]
    if tags != [0x134800, 0x134801, 0x134802]:
        raise ValueError(f"unsupported GX geometry chunks {list(map(hex, tags))}")
    header = _array(data, children[0], 16, 36)
    strips = _array(data, children[1], 16, 16)
    blob = _array(data, children[2], 32, 4)
    if len(header) != 36:
        raise ValueError("expected one 36-byte GX header")
    fmt, n, last, size, pos, normal, color, uv, r0, r1 = unpack_from(">IHH7I", header)
    if fmt >> 16 != 0x14 or fmt & 0xFFFF not in _FLAGS or r0 or r1:
        raise ValueError(f"unsupported GX header 0x{fmt:x}")
    if not 0 < n <= 4096 or len(strips) != 16 * n or len(blob) != size:
        raise ValueError("inconsistent GX strip count or blob size")
    if not (0 < pos < color < uv < normal < size) or any(v % 4 for v in (pos, color, uv, normal)):
        raise ValueError("invalid GX attribute offsets")
    if (color - pos) % 12 or (dynamic and uv - color != 4) or (not dynamic and last):
        raise ValueError("invalid GX position or color array")
    # On 0x400013 solids the third slot varies despite a single RGBA
    # entry. Keep it in the vertex identity and use the shared color.
    # On 0x13 solids the third slot directly indexes stored colors.
    if max((color - pos) // 12, (uv - color) // 4, (normal - uv) // 4,
           (size - normal) // 4, last + 1) > vertex_limit:
        raise ValueError("attribute count exceeds source vertex capacity")
    positions = list(iter_unpack(">3f", blob[pos:color]))
    normals = list(iter_unpack(">3bB", blob[normal:size]))
    uvs = list(iter_unpack(">hh", blob[uv:normal]))
    colors = [blob[j:j + 4].tobytes() for j in range(color, uv, 4)]
    if any(not all(map(isfinite, point)) for point in positions):
        raise ValueError("non-finite position")
    if any(pad for _, _, _, pad in normals):
        raise ValueError("unsupported GX normal encoding")

    vertices = bytearray()
    faces = bytearray()
    materials = bytearray()
    vertex_ids = {}
    cursor = 0
    all_flags = 0
    material = None
    first = 0
    points = set()

    def finish():
        _, tex, key, flags = material
        axes = list(zip(*(positions[i] for i in points)))
        materials.extend(pack("<3fI3fII16xII", *map(min, axes), len(faces) // 2 - first,
                              *map(max, axes), tex, key, first, flags))

    for offset, length, flags, count, group, tex, key, layout, repeated in _STRIP.iter_unpack(strips):
        index = _INDEX.get(layout)
        if index is None or flags not in _FLAGS:
            raise ValueError(f"unsupported GX strip format 0x{layout:x}, flags 0x{flags:x}")
        if (layout in (0x0103, 0x0220)) != (flags in (0, 0x8000)):
            raise ValueError(f"incompatible GX strip format 0x{layout:x}, flags 0x{flags:x}")
        if (count < 3 or length != count * index.size or repeated != length
                or offset != cursor or offset + length > pos):
            raise ValueError(f"invalid GX strip range or encoding at 0x{offset:x}")
        all_flags |= flags
        if tex >= texture_count or (key != 255 and key >= key_count):
            raise ValueError(f"invalid texture/key slots {tex}/{key} in group {group}")
        current = group, tex, key, flags
        if current != material:
            if material is not None:
                finish()
            if group != len(materials) // 60:
                raise ValueError(f"inconsistent GX material group {group}")
            first = len(faces) // 2
            points.clear()
            material = current

        if len(faces) // 6 + count - 2 > face_limit:
            raise ValueError("GX strip triangles exceed solid face count")
        cursor += length
        strip = []
        for indices in index.iter_unpack(blob[offset:cursor]):
            pi, ni, ci, ti = indices
            points.add(pi)
            vertex = vertex_ids.get(indices)
            if vertex is None:
                if (pi >= len(positions) or ni >= len(normals) or ti >= len(uvs)
                        or ci >= (last + 1 if dynamic else len(colors))):
                    raise ValueError(f"GX vertex indices {indices} outside attribute tables")
                vertex = len(vertex_ids)
                if vertex >= vertex_limit:
                    raise ValueError("distinct GX vertices exceed source vertex capacity")
                vertex_ids[indices] = vertex
                nx, ny, nz, _ = normals[ni]
                u, v = uvs[ti]
                vertices.extend(_VERTEX.pack(*positions[pi], nx / 64, ny / 64, nz / 64,
                                             colors[0 if dynamic else ci], u / 4096, v / 4096))
            strip.append(vertex)
        # Winding restarts at each strip. Do not close gaps in the original
        # solid's face count with synthetic triangles.
        for i in range(2, count):
            a, b = strip[i - 2], strip[i - 1]
            if i & 1:
                a, b = b, a
            faces.extend(_TRIANGLE.pack(a, b, strip[i]))
    finish()
    if cursor != pos or all_flags != (fmt & 0xFFFF):
        raise ValueError("inconsistent GX index span or aggregate flags")
    meta = bytearray(64)
    pack_into("<III", meta, 8, 16, fmt & 0xFFFF, len(materials) // 60)
    pack_into("<I", meta, 36, len(faces) // 6)
    pack_into("<I", meta, 52, len(vertex_ids))
    faces.extend(bytes(-len(faces) % 4))
    return meta, vertices, materials, faces


def _solid(data, key, start, end):
    chunks = _chunks(data, start, end, 8)
    fields = {c[0]: c for c in chunks}
    expected = [0x134011, 0x134012]
    for tag in (0x134013, 0x13401A):
        if tag in fields:
            expected.append(tag)
    expected.append(_GEOMETRY)
    aux = [0x134017, 0x134018, 0x134019] if 0x134017 in fields else []
    if [c[0] for c in chunks] != expected + aux:
        raise ValueError(f"unsupported solid layout {list(map(hex, fields))}")
    header = bytearray(_array(data, fields[0x134011], 16, 176))
    if len(header) != 176:
        raise ValueError("expected one solid header")
    kind, stored, faces, vertices, r0, tex, keys, r1 = unpack_from("<IIHH4B", header, 12)
    name, nul, _ = header[148:].partition(b"\x00")
    if kind not in (0x13, 0x400013) or stored != key or r0 or r1:
        raise ValueError(f"invalid solid header type 0x{kind:x} or hash 0x{stored:x}")
    if not name or not nul or not all(32 <= c <= 126 for c in name):
        raise ValueError("invalid solid name")
    tables = {}
    for tag, count in ((0x134012, tex), (0x134013, keys)):
        table = _array(data, fields[tag], 1, 8) if tag in fields else b""
        if len(table) != count * 8 or any(v for _, v in iter_unpack("<II", table)):
            raise ValueError(f"invalid hash table 0x{tag:x}")
        tables[tag] = table

    geometry = fields[_GEOMETRY]
    if (key == 0x82D7844B and name == b"ECLIPSE_KIT00_SPOILER_D" and
            kind == 0x13 and not (faces or vertices or tex or keys) and len(chunks) == 3):
        # The native reader requires a drawable mesh. Only omit the known
        # empty LOD when all three GX buffers also describe an empty mesh.
        parts = _chunks(data, geometry[1], geometry[2], 3)
        if ([c[0] for c in parts] == [0x134800, 0x134801, 0x134802]
                and _array(data, parts[0], 16, 36) == pack(">I", 0x140000) + bytes(32)
                and not _array(data, parts[1], 16, 16) and not _array(data, parts[2], 32, 4)):
            return None
    bounds = unpack_from("<3f4x3f", header, 32)
    if (not all(map(isfinite, bounds + unpack_from("<16f", header, 64)))
            or any(lo > hi for lo, hi in zip(bounds[:3], bounds[3:]))):
        raise ValueError("invalid solid bounds or transform")

    meta, verts, groups, indices = _gx(data, geometry, kind == 0x400013, tex, keys,
                                        faces, vertices)
    out = bytearray(pack("<II", _SOLID, 0))
    pack_into("<HH", header, 20, unpack_from("<I", meta, 36)[0], 0)
    _append(out, 0x134011, header)
    # TIBURON has unbound groups without a source key list. The port
    # expects the list chunk even when the corresponding count is zero.
    for tag, payload in tables.items():
        _append(out, tag, payload)
    if 0x13401A in fields:
        markers = _array(data, fields[0x13401A], 16, 80)
        if len(markers) > 127 * 80 or any(not all(map(isfinite, matrix))
                                         for matrix in iter_unpack("<16x16f", markers)):
            raise ValueError("invalid attachment markers")
        _append(out, 0x13401A, markers, 16)
    at = len(out)
    _append(out, _GEOMETRY, b"")
    _append(out, 0x134900, meta, 16)
    _append(out, 0x134B01, verts, 128)
    _append(out, 0x134B02, groups, 16)
    _append(out, 0x134B03, indices, 16)
    pack_into("<I", out, at + 4, len(out) - at - 8)
    # Preserve the GC auxiliary records. The port does not decode them.
    for tag, stride, size in zip(aux, (12, 8, 1), (12, None, 0)):
        payload = _array(data, fields[tag], 1, stride)
        if size is not None and len(payload) != size:
            raise ValueError(f"unsupported auxiliary chunk 0x{tag:x}")
        _append(out, tag, payload)
    pack_into("<I", out, 4, len(out) - 8)
    return out


def convert(data: bytes) -> bytes:
    """Convert one offset-zero GC car archive. Raise ValueError for unknown layouts."""
    if not isinstance(data, bytes) or not 8 <= len(data) <= _MAX_INPUT:
        raise ValueError("expected up to 32 MiB of GameCube GEOMETRY.BIN bytes")
    info, records, hull = _bank(data)
    solids = []
    total = len(hull)
    for key, start, end in records:
        try:
            solid = _solid(data, key, start, end)
        except ValueError as exc:
            raise ValueError(f"solid 0x{key:08x} at 0x{start - 8:x}: {exc}") from exc
        if solid is None:
            continue
        total += len(solid)
        if total > _MAX_OUTPUT:
            raise ValueError("converted geometry exceeds 128 MiB")
        solids.append((key, solid))
    if not solids:
        raise ValueError("no drawable GameCube geometry")

    # Rebuild absolute byte ranges for the port's selective car/wheel loader.
    out = bytearray(pack("<6I", _ROOT, 0, 0, 0, _DIRECTORY, 0))
    pack_into("<I", info, 12, len(solids))
    _append(out, 0x134002, info)
    _append(out, 0x134003, b"".join(pack("<II", key, 0) for key, _ in solids))
    directory = len(out) + 8
    _append(out, 0x134004, bytes(20 * len(solids)))
    _append(out, 0x80134008, b"")
    pack_into("<I", out, 20, len(out) - 24)
    for i, (key, solid) in enumerate(solids):
        _pad(out, 128)
        pack_into("<III", out, directory + 20 * i, key, len(out), len(solid))
        out.extend(solid)
    pack_into("<I", out, 4, len(out) - 8)
    _pad(out, 16)
    pack_into("<III", out, 136, len(out), len(hull), 128)
    out.extend(hull)
    _pad(out, 16)
    if len(out) > _MAX_OUTPUT:
        raise ValueError("converted archive exceeds 128 MiB")
    if len(solids) != len(records):
        warnings.warn("omitted empty GameCube LOD ECLIPSE_KIT00_SPOILER_D", stacklevel=2)
    return bytes(out)
