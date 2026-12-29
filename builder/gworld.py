"""Relocate one GameCube track geometry root to the port's PC layout."""

from math import isfinite
from struct import Struct, iter_unpack, pack, pack_into, unpack_from

if __package__:
    from . import gmesh
else:
    import gmesh


_LIMIT = 64 << 20
_STATIC = Struct("<3f4B2f")
_SKIN = Struct("<3f3f4s2f3f3f")
_INLINE = Struct(">III3bBhh")
_TRACK_FLAGS = {0, 0x40, 0x1000, 0x8000}


def _indexed(blob, pos, normal, color, uv, capacity):
    if (not 0 < pos < color < uv < normal or normal + 4 != len(blob)
            or any(v % 4 for v in (pos, color, uv, normal)) or (color - pos) % 12):
        raise ValueError("invalid scenery attribute offsets")
    if max((color - pos) // 12, (uv - color) // 4, (normal - uv) // 4) > capacity:
        raise ValueError("scenery attribute table exceeds vertex capacity")
    if blob[normal:] != b"\x40\x40\x40\x00":
        raise ValueError("unknown scenery normal declaration")
    positions = list(iter_unpack(">3f", blob[pos:color]))
    colors = list(iter_unpack("4B", blob[color:uv]))
    uvs = list(iter_unpack(">hh", blob[uv:normal]))
    if any(not all(map(isfinite, p)) for p in positions) or any(c[3] > 127 for c in colors):
        raise ValueError("invalid scenery position or seven-bit alpha")

    def vertex(indices):
        pi, ni, ci, ti = indices
        if ni or pi >= len(positions) or ci >= len(colors) or ti >= len(uvs):
            raise ValueError(f"scenery corner {indices} outside attribute tables")
        r, g, b, a = colors[ci]
        u, v = uvs[ti]
        return _STATIC.pack(*positions[pi], b, g, r, (a << 1) | (a >> 6), u / 4096, v / 4096)

    return vertex


def _skin_corner(blob, offset, bone_count):
    # The low byte of each big-endian position word carries a skeleton
    # index. The fourth normal byte carries the sole secondary weight.
    x, y, z, nx, ny, nz, weight, u, v = _INLINE.unpack_from(blob, offset)
    bones = x & 255, y & 255, z & 255
    if max(bones) >= bone_count or weight > 127:
        raise ValueError("invalid inline crowd bone or weight")
    pos = unpack_from("<3f", pack("<3I", x & ~255, y & ~255, z & ~255))
    if not all(map(isfinite, pos)):
        raise ValueError("non-finite inline crowd position")
    return pos, (nx / 64, ny / 64, nz / 64), (u / 4096, v / 4096), bones, weight


class _Buffers:
    """Emit contiguous material runs with local skin palettes for start_crowd."""

    def __init__(self, skin):
        self.skin = skin
        self.vertices = bytearray()
        self.faces = bytearray()
        self.materials = bytearray()
        self.indices = {}
        self.palette = {}
        self.first = 0
        self.group = None
        self.points = set()

    def finish(self):
        if self.group is None:
            return
        _, texture, key, flags = self.group
        count = len(self.faces) // 2 - self.first
        stride = _SKIN.size if self.skin else _STATIC.size
        coords = [unpack_from("<3f", self.vertices, i * stride) for i in self.points]
        axes = list(zip(*coords))
        self.materials.extend(pack("<3fI3fIB19sII", *map(min, axes), count, *map(max, axes),
                                   texture, key, bytes(self.palette), self.first, flags))
        self.points.clear()
        self.palette.clear()
        self.first += count
        if self.skin and len(self.materials) > 256 * 60:
            raise ValueError("crowd exceeds host material limit")

    def triangle(self, group, corners):
        bones = set()
        if self.skin:
            for corner in corners:
                bones.update(corner[3])
        if self.group != group or (self.skin and len(bones | self.palette.keys()) > 19):
            self.finish()
            self.group = group
        if self.skin:
            for bone in sorted(bones):
                self.palette.setdefault(bone, len(self.palette))
        for corner in corners:
            if self.skin:
                pos, normal, uv, joints, weight = corner
                # There is no stored diffuse color or third blend weight.
                # Preserve all three joint IDs and use neutral modulation.
                w = weight / 255
                vertex = _SKIN.pack(*pos, *normal, b"\xff" * 4, *uv, 1 - w, w, 0,
                                    *(self.palette[j] for j in joints))
            else:
                vertex = corner
            index = self.indices.get(vertex)
            if index is None:
                index = len(self.indices)
                if index >= 65536:
                    raise ValueError("too many track vertices for 16-bit indices")
                self.indices[vertex] = index
                self.vertices.extend(vertex)
            self.points.add(index)
            self.faces.extend(pack("<H", index))


def _geometry(data, chunk, header):
    _, start, end = chunk
    parts = gmesh._chunks(data, start, end, 3)
    if [c[0] for c in parts] != [0x134800, 0x134801, 0x134802]:
        raise ValueError("expected GX track buffers 134800/801/802")
    head = gmesh._array(data, parts[0], 16, 36)
    strips = gmesh._array(data, parts[1], 16, 16)
    blob = gmesh._array(data, parts[2], 32, 4)
    if len(head) != 36:
        raise ValueError("invalid GX track header size")
    fmt, n, last, size, pos, normal, color, uv, r0, r1 = unpack_from(">IHH7I", head)
    faces, capacity, bones, textures, keys, reserved = unpack_from("<HH4B", header, 20)
    if (fmt >> 16 != 0x14 or r0 or r1 or reserved or len(blob) != size
            or n > 4096 or len(strips) != 16 * n):
        raise ValueError("invalid GX track header or buffer sizes")
    kind, = unpack_from("<I", header, 12)
    if not n:
        if kind != 0x13 or head != pack(">I32x", 0x140000) or any(header[20:28]):
            raise ValueError("incomplete empty scenery mesh")
        return bytes(64), b"", b"", b""
    flags = fmt & 0xFFFF
    skin = flags == 0x4080
    if (kind == 0x400013) != (flags in (0x40, 0x4080)):
        raise ValueError("track solid type disagrees with GX declaration")
    if skin:
        if not 0 < bones <= 64 or last >= capacity or any((pos, normal, color, uv)):
            raise ValueError("unsupported inline crowd header")
    else:
        if flags not in _TRACK_FLAGS or last or bones:
            raise ValueError(f"unsupported indexed track header 0x{fmt:x}")
        decode = _indexed(blob, pos, normal, color, uv, capacity)

    buffers = _Buffers(skin)
    seen = {}
    cursor = combined = 0
    previous = None
    for offset, length, mask, count, group, tex, key, layout, repeat in gmesh._STRIP.iter_unpack(strips):
        if skin:
            if layout != 4 or repeat or mask != 0x4080:
                raise ValueError(f"unsupported crowd strip 0x{layout:x}")
            stride = _INLINE.size
        else:
            if layout not in (0x0103, 0x0220) or repeat != length or mask not in _TRACK_FLAGS:
                raise ValueError(f"unsupported indexed strip 0x{layout:x}, flags 0x{mask:x}")
            index = gmesh._INDEX[layout]
            stride = index.size
        # The eight-bit counter wraps on the 256-corner CLIFFTEXT_01
        # strip. Require the exact corresponding byte span.
        if count == 0 and length == 256 * stride:
            count = 256
        if (offset != cursor or count < 3 or length != count * stride
                or cursor + length > (size if skin else pos)
                or len(buffers.faces) // 6 + count - 2 > faces):
            raise ValueError(f"invalid GX strip span at 0x{offset:x}")
        if tex >= textures or (key != 255 and key >= keys):
            raise ValueError(f"invalid scenery texture/key slots {tex}/{key}")
        current = group, tex, key, mask
        if current != previous and group != (previous[0] + 1 if previous else 0):
            raise ValueError("inconsistent track material sequence")
        previous = current
        combined |= mask
        cursor += length
        strip = []
        for at in range(offset, cursor, stride):
            identity = bytes(blob[at:at + stride]) if skin else index.unpack_from(blob, at)
            if identity not in seen:
                if len(seen) >= capacity:
                    raise ValueError("track vertices exceed source capacity")
                seen[identity] = _skin_corner(blob, at, bones) if skin else decode(identity)
            strip.append(seen[identity])
        for i in range(2, count):
            a, b = strip[i - 2], strip[i - 1]
            buffers.triangle(current, (b, a, strip[i]) if i & 1 else (a, b, strip[i]))
    buffers.finish()
    if cursor != (size if skin else pos) or combined != flags:
        raise ValueError("GX track byte coverage or flags disagree")
    meta = bytearray(64)
    pack_into("<II", meta, 12, flags | int(skin), len(buffers.materials) // 60)
    pack_into("<I", meta, 36, len(buffers.faces) // 6)
    pack_into("<I", meta, 52, len(buffers.indices))
    pack_into("<I", header, 20, len(buffers.faces) // 6)
    buffers.faces.extend(bytes(-len(buffers.faces) % 4))
    return meta, buffers.vertices, buffers.materials, buffers.faces


def _write_solid(out, data, chunk, key):
    _, start, end = chunk
    parts = gmesh._chunks(data, start, end, 4)
    # TRFE_ROAD02_A in FrontB carries four TRFE_ROAD02_FLARE matrices.
    markers = b""
    if len(parts) == 4 and parts[-2][0] == 0x13401A:
        markers = gmesh._array(data, parts.pop(-2), 16, 80)
        if (key != 0x511B60F7 or len(markers) != 4 * 80
                or any(h != 0x41C64B20 for h, in iter_unpack("<I76x", markers))
                or any(not all(map(isfinite, matrix)) for matrix in iter_unpack("<16x16f", markers))):
            raise ValueError("invalid tunnel marker array")
    tags = [c[0] for c in parts]
    if tags not in ([0x134011, 0x134012, 0x80134100],
                    [0x134011, 0x134012, 0x134013, 0x80134100]):
        raise ValueError(f"unsupported track solid chunks {list(map(hex, tags))}")
    header = bytearray(gmesh._array(data, parts[0], 16, 176))
    if len(header) != 176:
        raise ValueError("expected one track solid header")
    kind, stored = unpack_from("<II", header, 12)
    name, nul, _ = header[148:].partition(b"\0")
    if (kind not in (0x13, 0x400013) or key != stored or not nul
            or not name or not all(32 <= c < 127 for c in name)):
        raise ValueError("bad track solid type, hash or name")
    bounds = unpack_from("<3f4x3f", header, 32)
    if not all(map(isfinite, bounds + unpack_from("<16f", header, 64))):
        raise ValueError("non-finite track bounds or transform")
    if header[26] and len(parts) != 4:
        raise ValueError("missing track material keys")
    tables = {}
    for part, count in zip(parts[1:-1], header[25:27]):
        raw = gmesh._array(data, part, 1, 8)
        if len(raw) != count * 8 or any(r for _, r in iter_unpack("<II", raw)):
            raise ValueError(f"bad track hash list 0x{part[0]:x}")
        tables[part[0]] = raw
    meta, vertices, materials, indices = _geometry(data, parts[-1], header)
    if vertices and any(lo > hi for lo, hi in zip(bounds[:3], bounds[3:])):
        raise ValueError("unordered scenery bounds")
    begin = len(out)
    gmesh._append(out, 0x80134010, b"")
    gmesh._append(out, 0x134011, header, 16)
    for tag, raw in tables.items():
        gmesh._append(out, tag, raw)
    if markers:
        gmesh._append(out, 0x13401A, markers, 16)
    geo = len(out)
    gmesh._append(out, 0x80134100, b"")
    gmesh._append(out, 0x134900, meta, 16)
    gmesh._append(out, 0x134B01, vertices, 128)
    gmesh._append(out, 0x134B02, materials, 16)
    gmesh._append(out, 0x134B03, indices, 16)
    for pos in (geo, begin):
        pack_into("<I", out, pos + 4, len(out) - pos - 8)


def convert_root(data: bytes, source_offset: int = 0, output_offset: int = 0) -> bytes:
    """Convert an entire 0x80134000 track root at the given stream offsets."""
    if (not isinstance(data, bytes) or not 16 <= len(data) <= _LIMIT
            or unpack_from("<II", data) != (0x80134000, len(data) - 8)):
        raise ValueError("expected one GameCube track geometry root")
    if any(not isinstance(p, int) or not 0 <= p <= 0xFFFFFFFF
           for p in (source_offset, output_offset)):
        raise ValueError("invalid track geometry offsets")
    # Keeping only the low alignment bits handles absolute stream offsets
    # without allocating space for the preceding sections.
    base = source_offset % 32
    data = bytes(base) + data
    nodes = gmesh._chunks(data, base + 8, len(data), 16386)
    if (len(nodes) < 3 or nodes[0][0] or nodes[1][0] != 0x80134001
            or (nodes[1][1] - 8) % 16 or any(data[nodes[0][1]:nodes[0][2]])
            or any(tag != 0x80134010 for tag, _, _ in nodes[2:])):
        raise ValueError("invalid track geometry bank")
    fields = gmesh._chunks(data, nodes[1][1], nodes[1][2], 4)
    if [c[0] for c in fields] != [0x134002, 0x134003, 0x80134008]:
        raise ValueError("expected track header and hashes without a car directory")
    info = gmesh._array(data, fields[0], 1, 128)
    hashes = gmesh._array(data, fields[1], 1, 8)
    count = len(nodes) - 2
    if (len(info) != 128 or fields[2][1] != fields[2][2] or len(hashes) != 8 * count
            or unpack_from("<I", info, 12)[0] != count or unpack_from("<I", info, 112)[0] != 32):
        raise ValueError("invalid GameCube track count or header")

    prefix = output_offset % 128
    out = bytearray(prefix)
    gmesh._append(out, 0x80134000, b"")
    gmesh._append(out, 0, bytes(-(len(out) + 8) % 16))
    out.extend(data[nodes[1][1] - 8:nodes[1][2]])
    # Repeated hashes occur in the source. Retain every record in order.
    previous = -1
    for chunk, (key, reserved) in zip(nodes[2:], iter_unpack("<II", hashes)):
        if reserved or key < previous:
            raise ValueError("invalid track hash record")
        previous = key
        try:
            _write_solid(out, data, chunk, key)
        except ValueError as exc:
            pos = source_offset + chunk[1] - base - 8
            raise ValueError(f"solid 0x{key:08x} at 0x{pos:x}: {exc}") from exc
        if len(out) - prefix > _LIMIT:
            raise ValueError("converted track root exceeds 64 MiB")
    pack_into("<I", out, prefix + 4, len(out) - prefix - 8)
    return bytes(out[prefix:])
