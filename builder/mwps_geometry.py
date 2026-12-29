"""Most Wanted PS2 USA car geometry for the local optional M3 converter.

The highest body and wing solids on SLUS_213.51 are B. Expose them under
the port's fixed _A slot names, preserving their actual faces and materials.
No PC data, executable, or game-side decompressor is needed.
"""

from math import isfinite
from struct import Struct, iter_unpack, pack, unpack_from

if __package__:
    from .pmesh import _array, _chunks, _faces
else:
    from pmesh import _array, _chunks, _faces


CAR = "BMWM3GTRE46"
_COUNTS = {CAR: 18, "BMWM3": 36, "SPOILER": 60}
_ANCHORS = (0x9DB90133, 0xD09091C6, 0x31A66786, 0xBF700A79, 0xBCF8A18B, 0xBD7CF15E)
_STRIP = Struct("<HBB4xH2x4B")
_VERTEX = Struct("<6fI2f")
_FACE = Struct("<3H")


def _check(ok, reason):
    if not ok:
        raise ValueError("MW PS2 geometry: " + reason)


def _hash(name):
    result = 0xFFFFFFFF
    for c in name:
        result = (result * 33 + c) & 0xFFFFFFFF
    return result


def _parts(data, start, end, limit):
    rows = _chunks(data, start, end, limit)
    mapping = {row[0]: row for row in rows}
    _check(len(mapping) == len(rows), "duplicate section")
    return mapping


def _solids(data, car):
    _check(car in _COUNTS and 0 < len(data) <= 8 << 20, "unsupported bank")
    root = _chunks(data, 0, len(data), 3)
    _check([t for t, _, _ in root] == [0x80134000, 0, 0] and
           all(not any(data[a:b]) for _, a, b in root[1:]), "invalid bank or padding")
    rows = _chunks(data, root[0][1], root[0][2], 1024)
    directories = [(a, b) for t, a, b in rows if t == 0x80134001]
    _check(len(directories) == 1, "missing directory")
    directory = _parts(data, *directories[0], 4)
    _check(set(directory) == {0x134002, 0x134003, 0x134004, 0x80134008}, "bank layout")
    meta = _array(data, directory[0x134002], 16, 144)
    hashes = _array(data, directory[0x134003], 1, 8)
    entries = _array(data, directory[0x134004], 1, 24)
    count = len(entries) // 24
    _check(len(meta) == 144 and unpack_from("<II", meta, 8) == (29, count)
           and count * 8 == len(hashes) and 0 < count <= 256, "directory size")
    spans = {}
    for i, (key, pos, size, raw, a, b) in enumerate(iter_unpack("<6I", entries)):
        _check(unpack_from("<II", hashes, i * 8) == (key, 0) and key not in spans
               and raw == size and not (a or b), "invalid directory entry")
        spans[key] = pos, size

    selected = []
    for t, start, end in rows:
        if t == 0x80134001:
            continue
        if not t:
            _check(not any(data[start:end]), "nonzero alignment")
            continue
        _check(t == 0x80134010, "unexpected bank member")
        parts = _parts(data, start, end, 8)
        _check(0x134011 in parts, "missing solid info")
        info = _array(data, parts[0x134011], 16, 4)
        _check(164 <= len(info) <= 224, "invalid solid header size")
        name, stop, padding = bytes(info[160:]).partition(b"\0")
        _check(stop and not any(padding) and name.startswith(car.encode("ascii") + b"_")
               and all(32 <= c <= 126 for c in name), "invalid solid name")
        key = _hash(name)
        _check(unpack_from("<I", info, 16)[0] == key and
               spans.pop(key, None) == (start - 8, end - start + 8), "solid directory mismatch")
        if not name.endswith(b"_B") or any(s in name for s in (b"DAMAGE", b"DECAL", b"DRIVER")):
            continue
        _check(unpack_from("<HH", info, 12) == (22, 64) and
               {0x134012, 0x134013, 0x80134100} <= parts.keys(), "unsupported solid")
        selected.append((name[:-1].decode("ascii") + "A", info, parts))
    _check(not spans and len(selected) == _COUNTS[car], "incomplete model set")
    return selected


def _kind(name, texture, key):
    # The fixed M3GTR03 material slots are shared with mw_m3_pack.kind.
    if name.endswith("_GLASS_A"):
        return 10
    if "HEADLIGHT_A" in name:
        return 5
    if "BRAKELIGHT_A" in name:
        return 6
    if key in (0x471A1DCA, 0x3ED70C43):
        return 9
    if key == 0x22719FA9:
        return 7
    return {0xDE3AD3C6: 0, 0xE7B0E36C: 1, 0x2590276C: 2, 0xE7B4B9F4: 3,
            0x23EF5D6C: 4, 0x721AFF7C: 7, 0x7811C149: 11, 0x4C95C6F8: 12,
            0xBD1F0E0A: 13}.get(texture, 8)


def _packet(data, n, nf, key):
    cursor = 0

    def take(addr, count, cmd, size):
        nonlocal cursor
        start = cursor + 4
        end = start + size
        _check(end <= len(data) and unpack_from("<HBB", data, cursor) == (addr, count, cmd),
               "VIF command at packet offset " + str(cursor))
        cursor = (end + 3) & ~3
        _check(not any(data[end:cursor]), "VIF padding")
        return data[start:end]

    _check(3 <= n <= 30 and 0 < nf <= n - 2 and key < 64, "packet dimensions")
    _check(take(0x8000, 1, 0x6E, 4) == bytes((n, (n - 1) // 4, 23, key * 4)), "packet header")
    head, scale, mask, tail = unpack_from("<I4sII", take(0xC001, 1, 0x6C, 16))
    _check(scale == pack("<f", .0002), "position scale")
    # MW reuses the Underground skip windows, replacing their reserved
    # second word with the signed V4-16 position scale.
    triangles = _faces(n, nf, (head, 0, mask, tail))
    bounds = unpack_from("<6f", take(0xC002, 2, 0x68, 24))
    plane = unpack_from("<4f", take(0xC004, 1, 0x6C, 16))
    _check(all(isfinite(x) and abs(x) < 32 for x in bounds) and
           all(map(isfinite, plane)), "invalid packet bounds or plane")

    # Each coordinate starts one unit below the truncated lower bound.
    # The bounds enclose the original floats with .01 margin on both sides.
    # The exporter truncates to a multiple of 1/5000, so both extrema must
    # reproduce their own bound to within one quantization step.
    groups, rem = divmod(n, 4)
    coords = []
    if groups:
        for row in iter_unpack("<12h", take(0x8005, groups * 3, 0x6D, groups * 24)):
            coords.extend(zip(row[:4], row[4:8], row[8:]))
    if rem:
        row = unpack_from(f"<{3 * rem}h", take(0x8005 + groups * 3, 3, 0x61 + 4 * (rem - 1), rem * 6))
        coords.extend(zip(row[:rem], row[rem:2 * rem], row[2 * rem:]))
    axes = []
    for axis, values in enumerate(zip(*coords)):
        origin = int(bounds[axis]) - 1
        positions = [origin + v / 5000 for v in values]
        _check(-.000001 <= bounds[axis] + .01 - min(positions) <= .000201 and
               -.000001 <= bounds[axis + 3] - .01 - max(positions) <= .000201,
               "position outside packet bounds")
        axes.append(positions)

    # UV pairs use signed 4.12 fixed point, lanes U0 V0 V1 U1. An odd
    # final vertex repeats its UV in the unused lanes without swapping.
    uv = []
    for addr, count in ((0x801D, groups * 2), (0x801D + groups * 2, (rem + 1) // 2)):
        if count:
            for u, v, y, x in iter_unpack("<4h", take(addr, count, 0x6D, count * 8)):
                uv.append((u / 4096, v / 4096))
                if len(uv) == n:
                    _check((u, v) == (y, x), "odd UV padding")
                else:
                    uv.append((x / 4096, y / 4096))
    runs = (n + 3) // 4
    normals = []
    for row in iter_unpack("<12b", take(0x804D, runs * 3, 0x6E, runs * 12)):
        normals.extend(zip(row[:4], row[4:8], row[8:]))
    _check(all(125**2 <= sum(x*x for x in v) <= 127**2 for v in normals[:n])
           and not any(map(any, normals[n:])), "invalid packed normals")
    take(0, 0, 0x14, 0)
    _check(len(data) - cursor == -cursor % 16 and not any(data[cursor:]), "VIF packet tail")
    # These packets end after the signed normals and have no color array.
    # White is the identity for the port's vertex color modulation.
    vertices = [_VERTEX.pack(*pos, *(x / 127 for x in normal), 0xFFFFFFFF, *st)
                for pos, normal, st in zip(zip(*axes), normals, uv)]
    return vertices, triangles


def _decode(data, name, info, parts):
    textures = _array(data, parts[0x134012], 1, 8)
    keys = _array(data, parts[0x134013], 1, 8)
    _check(len(textures) == info[25] * 8 and len(keys) == info[26] * 8, "material table size")
    for table in (textures, keys):
        _check(all(reserved == 0 for _, reserved in iter_unpack("<II", table)), "material record")
    low, high = unpack_from("<3f", info, 32), unpack_from("<3f", info, 48)
    _check(all(isfinite(x) for x in low + high), "solid bounds")
    _, a, b = parts[0x80134100]
    children = _chunks(data, a, b, 3)
    _check([t for t, _, _ in children] == [0x134A00, 0x134A01, 0x134A02], "PS2 mesh layout")
    header = _array(data, children[0], 16, 20)
    strips = _array(data, children[1], 16, _STRIP.size)
    blob = _array(data, children[2], 16, 16)
    _check(len(header) == 20, "geometry header size")
    version, flags, count, size, a, b = unpack_from("<HH4I", header)
    _check(version == 32 and 0 < count <= 4096 and not (a or b) and
           len(strips) == count * _STRIP.size and size == len(blob), "packet directory")
    vertices, indices, groups = bytearray(), bytearray(), []
    ids = {}
    cursor = combined = 0
    binding = None
    for mode, n, nf, offset, units, group, tex, k in _STRIP.iter_unpack(strips):
        end = cursor + units * 16
        _check(mode in (0x4080, 0x4180) and offset * 16 == cursor and cursor < end <= size,
               "packet span or flags")
        _check(tex < info[25] and k < info[26], "material index")
        texture = unpack_from("<I", textures, tex * 8)[0]
        key = unpack_from("<I", keys, k * 8)[0]
        material = _kind(name, texture, key), key, mode
        if group == len(groups):
            binding = tex, k, mode
            groups.append((*material, len(indices) // 2, 0))
        _check(group == len(groups) - 1 and binding == (tex, k, mode), "packet material order")
        groups[-1] = (*material, groups[-1][3], groups[-1][4] + 3 * nf)
        packet, faces = _packet(blob[cursor:end], n, nf, k)
        local = []
        for vertex in packet:
            index = ids.get(vertex)
            if index is None:
                _check(all(a <= v <= b for a, v, b in zip(low, unpack_from("<3f", vertex), high)),
                       "position outside solid bounds")
                index = len(ids)
                _check(index < 65536, "vertex index overflow")
                ids[vertex] = index
                vertices.extend(vertex)
            local.append(index)
        for i, j, k in faces:
            indices.extend(_FACE.pack(local[i], local[j], local[k]))
        cursor = end
        combined |= mode
    # The solid header is a capacity. Both style 28 B solids reserve
    # more faces than their complete, mask-checked strip packets emit.
    capacity = unpack_from("<I", info, 20)[0]
    faces = len(indices) // 6
    extra = name in ("SPOILER_STYLE28_A", "SPOILER_STYLE28_CF_A") and (capacity, faces) == (256, 248)
    _check(cursor == size and combined == flags and (capacity == faces or extra), "mesh totals")
    return name, bytes(vertices), bytes(indices), groups


def models(data, car=CAR):
    """Yield canonical slots, 36-byte vertices, u16 triangles and indexed batches."""
    for name, info, parts in _solids(data, car):
        yield _decode(data, name, info, parts)


def attachment_points(data):
    """Yield original GTR light and exhaust transforms in the port's slot order."""
    found = {}
    for name, _, parts in _solids(data, CAR):
        if name not in (CAR + "_BASE_A", CAR + "_KIT00_BODY_A"):
            continue
        _check(0x13401A in parts, "missing attachment table")
        markers = _array(data, parts[0x13401A], 16, 80)
        for key, matrix in iter_unpack("<I12x64s", markers):
            if key not in _ANCHORS:
                continue
            values = unpack_from("<16f", matrix)
            _check(key not in found and all(map(isfinite, values)) and
                   values[3::4] == (0., 0., 0., 1.), "invalid attachment transform")
            found[key] = pack("<I", key) + matrix
    _check(len(found) == len(_ANCHORS), "incomplete attachment set")
    for key in _ANCHORS:
        yield found[key]
