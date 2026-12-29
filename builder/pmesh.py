"""Convert standalone PS2 Underground USA Cars/*/GEOMETRY.BIN draw packets.

The archive and port writer share their structure with the GameCube reader.
Only the supplied PS2 bytes are used. No game code is executed.
"""

from math import hypot, isfinite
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
_STRIP = Struct("<HBB4xH2x4B")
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
        raise ValueError("expected PS2 geometry root 0x80134000 at offset zero")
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
    if unpack_from("<III", info, 104) != (begin - 8, len(hull), 16):
        raise ValueError("expected PS2 solid alignment 16 and valid collision range")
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
        if (tag != _SOLID or start % 16 != 8 or reserved
                or (result and key <= result[-1][0])
                or entry != (key, start - 8, end - start + 8, 0, 0)):
            raise ValueError(f"invalid solid directory record {i} at 0x{start - 8:x}")
        result.append((key, start, end))
    return info, result, hull


def _faces(count, expected, masks):
    """Resolve PS2 strip restart bits in the two overlapping VU windows."""
    group = (count - 1) // 4
    a, reserved, c, tail = masks
    head = c if group == 7 else tail if group == 3 else a
    if (reserved or head & 0x7000 != 0x6000 or head & ~0x786FFF or tail & ~0x43FFFF or
            (a and group in (3, 7)) or (c and group != 7) or (tail and group < 3)):
        raise ValueError("invalid PS2 triangle mask")
    skip = [(head >> (14 - i)) & 1 for i in range(min(15, count))]
    if count >= 16:
        rest = [(tail >> (group * 4 + 5 - i)) & 1 for i in range(16, count)]
        # The windows can leave the middle lane implicit. A new strip
        # always suppresses exactly two kicks. Recover that bit by parity,
        # independently of the packet face count, then check the result.
        skip.append((sum(skip) + sum(rest)) & 1)
        skip.extend(rest)
    # The low bits of the second window repeat part of the first one.
    # Validate all represented lanes, even those not needed to decode.
    if group >= 4:
        window = sum(1 << (group*4 + 5 - i)
                     for i in range(group*4 - 12, count) if skip[i])
        if tail & 0x3FFFF != window:
            raise ValueError("inconsistent PS2 restart windows")
    elif head & ((1 << max(0, 15 - count)) - 1):
        raise ValueError("PS2 restart past end of packet")
    faces = []
    start = 0
    i = 0
    while i < count:
        if skip[i]:
            if i + 2 >= count or not skip[i + 1] or skip[i + 2]:
                raise ValueError("invalid PS2 triangle restart")
            start = i
            i += 2
        a, b = i - 2, i - 1
        if (i - start) & 1:
            a, b = b, a
        faces.append((a, b, i))
        i += 1
    if len(faces) != expected:
        raise ValueError("PS2 triangle count disagrees with restart mask")
    return faces


def _derived_normals(positions, triangles):
    # Unlit packets lack the normal UNPACK command. Use the actual face
    # areas, with strip winding already resolved, for the host declaration.
    totals = [[0., 0., 0.] for _ in positions]
    for i, j, k in triangles:
        x, y, z = (b - a for a, b in zip(positions[i], positions[j]))
        u, v, w = (c - a for a, c in zip(positions[i], positions[k]))
        product = (y*w - z*v, z*u - x*w, x*v - y*u)
        for index in (i, j, k):
            for axis in range(3):
                totals[index][axis] += product[axis]
    for normal in totals:
        length = hypot(*normal)
        if not isfinite(length):
            raise ValueError("non-finite unlit PS2 normal")
        # For zero-area or exactly opposing incident faces, preserve the
        # zero sum. There is no source lighting direction for these slots.
        yield tuple(x / length for x in normal) if length else tuple(normal)


def _packet(packet, flags, n, nf, key):
    cursor = 0

    def take(addr, count, command, size):
        nonlocal cursor
        if (cursor + 4 + size > len(packet)
                or unpack_from("<HBB", packet, cursor) != (addr, count, command)):
            raise ValueError(f"invalid VIF command at packet offset {cursor}")
        cursor += 4 + size
        return packet[cursor - size:cursor]

    if not 3 <= n <= 30 or take(0x8000, 1, 0x6E, 4) != bytes((n, (n-1)//4, n*3, key*4 & 255)):
        raise ValueError("invalid PS2 packet header")
    masks = unpack_from("<4I", take(0xC001, 1, 0x6C, 16))
    triangles = _faces(n, nf, masks)
    bounds = unpack_from("<6f", take(0xC002, 2, 0x68, 24))
    positions = []
    groups, tail = divmod(n, 4)
    if groups:
        payload = take(0xC004, groups * 3, 0x6C, groups * 48)
        for row in iter_unpack("<12f", payload):
            positions.extend(zip(row[:4], row[4:8], row[8:]))
    if tail:
        payload = take(0xC004 + groups * 3, 3, 0x60 + (tail - 1) * 4, tail * 12)
        row = unpack_from(f"<{tail*3}f", payload)
        positions.extend(zip(row[:tail], row[tail:tail*2], row[tail*2:]))
    if not all(map(isfinite, bounds)):
        raise ValueError("non-finite packet bounds")
    for axis, values in enumerate(zip(*positions)):
        if (not all(map(isfinite, values)) or abs(min(values) - .01 - bounds[axis]) > .00002
                or abs(max(values) + .01 - bounds[axis+3]) > .00002):
            raise ValueError("PS2 positions outside packet bounds")

    uv = []
    # One V4 holds (u0,v0,v1,u1). The final odd pair uses V2.
    for u, v, w, t in iter_unpack("<4f", take(0xC01C, n//2, 0x6C, (n//2)*16)):
        uv.extend(((u, v), (t, w)))
    if n % 2:
        uv.append(unpack_from("<2f", take(0xC01C + n//2, 1, 0x64, 8)))
    colors = take(0xC02C, n, 0x6E, n*4)
    if flags & 0x4000:
        normals = []
        runs = (n + 3) // 4
        for row in iter_unpack("<12b", take(0x804C, runs*3, 0x6E, runs*12)):
            normals.extend(zip(row[:4], row[4:8], row[8:]))
        if any(not any(v) or -128 in v for v in normals[:n]):
            raise ValueError("invalid signed PS2 normal")
        normals = [tuple(x / 127 for x in normal) for normal in normals[:n]]
    else:
        normals = list(_derived_normals(positions, triangles))
    take(0, 0, 0x14, 0)
    if len(packet) - cursor != -cursor % 16 or any(packet[cursor:]):
        raise ValueError("bad PS2 VIF tail")
    vertices = []
    for i, (u, v) in enumerate(uv):
        if not isfinite(u) or not isfinite(v) or colors[4*i+3] != 127:
            raise ValueError("invalid PS2 UV or unsupported alpha")
        rgba = bytes(colors[4*i:4*i+3]) + b"\xff"
        vertices.append(_VERTEX.pack(*positions[i], *normals[i], rgba, u, v))
    return vertices, triangles, positions


def _ps2(data, chunk, tex_count, key_count, face_limit, vertex_limit, bounds):
    children = _chunks(data, chunk[1], chunk[2], 3)
    if [tag for tag, _, _ in children] != [0x134A00, 0x134A01, 0x134A02]:
        raise ValueError("unsupported PS2 mesh chunks")
    header = _array(data, children[0], 16, 20)
    strips = _array(data, children[1], 16, 16)
    blob = _array(data, children[2], 16, 16)
    if len(header) != 20:
        raise ValueError("expected PS2 mesh header")
    fmt, flags, count, size, r0, r1 = unpack_from("<HH4I", header)
    if (fmt != 24 or count > 4096 or r0 or r1 or len(strips) != count * 16 or len(blob) != size):
        raise ValueError("invalid PS2 packet directory")
    if count == 0:
        if size or flags or face_limit:
            raise ValueError("incomplete PS2 mesh")
        return None
    vertices, groups, indices = bytearray(), bytearray(), bytearray()
    ids = {}
    source_vertices = set()
    packet_counts = []
    cursor = combined = first = 0
    material = None
    points = []

    def finish():
        _, tex, key, mode = material
        axes = tuple(zip(*points))
        groups.extend(pack("<3fI3fII16xII", *map(min, axes), len(indices)//2 - first,
                           *map(max, axes), tex, key, first, mode))

    for mode, n, nf, offset, units, group, tex, key in _STRIP.iter_unpack(strips):
        end = cursor + units * 16
        if mode not in _FLAGS or offset*16 != cursor or end > size or not units:
            raise ValueError("invalid PS2 packet span or flags")
        if tex >= tex_count or (key != 255 and key >= key_count):
            raise ValueError("invalid PS2 material binding")
        combined |= mode
        current = group, tex, key, mode
        if current != material:
            if material is not None:
                finish()
            if group != len(groups)//60:
                raise ValueError("unordered PS2 material group")
            material = current
            first = len(indices)//2
            points.clear()
        packet, faces, positions = _packet(blob[cursor:end], mode, n, nf, key)
        for axis, values in enumerate(zip(*positions)):
            if min(values) < bounds[axis] - .00001 or max(values) > bounds[axis+3] + .00001:
                raise ValueError("PS2 vertex outside solid bounds")
        points.extend(positions)
        packet_counts.append(n)
        cursor = end
        local = []
        for vertex in packet:
            # Unlit source vertices have no normal. The derived normal can
            # split one original vertex across independently lit faces.
            source_vertices.add(vertex if mode & 0x4000 else vertex[:12] + vertex[24:])
            index = ids.get(vertex)
            if index is None:
                index = len(ids)
                if index >= 65536:
                    raise ValueError("PS2 mesh exceeds u16 index capacity")
                ids[vertex] = index
                vertices.extend(vertex)
            local.append(index)
        for i, j, k in faces:
            indices.extend(_TRIANGLE.pack(local[i], local[j], local[k]))
    finish()
    if cursor != size or combined != flags or len(indices)//6 > face_limit:
        raise ValueError("inconsistent PS2 mesh totals")
    if not len(source_vertices) <= vertex_limit <= sum(packet_counts):
        raise ValueError("inconsistent PS2 source vertex capacity")
    meta = bytearray(64)
    pack_into("<III", meta, 8, 16, flags, len(groups)//60)
    pack_into("<I", meta, 36, len(indices)//6)
    pack_into("<I", meta, 52, len(ids))
    indices.extend(bytes(-len(indices) % 4))
    return meta, vertices, groups, indices, packet_counts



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
    bounds = unpack_from("<3f4x3f", header, 32)
    geometry_data = _ps2(data, geometry, tex, keys, faces, vertices, bounds)
    if geometry_data is None:
        if (key == 0x82D7844B and name == b"ECLIPSE_KIT00_SPOILER_D"
                and kind == 0x13 and not (vertices or tex or keys) and len(chunks) == 3):
            return None
        raise ValueError("unexpected empty PS2 mesh")
    if (not all(map(isfinite, bounds + unpack_from("<16f", header, 64)))
            or any(lo > hi for lo, hi in zip(bounds[:3], bounds[3:]))):
        raise ValueError("invalid solid bounds or transform")

    meta, verts, groups, indices, packet_counts = geometry_data
    if (kind >> 16) != (meta[13] & 0x40):
        raise ValueError("inconsistent PS2 lighting flag")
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
    # Preserve the PS2 auxiliary records. The port does not decode them.
    for tag, stride, size in zip(aux, (12, 8, 12), (12, None, None)):
        payload = _array(data, fields[tag], 1, stride)
        if size is not None and len(payload) != size:
            raise ValueError(f"unsupported auxiliary chunk 0x{tag:x}")
        if tag == 0x134019:
            for _, _, packet, lane in iter_unpack("<IIHH", payload):
                if packet >= len(packet_counts) or lane >= packet_counts[packet]:
                    raise ValueError("out-of-range PS2 auxiliary packet reference")
        _append(out, tag, payload)
    pack_into("<I", out, 4, len(out) - 8)
    return out


def convert(data: bytes) -> bytes:
    """Convert one offset-zero PS2 car archive. Raise ValueError for unknown layouts."""
    if not isinstance(data, bytes) or not 8 <= len(data) <= _MAX_INPUT:
        raise ValueError("expected up to 32 MiB of PS2 GEOMETRY.BIN bytes")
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
        raise ValueError("no drawable PS2 geometry")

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
        warnings.warn("omitted empty PS2 LOD ECLIPSE_KIT00_SPOILER_D", stacklevel=2)
    return bytes(out)
