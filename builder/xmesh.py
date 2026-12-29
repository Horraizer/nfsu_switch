"""Translate Underground Xbox solids to the host engine's geometry format.

convert() accepts a whole CARS/*/GEOMETRY.BIN. convert_root() accepts just
one solid list, including its chunk header. Its two offsets locate that
header in the input and output banks. The caller owns the surrounding bank.
All binary fields are little endian. No donor geometry is read.
"""

import math
import struct


_ROOT = 0x80134000
_HEADER = 0x80134001
_INFO = 0x134002
_HASHES = 0x134003
_DIRECTORY = 0x134004
_MESH = 0x80134010
_SOLID = 0x134011
_TEXTURES = 0x134012
_KEYS = 0x134013
_MARKERS = 0x13401A
_GEOMETRY = 0x80134100
_XBOX = 0x134B00
_HOST = 0x134900
_VERTICES = 0x134B01
_MATERIALS = 0x134B02
_INDICES = 0x134B03
_AUX = 0x80034020


def _need(valid, message):
    if not valid:
        raise ValueError(message)


def _u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def _set(data, offset, value):
    _need(0 <= value <= 0xFFFFFFFF, "geometry value outside u32")
    struct.pack_into("<I", data, offset, value)


def _chunks(data, begin, end):
    while begin < end:
        _need(end - begin >= 8, "short geometry chunk header")
        kind, size = struct.unpack_from("<II", data, begin)
        start = begin + 8
        _need(size <= end - start, f"chunk {kind:#x} outside parent at {begin}")
        yield kind, start, start + size
        begin = start + size


def _parts(data, bounds, required):
    result = {}
    for kind, a, b in _chunks(data, *bounds):
        _need(kind not in result, f"duplicate geometry chunk {kind:#x}")
        result[kind] = a, b
    for kind in required:
        _need(kind in result, f"missing geometry chunk {kind:#x}")
    return result


def _payload(data, base, bounds, alignment=1):
    a, b = bounds
    pad = -(base + a) % alignment
    _need(a + pad <= b and data[a:a + pad] == b"\x11" * pad,
          f"bad alignment prefix at {base + a}")
    return data[a + pad:b]


class _Writer:
    def __init__(self, base):
        self.base = base
        self.data = bytearray()

    def begin(self, kind):
        at = len(self.data)
        self.data.extend(struct.pack("<II", kind, 0))
        return at

    def finish(self, at):
        _set(self.data, at + 4, len(self.data) - at - 8)

    def leaf(self, kind, payload, alignment=1):
        at = self.begin(kind)
        self.data.extend(b"\x11" * (-(self.base + len(self.data)) % alignment))
        self.data.extend(payload)
        self.finish(at)
        return at + 8

    def pad(self, alignment, required=False):
        gap = -(self.base + len(self.data)) % alignment
        if gap or required:
            if gap < 8:
                gap += alignment
            self.leaf(0, bytes(gap - 8))


def _normals(vertices, triangles):
    # A few low-detail headlight meshes have only position/color/UV.
    # Area-weight the incident Xbox triangles in the stored coordinate order.
    positions = [struct.unpack_from("<3f", vertices, i)
                 for i in range(0, len(vertices), 24)]
    totals = [[0.0, 0.0, 0.0] for _ in positions]
    for i, j, k in struct.iter_unpack("<3H", triangles):
        a, b, c = positions[i], positions[j], positions[k]
        ux, uy, uz = (x - y for x, y in zip(b, a))
        vx, vy, vz = (x - y for x, y in zip(c, a))
        cross = (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx)
        for index in (i, j, k):
            for axis in range(3):
                totals[index][axis] += cross[axis]
    for vector in totals:
        length = math.hypot(*vector)
        _need(length > 0 and math.isfinite(length), "cannot derive vertex normal")
        yield struct.pack("<3f", *(v / length for v in vector))


def _vertices(raw, stride, car, triangles):
    if stride == 24 and not car:
        return raw
    out = bytearray()
    if stride == 24:
        for i, normal in enumerate(_normals(raw, triangles)):
            p = i * 24
            out.extend(raw[p:p + 12] + normal + raw[p + 12:p + 24])
    elif stride == 36:
        for p in range(0, len(raw), stride):
            out.extend(raw[p:p + 12] + raw[p + 24:p + 36] + raw[p + 12:p + 24])
    else:
        # Xbox blend indices address the first of three transform rows.
        # Host indices are floats relative to the material's byte palette.
        for p in range(0, len(raw), stride):
            weights = struct.unpack_from("<3f", raw, p + 12)
            indices = struct.unpack_from("<4H", raw, p + 24)
            _need(indices[3] == 0, "unsupported fourth skin index")
            _need(abs(sum(weights) - 1) < 0.001, "bad skin weights")
            for w, i in zip(weights, indices):
                _need(not w or (i % 3 == 0 and i // 3 < 19), "bad skin index")
            out.extend(raw[p:p + 12] + raw[p + 44:p + 56] + raw[p + 32:p + 44])
            out.extend(raw[p + 12:p + 24])
            out.extend(struct.pack("<3f", *(i // 3 for i in indices[:3])))
    return out


def _materials(raw, textures, keys):
    out = bytearray()
    covered = 0
    for p in range(0, len(raw), 64):
        row = raw[p:p + 64]
        count, slot, flags, first = struct.unpack_from("<4I", row, 24)
        _need(count % 3 == 0 and first == covered, "bad material span")
        _need(not _u32(row, 40), "unknown Xbox material field")
        # CIVIC_KIT13_REAR_BUMPER_A ends with an unused zero-index run.
        # A zero span contributes no draw and the host requires positive runs.
        if not count:
            continue
        _need(slot < textures and (row[44] == 255 or row[44] < keys),
              "material slot outside list")
        covered += count
        # Split the two position bounds, preserve the complete palette,
        # and place first index and render flags after the palette.
        out.extend(row[:12] + row[24:28] + row[12:24] + row[28:32])
        out.extend(row[44:64] + struct.pack("<II", first, flags))
    return out, covered


def _geometry(data, base, bounds, car, meta):
    parts = _parts(data, bounds, (_XBOX, _VERTICES, _MATERIALS, _INDICES))
    _need(len(parts) == 4, "unknown Xbox geometry component")
    info = _payload(data, base, parts[_XBOX], 16)
    _need(len(info) == 52 and _u32(info, 0) == 15 and not any(info[12:]),
          "bad Xbox geometry header")
    flags, nv, nm, stride = struct.unpack_from("<4H", info, 4)
    _need(stride in ((24, 36) if car else (24, 36, 56)),
          f"unsupported vertex stride {stride}")
    # The host uses this precedence when choosing a vertex declaration.
    declared = 24
    for mask, size in ((1, 56), (0x40, 24), (0x80, 36)):
        if flags & mask:
            declared = size
            break
    _need(stride == declared, "Xbox vertex flags disagree with stride")
    vertices = _payload(data, base, parts[_VERTICES], 128)
    materials = _payload(data, base, parts[_MATERIALS], 16)
    faces = _payload(data, base, parts[_INDICES], 16)
    _need(len(vertices) == nv * stride and len(materials) == nm * 64,
          "Xbox vertex or material size mismatch")
    materials, count = _materials(materials, meta[25], meta[26])
    nm = len(materials) // 60
    _need(len(faces) == ((count * 2 + 3) & ~3) and not any(faces[count * 2:]),
          "Xbox triangle span mismatch")
    triangles = faces[:count * 2]
    _need(all(i < nv for i, in struct.iter_unpack("<H", triangles)),
          "triangle index outside vertex buffer")
    _need(bool(nv) == bool(count), "incomplete Xbox mesh")
    vertices = _vertices(vertices, stride, car, triangles)
    if car and stride == 24:
        flags = (flags & ~0x40) | 0x80
    # Some solid face counts exceed the number of stored triangles.
    # The contiguous material spans describe the actual stored triangles.
    nf = count // 3
    _set(meta, 20, nf)
    host = bytearray(64)
    for offset, value in ((12, flags), (16, nm), (36, nf), (52, nv)):
        _set(host, offset, value)
    return host, vertices, materials, faces


def _solid(data, base, bounds, car):
    parts = _parts(data, bounds, (_SOLID, _TEXTURES, _GEOMETRY))
    meta = bytearray(_payload(data, base, parts[_SOLID], 16))
    _need(len(meta) == 176, "bad solid header")
    name = meta[-28:].split(b"\0", 1)[0]
    _need(0 < len(name) < 28 and all(32 <= c < 127 for c in name), "bad solid name")
    for kind, count in ((_TEXTURES, meta[25]), (_KEYS, meta[26])):
        a, b = parts.get(kind, (0, 0))
        _need(b - a == count * 8, f"solid list size mismatch {kind:#x}")
        _need(all(_u32(data, p + 4) == 0 for p in range(a, b, 8)),
              f"bad solid list entry {kind:#x}")
    if _MARKERS in parts:
        markers = _payload(data, base, parts[_MARKERS], 16)
        _need(len(markers) % 80 == 0 and len(markers) // 80 <= 127, "bad attachment list")
    geometry = _geometry(data, base, parts[_GEOMETRY], car, meta)
    if car and not geometry[1]:
        # The vehicle loader cannot address a mesh with no geometry.
        # ECLIPSE_KIT00_SPOILER_D has no buffers, keys or attachments.
        _need(not meta[25] and not meta[26] and _MARKERS not in parts,
              "empty car mesh with attached data")
        geometry = None
    return parts, meta, geometry


def _write_mesh(writer, data, base, parts, meta, geometry, car):
    info, vertices, materials, faces = geometry
    if car:
        writer.pad(128)
    start = writer.begin(_MESH)
    for kind, bounds in parts.items():
        if kind == _SOLID:
            writer.leaf(kind, meta, 16)
        elif kind == _MARKERS:
            writer.leaf(kind, _payload(data, base, bounds, 16), 16)
        elif kind == _GEOMETRY:
            if car and _KEYS not in parts:
                # The car reader requires a list even for zero material keys.
                writer.leaf(_KEYS, b"")
            at = writer.begin(kind)
            writer.leaf(_HOST, info, 16)
            writer.leaf(_VERTICES, vertices, 128)
            writer.leaf(_MATERIALS, materials, 16)
            writer.leaf(_INDICES, faces, 16)
            writer.finish(at)
        else:
            writer.leaf(kind, _payload(data, base, bounds))
    writer.finish(start)
    return writer.base + start, len(writer.data) - start


def _translate(data, source_offset, output_offset, complete):
    _need(source_offset >= 0 and output_offset >= 0, "negative geometry offset")
    top = list(_chunks(data, 0, len(data)))
    _need(top and top[0][0] == _ROOT, "expected Xbox solid list")
    root_end = top[0][2]
    _need(complete or root_end == len(data), "bytes after solid list")
    nodes = list(_chunks(data, 8, root_end))
    _need(all(k in (0, _HEADER, _MESH) for k, a, b in nodes),
          "unknown solid list component")
    headers = [(a, b) for k, a, b in nodes if k == _HEADER]
    _need(len(headers) == 1, "expected one solid list header")
    header = _parts(data, headers[0], (_INFO, _HASHES))
    car = _DIRECTORY in header
    _need(car or not complete, "missing car directory")
    info = bytearray(_payload(data, source_offset, header[_INFO]))
    hashes = _payload(data, source_offset, header[_HASHES])
    _need(len(info) == 128, "bad list header")
    count = _u32(info, 12)
    bounds = [(a, b) for k, a, b in nodes if k == _MESH]
    _need(count == len(bounds) and len(hashes) == count * 8,
          "solid count mismatch")
    if car:
        directory = _payload(data, source_offset, header[_DIRECTORY])
        _need(len(directory) == count * 20, "car directory size mismatch")

    meshes = []
    keys = bytearray()
    previous = -1
    for i, (a, b) in enumerate(bounds):
        parts, meta, geometry = _solid(data, source_offset, (a, b), car)
        key = _u32(meta, 16)
        _need(struct.unpack_from("<II", hashes, i * 8) == (key, 0),
              "solid hash mismatch")
        if car:
            row = struct.unpack_from("<5I", directory, i * 20)
            _need(key > previous and row == (key, source_offset + a - 8, b - a + 8, 0, 0),
                  "bad car directory entry")
            previous = key
        if geometry is not None:
            meshes.append((parts, meta, geometry))
            keys.extend(hashes[i * 8:i * 8 + 8])

    _need(meshes or not car, "no usable car meshes")
    _set(info, 12, len(meshes))
    writer = _Writer(output_offset)
    root_at = writer.begin(_ROOT)
    writer.pad(16, required=True)
    header_at = writer.begin(_HEADER)
    for kind, span in header.items():
        if kind == _INFO:
            info_at = writer.leaf(kind, info)
        elif kind == _HASHES:
            writer.leaf(kind, keys)
        elif kind == _DIRECTORY:
            directory_at = writer.leaf(kind, bytes(20 * len(meshes)))
        else:
            writer.leaf(kind, _payload(data, source_offset, span))
    writer.finish(header_at)
    for i, (parts, meta, geometry) in enumerate(meshes):
        offset, size = _write_mesh(writer, data, source_offset, parts, meta, geometry, car)
        if car:
            _need(offset <= 0xFFFFFFFF, "car offset outside u32")
            struct.pack_into("<5I", writer.data, directory_at + i * 20,
                             _u32(meta, 16), offset, size, 0, 0)
    writer.finish(root_at)

    if car:
        # Keep the auxiliary section at its previous alignment. Only car
        # directories define a file offset here. Embedded bank fields are
        # opaque to the solid reader and must stay with their original bank.
        aux = _u32(info, 104)
        if complete:
            extras = [(a - 8, b - a + 8) for k, a, b in top[1:] if k == _AUX]
            _need(all(k in (0, _AUX) for k, a, b in top[1:]) and len(extras) <= 1,
                  "unknown car file section")
            _need((aux, _u32(info, 108)) == (extras or [(len(data), 0)])[0],
                  "bad auxiliary file range")
        gap = (source_offset + root_end - output_offset - len(writer.data)) % 16
        if complete and gap:
            writer.leaf(0, bytes((gap - 8) % 16))
        _set(writer.data, info_at + 104,
             aux + output_offset + len(writer.data) - source_offset - root_end)
        if complete:
            writer.data.extend(data[root_end:])
    return bytes(writer.data)


def convert_root(data: bytes, source_offset: int = 0, output_offset: int = 0) -> bytes:
    """Translate one complete 0x80134000 chunk at the given absolute offsets."""
    return _translate(data, source_offset, output_offset, False)


def convert(data: bytes) -> bytes:
    """Translate an entire Xbox car geometry file, including its auxiliary tail."""
    return _translate(data, 0, 0, True)
