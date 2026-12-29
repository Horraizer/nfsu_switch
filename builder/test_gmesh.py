"""Run with py -3.12 -B builder/test_gmesh.py. Fixtures contain no game data."""

from struct import pack, pack_into, unpack_from
import unittest

if __package__:
    from .gmesh import convert
else:
    from gmesh import convert


_MARKER = pack("<I12x16f", 123, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -2, 3, 4, 1)
_EMPTY = 0x82D7844B


def fixture(wide=False, static=False, keys=True, empty=False, hull=False):
    """A quad strip and a second material sharing two corners with the quad."""
    d = bytearray()
    offsets = {}

    def start(tag, align=1):
        pos = len(d)
        d.extend(pack("<II", tag, 0))
        d.extend(b"\x11" * (-len(d) % align))
        offsets[tag] = len(d)
        return pos

    def finish(pos):
        pack_into("<I", d, pos + 4, len(d) - pos - 8)

    def put(tag, value, align=1):
        pos = start(tag, align)
        d.extend(value)
        finish(pos)

    root = start(0x80134000)
    put(0, b"")
    directory = start(0x80134001)
    hashes = [42, _EMPTY] if empty else [42]
    put(0x134002, bytes(128))
    pack_into("<I", d, 44, len(hashes))
    put(0x134003, b"".join(pack("<II", key, 0) for key in hashes))
    put(0x134004, bytes(20 * len(hashes)))
    put(0x80134008, b"")
    finish(directory)

    for i, key in enumerate(hashes):
        put(0, bytes(-(len(d) + 8) % 32))
        solid = start(0x80134010)
        header = bytearray(176)
        if key == _EMPTY:
            pack_into("<II", header, 12, 0x13, key)
            pack_into("<28s", header, 148, b"ECLIPSE_KIT00_SPOILER_D")
            put(0x134011, header)
            put(0x134012, b"")
            gx = start(0x80134100)
            put(0x134800, pack(">I32x", 0x140000), 16)
            put(0x134801, b"", 16)
            put(0x134802, b"", 32)
        else:
            pack_into("<IIHH4B", header, 12, 0x13 if static else 0x400013,
                      key, 3, 257 if wide else 5, 0, 2, int(keys), 0)
            pack_into("<3f", header, 48, 1, 1, 1)
            pack_into("<28s", header, 148, b"TEST_A")
            put(0x134011, header)
            put(0x134012, pack("<4I", 1, 0, 2, 0))
            if keys:
                put(0x134013, pack("<II", 3, 0))
            put(0x13401A, _MARKER, 16)
            gx = start(0x80134100)
            strips = bytearray()
            blob = bytearray()
            flags = 0 if static else 0x4180
            layout = (0x103 if static else 0x102) if wide else (0x220 if static else 0x216)
            for group, corners in enumerate((((0, 0), (1, 1), (2, 2), (3, 3)),
                                             ((0, 4), (1, 1), (2, 2)))):
                offset = len(blob)
                for p, uv in corners:
                    # The wide variant reaches position 256.
                    index = 256 if wide and p == 3 else p
                    blob.extend(pack(">4H" if wide else ">4B", index, 0, p % 2, uv))
                length = len(blob) - offset
                strips.extend(pack(">IHH4BHH", offset, length, flags, len(corners),
                                   group, group, 0 if keys else 255, layout, length))
            pos = len(blob)
            blob.extend(pack(">9f", 0, 0, 0, 1, 0, 0, 0, 1, 0))
            if wide:
                blob.extend(bytes(253 * 12))
            blob.extend(pack(">3f", 1, 1, 0))
            col = len(blob)
            blob.extend(b"\xff" * 4)
            if static:
                blob.extend(b"\x88\x88\x88\x7f")
            uv = len(blob)
            blob.extend(pack(">10h", 0, 0, 4096, 0, 0, 4096, 4096, 4096, -2048, 8192))
            normal = len(blob)
            blob.extend(pack(">4b", 0, 0, -64, 0))
            put(0x134800, pack(">IHH7I", 0x140000 | flags, 2, 0 if static else 1,
                                len(blob), pos, normal, col, uv, 0, 0), 16)
            put(0x134801, strips, 16)
            put(0x134802, blob, 32)
        finish(gx)
        finish(solid)
        pack_into("<III", d, offsets[0x134004] + 20 * i, key, solid, len(d) - solid)
    finish(root)
    put(0, bytes(-(len(d) + 8) % 16))
    collision = len(d)
    if hull:
        block = start(0x80034020)
        put(0x39200, pack("<24xI60x", 123), 16)
        put(0x39201, pack("<8xHH4x3f20x", 1, 0, 1, 2, 3), 16)
        put(0x39202, pack("<H", 0), 16)
        finish(block)
    pack_into("<III", d, 136, collision, len(d) - collision, 32)
    return bytes(d), offsets


def record(data, tag, alignment=1):
    at = data.index(pack("<I", tag)) + 8
    size, = unpack_from("<I", data, at - 4)
    return data[at + (-at % alignment):at + size]


class MeshTests(unittest.TestCase):
    def test_attributes_winding_materials_and_marker(self):
        for wide in (False, True):
            for static in (False, True):
                with self.subTest(wide=wide, static=static):
                    data = convert(fixture(wide=wide, static=static)[0])
                    key, start, size = unpack_from("<III", record(data, 0x134004))
                    self.assertEqual((key, start % 128), (42, 0))
                    self.assertEqual(unpack_from("<II", data, start), (0x80134010, size - 8))
                    self.assertEqual(unpack_from("<III", data, 136), (len(data), 0, 128))
                    self.assertEqual(record(data, 0x13401A, 16), _MARKER)
                    verts = record(data, 0x134B01, 128)
                    self.assertEqual(len(verts), 5 * 36)
                    self.assertEqual(unpack_from("<3f", verts, 3 * 36), (1, 1, 0))
                    self.assertEqual(unpack_from("<6f", verts, 36), (1, 0, 0, 0, 0, -1))
                    self.assertEqual(verts[60:64], b"\x88\x88\x88\x7f" if static else b"\xff" * 4)
                    self.assertEqual(unpack_from("<2f", verts, 4 * 36 + 28), (-0.5, 2))
                    groups = record(data, 0x134B02, 16)
                    self.assertEqual(len(groups), 120)
                    self.assertEqual(unpack_from("<I12xII16xI", groups, 72), (3, 1, 0, 6))
                    self.assertEqual(record(data, 0x134B03, 16),
                                     pack("<9H2x", 0, 1, 2, 2, 1, 3, 4, 1, 2))

    def test_relocate_and_validate_hull(self):
        data, offsets = fixture(hull=True)
        result = convert(data)
        base, size = unpack_from("<II", result, 136)
        self.assertEqual(base % 16, 0)
        self.assertEqual(result[base:base + size], data[offsets[0x80034020] - 8:])
        broken = bytearray(data)
        pack_into("<H", broken, offsets[0x39202], 1)
        with self.assertRaisesRegex(ValueError, "neighbor"):
            convert(bytes(broken))

    def test_unbound_material(self):
        data = convert(fixture(keys=False)[0])
        self.assertEqual(record(data, 0x134013), b"")
        self.assertEqual(unpack_from("<I", record(data, 0x134B02, 16), 32), (255,))

    def test_empty_lod(self):
        data, offsets = fixture(empty=True)
        with self.assertWarnsRegex(UserWarning, "ECLIPSE_KIT00_SPOILER_D"):
            self.assertEqual(convert(data), convert(fixture()[0]))
        broken = bytearray(data)
        broken[offsets[0x134800] + 5] = 1
        with self.assertRaises(ValueError):
            convert(bytes(broken))

    def test_invalid_layouts(self):
        data, offsets = fixture()
        for tag, rel, fmt, value in [
            (0x134004, 4, "<I", 32), (0x134002, 12, "<I", 0xFFFFFFFF),
            (0x134011, 16, "<I", 0), (0x134011, 20, "<H", 1),
            (0x13401A, 16, "<f", float("nan")), (0x134800, 12, ">I", 0xFFFFFFFC),
            (0x134800, 16, ">I", 4), (0x134801, 12, ">H", 999),
            (0x134801, 8, "B", 2), (0x134801, 9, "B", 7), (0x134801, 10, "B", 2),
            (0x134801, 11, "B", 1), (0x134801, 16, ">I", 0),
            (0x134802, 0, "B", 4), (0x134802, 1, "B", 1), (0x134802, 2, "B", 2),
            (0x134802, 3, "B", 5), (0x134802, 28, ">f", float("inf")),
        ]:
            with self.subTest(tag=hex(tag), rel=rel):
                broken = bytearray(data)
                pack_into(fmt, broken, offsets[tag] + rel, value)
                with self.assertRaises(ValueError):
                    convert(bytes(broken))

    def test_wrong_archive_or_truncation(self):
        data, _ = fixture()
        for bad in (b"", data[8:], data[:-1], data + b"\0", convert(data)):
            with self.assertRaises(ValueError):
                convert(bad)


if __name__ == "__main__":
    unittest.main()
