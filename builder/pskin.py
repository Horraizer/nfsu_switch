"""Skinned PS2 USA W-section roots for the host start-crowd reader.

Pass mesh=pskin.convert_root, texture=pskin.convert_texture to pworld.convert.
Static geometry follows pworld unchanged. The animated format is distinct
from the 24-byte static format accepted by nfsu_probe track-region.
"""

from math import isfinite
from struct import Struct, iter_unpack, pack, pack_into, unpack_from

import pmesh
import psdata
import pworld
import world


_SKIN = Struct("<6f4B2f3f3f")
_MODE = 0x4080


def _float(bits):
    return unpack_from("<f", pack("<I", bits))[0]


def _packet(raw, n, faces, key, bone_count, solid):
    """Decode one VIF strip packet. The low octets carry skin data."""
    at = 0

    def take(address, count, command, size):
        nonlocal at
        if at + 4 + size > len(raw) or unpack_from("<HBB", raw, at) != (address, count, command):
            raise ValueError(f"invalid PS2 crowd VIF command at {at}")
        at += 4 + size
        return raw[at - size:at]

    if not 3 <= n <= 30 or take(0x8000, 1, 0x6E, 4) != bytes((n, (n - 1) // 4, 3 * n, key * 4 & 255)):
        raise ValueError("invalid PS2 crowd packet header")
    masks = unpack_from("<4I", take(0xC001, 1, 0x6C, 16))
    triangles = pmesh._faces(n, faces, masks)
    bounds = unpack_from("<6f", take(0xC002, 2, 0x68, 24))
    positions = []
    groups, tail = divmod(n, 4)
    if groups:
        for row in iter_unpack("<12I", take(0xC004, groups * 3, 0x6C, groups * 48)):
            positions.extend(zip(row[:4], row[4:8], row[8:]))
    if tail:
        row = unpack_from(f"<{tail * 3}I", take(0xC004 + 3 * groups, 3, 0x60 + 4 * (tail - 1), 12 * tail))
        positions.extend(zip(row[:tail], row[tail:2 * tail], row[2 * tail:]))

    # Replacing eight bits of an IEEE float loses up to 255 ulps. Check
    # both packet extrema against the exact interval for each stored word.
    for axis, values in enumerate(zip(*positions)):
        intervals = [sorted((_float(v & ~255), _float(v | 255))) for v in values]
        if not all(isfinite(x) for pair in intervals for x in pair):
            raise ValueError("non-finite PS2 crowd position")
        lo, hi = zip(*intervals)
        for i, fn, pad in ((axis, min, -0.01), (axis + 3, max, 0.01)):
            if not fn(lo) - 2e-7 <= bounds[i] - pad <= fn(hi) + 2e-7:
                raise ValueError("PS2 crowd packet bounds mismatch")

    texcoords = []
    for u, v, w, t in iter_unpack("<4I", take(0xC01C, n // 2, 0x6C, n // 2 * 16)):
        texcoords.extend(((u, v), (t, w)))
    if n % 2:
        texcoords.append(unpack_from("<2I", take(0xC01C + n // 2, 1, 0x64, 8)))
    colors = take(0xC02C, n, 0x6E, n * 4)
    runs = (n + 3) // 4
    normals = []
    for row in iter_unpack("<12b", take(0x804C, runs * 3, 0x6E, runs * 12)):
        normals.extend(zip(row[:4], row[4:8], row[8:]))
    take(0, 0, 0x14, 0)
    if len(raw) - at != -at % 16 or any(raw[at:]):
        raise ValueError("invalid PS2 crowd packet tail")

    corners = []
    for i, words in enumerate(positions):
        # One joint occupies four vector registers. All three addresses
        # are present even when a lane has zero weight.
        joints = tuple((word & 255) // 4 for word in words)
        if any(word & 3 for word in words) or max(joints) >= bone_count:
            raise ValueError("invalid PS2 joint address")
        xyz = tuple(_float(word & ~255) for word in words)
        if any(not solid[j] - 1e-5 <= xyz[j] <= solid[j + 3] + 1e-5 for j in range(3)):
            raise ValueError("PS2 crowd vertex outside solid bounds")
        u, v = texcoords[i]
        a, b = u & 255, v & 255
        # The two explicit UNORM8 weights leave the third implicit.
        # Retain the encoded Z joint, including index zero.
        if a + b > 255 or not a or b > a:
            raise ValueError("invalid PS2 crowd blend weights")
        weights = a / 255, b / 255, (255 - a - b) / 255
        uv = _float(u & ~255), _float(v & ~255)
        normal = normals[i]
        r, g, blue, alpha = colors[4 * i:4 * i + 4]
        if not all(map(isfinite, uv)) or not any(normal) or -128 in normal or alpha != 127:
            raise ValueError("unsupported PS2 crowd UV, normal or alpha")
        corners.append((xyz, tuple(x / 127 for x in normal), (blue, g, r, 255), uv, weights, joints))
    return corners, triangles


class _Draw:
    """Split on source material changes and the host's 19-joint limit."""

    def __init__(self):
        self.vertices = bytearray()
        self.materials = bytearray()
        self.indices = bytearray()
        self.ids = {}
        self.palette = {}
        self.points = set()
        self.group = None
        self.first = 0

    def finish(self):
        if self.group is None:
            return
        _, texture, key = self.group
        axes = tuple(zip(*self.points))
        count = len(self.indices) // 2 - self.first
        self.materials.extend(pack("<3fI3fIB19sII", *map(min, axes), count, *map(max, axes),
                                   texture, key, bytes(self.palette), self.first, _MODE))
        if len(self.materials) > 256 * 60:
            raise ValueError("PS2 crowd exceeds host material limit")
        self.first += count
        self.palette.clear()
        self.points.clear()
        self.ids.clear()

    def triangle(self, group, corners):
        joints = {bone for corner in corners for bone in corner[-1]}
        if group != self.group or len(joints | self.palette.keys()) > 19:
            self.finish()
            self.group = group
        for joint in sorted(joints):
            self.palette.setdefault(joint, len(self.palette))
        for corner in corners:
            if corner not in self.ids:
                xyz, normal, color, uv, weights, bones = corner
                index = len(self.vertices) // _SKIN.size
                if index >= 65536:
                    raise ValueError("PS2 crowd exceeds 16-bit index range")
                self.ids[corner] = index
                self.points.add(xyz)
                self.vertices.extend(_SKIN.pack(*xyz, *normal, *color, *uv, *weights,
                                                *(self.palette[j] for j in bones)))
            self.indices.extend(pack("<H", self.ids[corner]))


def _draw(data, chunk, header):
    ft, vt, bones, nt, nk, spare = unpack_from("<HH4B", header, 20)
    if not ft or not vt or bones not in (24, 35) or not nt or not nk or spare:
        raise ValueError("unsupported PS2 crowd solid")
    bounds = unpack_from("<3f4x3f", header, 32)
    if not all(map(isfinite, bounds + unpack_from("<16f", header, 64))) or any(
        low > high for low, high in zip(bounds[:3], bounds[3:])
    ):
        raise ValueError("invalid PS2 crowd bounds or transform")
    parts = pmesh._chunks(data, chunk[1], chunk[2], 3)
    if [k for k, _, _ in parts] != [0x134A00, 0x134A01, 0x134A02]:
        raise ValueError("unexpected PS2 crowd draw sections")
    meta = pmesh._array(data, parts[0], 16, 20)
    strips = pmesh._array(data, parts[1], 16, 16)
    blob = pmesh._array(data, parts[2], 16, 16)
    count = len(strips) // 16
    if not 0 < count <= 4096 or meta != pack("<HH4I", 24, _MODE, count, len(blob), 0, 0):
        raise ValueError("invalid PS2 crowd directory")
    out = _Draw()
    cursor = 0
    previous = None
    unique = set()
    for mode, n, faces, offset, units, group, tex, key in pmesh._STRIP.iter_unpack(strips):
        end = cursor + units * 16
        if mode != _MODE or offset * 16 != cursor or not units or end > len(blob):
            raise ValueError("invalid PS2 crowd strip range")
        if tex >= nt or (key != 255 and key >= nk):
            raise ValueError("invalid PS2 crowd material reference")
        current = group, tex, key
        if current != previous and group != (0 if previous is None else previous[0] + 1):
            raise ValueError("inconsistent PS2 crowd groups")
        previous = current
        packet, triangles = _packet(blob[cursor:end], n, faces, key, bones, bounds)
        unique.update(packet)
        if len(unique) > vt:
            raise ValueError("PS2 crowd exceeds source vertex capacity")
        for i, j, k in triangles:
            out.triangle(current, (packet[i], packet[j], packet[k]))
        cursor = end
    out.finish()
    if cursor != len(blob) or len(out.indices) != 6 * ft:
        raise ValueError("PS2 crowd packet coverage mismatch")
    out.indices.extend(bytes(-len(out.indices) % 4))
    native = bytearray(64)
    pack_into("<3I", native, 8, 16, _MODE | 1, len(out.materials) // 60)
    pack_into("<I", native, 36, ft)
    pack_into("<I", native, 52, len(out.vertices) // _SKIN.size)
    return native, out.vertices, out.materials, out.indices


def _crowd(data):
    # Called only after pworld has checked the root, directory and hash
    # and identified the first animated solid. PS2 W banks contain one.
    entries = pmesh._chunks(data, 8, len(data), 3)
    if len(entries) != 3 or entries[2][0] != 0x80134010:
        raise ValueError("expected one PS2 crowd solid")
    _, start, stop = entries[2]
    items = pmesh._chunks(data, start, stop, 4)
    if [k for k, _, _ in items] != [0x134011, 0x134012, 0x134013, 0x80134100]:
        raise ValueError("unsupported PS2 crowd solid layout")
    head = bytearray(pmesh._array(data, items[0], 16, 176))
    name, nul, _ = head[148:].partition(b"\0")
    if (len(head) != 176 or unpack_from("<I", head, 12)[0] != 0x400013
            or not name or not nul or any(c < 32 or c > 126 for c in name)):
        raise ValueError("invalid PS2 crowd header")
    for item, count in zip(items[1:3], head[25:27]):
        table = pmesh._array(data, item, 1, 8)
        if len(table) != count * 8 or any(v for _, v in iter_unpack("<II", table)):
            raise ValueError("invalid PS2 crowd reference table")

    meta, vertices, materials, indices = _draw(data, items[-1], head)
    pack_into("<H", head, 22, 0)
    out = bytearray(data[:start - 8])
    pmesh._append(out, 0x80134010, b"")
    pmesh._append(out, 0x134011, head, 16)
    for tag, a, b in items[1:3]:
        pmesh._append(out, tag, data[a:b])
    draw = len(out)
    pmesh._append(out, 0x80134100, b"")
    pmesh._append(out, 0x134900, meta, 16)
    pmesh._append(out, 0x134B01, vertices, 128)
    pmesh._append(out, 0x134B02, materials, 16)
    pmesh._append(out, 0x134B03, indices, 16)
    for offset in (0, start - 8, draw):
        pack_into("<I", out, offset + 4, len(out) - offset - 8)
    if len(out) > world.MAX_SECTION:
        raise ValueError("PS2 crowd exceeds section limit")
    return bytes(out)


_relocate = world.at_zero(_crowd)


def convert_root(data: bytes, source_offset: int = 0, output_offset: int = 0) -> bytes:
    """Handle static or animated banks. Propagate all other conversion errors."""
    try:
        return pworld.convert_root(data, source_offset, output_offset)
    except pworld.SkinnedGeometry:
        return _relocate(data, source_offset, output_offset)


def convert_texture(data: bytes) -> bytes:
    """Keep DRIVER texels relocatable when StartCrowd copies the pack."""
    packed = pworld.convert_texture(data)
    tables, stop = world._one(packed, 0xB3310000, 8)
    header, _ = world._one(packed, 0x33310001, tables, stop)
    if packed[header + 4:header + 32].split(b"\0")[0] != b"DRIVER":
        return packed

    # Compressed blob addresses are absolute within the section. The crowd
    # reader assembles a second buffer at a different base. Its raw reader
    # instead uses the existing virtual offsets in each native info record.
    info, limit = world._one(packed, 0x33310004, tables, stop)
    blobs, last = world._one(packed, 0x33310003, tables, stop)
    body, end = world._one(packed, 0xB3320000, 8)
    begin, close = world._one(packed, 0x33320002, body, end)
    base = (begin + 127) & ~127
    if close != end or end != len(packed) or base > close or (last - blobs) % 20:
        raise ValueError("unexpected PS2 DRIVER pack layout")
    if limit - info != (last - blobs) // 20 * 124:
        raise ValueError("inconsistent PS2 DRIVER tables")
    out = bytearray(packed[:base])
    out[blobs - 8:last] = pack("<II", 0, last - blobs) + bytes(last - blobs)
    for i, (key, pos, size, _, _) in enumerate(iter_unpack("<5I", packed[blobs:last])):
        record = info + i * 124
        offset, palette, length, colors = unpack_from("<4I", packed, record + 48)
        if (offset != len(out) - base or key != unpack_from("<I", packed, record + 36)[0]
                or not base <= pos <= close - size or palette - offset != (length + 127) & ~127
                or colors != 1024 or len(out) + palette - offset + colors > world.MAX_SECTION):
            raise ValueError("invalid PS2 DRIVER texture range")
        out.extend(psdata._decode(packed[pos:pos + size], palette - offset + colors))
    for start in (0, body - 8, begin - 8):
        pack_into("<I", out, start + 4, len(out) - start - 8)
    return bytes(out)
