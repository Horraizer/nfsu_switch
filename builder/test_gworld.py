"""Synthetic tests for GameCube stream geometry. No game files are required."""

from struct import pack, pack_into, unpack_from
import unittest

if __package__:
    from .gworld import convert_root
else:
    from gworld import convert_root


def fixture(base=0, *, count=4, wide=False, road=False, skin=False, copies=1):
    out = bytearray()
    positions = {}

    def begin(tag, align=1):
        start = len(out)
        out.extend(pack("<II", tag, 0))
        out.extend(b"\x11" * (-(base + len(out)) % align))
        positions[tag] = len(out)
        return start

    def end(start):
        pack_into("<I", out, start + 4, len(out) - start - 8)

    def leaf(tag, raw, align=1):
        start = begin(tag, align)
        out.extend(raw)
        end(start)

    root = begin(0x80134000)
    leaf(0, bytes(-base % 16))
    bank = begin(0x80134001)
    leaf(0x134002, pack("<12xI96xI12x", copies, 32))
    leaf(0x134003, pack("<II", 42, 0) * copies)
    leaf(0x80134008, b"")
    end(bank)
    for _ in range(copies):
        solid = begin(0x80134010)
        header = bytearray(176)
        pack_into("<IIHH4B", header, 12, 0x400013 if skin or road else 0x13, 42,
                  max(count - 2, 0), count, 24 if skin else 0, int(bool(count)), int(road), 0)
        pack_into("<3f", header, 48, count, 1, 1)
        pack_into("<28s", header, 148, b"TEST_TRACK")
        leaf(0x134011, header, 16)
        leaf(0x134012, pack("<II", 321, 0) if count else b"")
        if road:
            leaf(0x134013, pack("<II", 21, 0))
        gx = begin(0x80134100)
        blob = bytearray()
        mask = 0x4080 if skin else (0x40 if road else 0)
        pos = color = uv = normal = 0
        if skin:
            for bone in range(count):
                blob.extend(pack(">III3bBhh", 0x3F800000 | bone, 7, 2, 0, 0, -64, 51,
                                 4096, -2048))
            length = len(blob)
            layout = 4
        elif count:
            for i in range(count):
                blob.extend(pack(">4H" if wide else ">4B", i, 0, 0, 0))
            length = pos = len(blob)
            layout = 0x103 if wide else 0x220
            for i in range(count):
                blob.extend(pack(">3f", i, 0, 1))
            color = len(blob)
            blob.extend(bytes((1, 2, 3, 127)))
            uv = len(blob)
            blob.extend(pack(">hh", 4096, -2048))
            normal = len(blob)
            blob.extend(bytes((64, 64, 64, 0)))
        leaf(0x134800, pack(">IHH7I", 0x140000 | mask, int(bool(count)), 0, len(blob),
                            pos, normal, color, uv, 0, 0), 16)
        strips = b""
        if count:
            strips = pack(">IHH4BHH", 0, length, mask, count % 256, 0, 0, 0 if road else 255,
                          layout, 0 if skin else length)
        leaf(0x134801, strips, 16)
        leaf(0x134802, blob, 32)
        end(gx)
        end(solid)
    end(root)
    return bytes(out), positions


def payload(data, tag, base=0, align=1):
    start = data.index(pack("<I", tag)) + 8
    size, = unpack_from("<I", data, start - 4)
    padding = -(base + start) % align
    assert data[start:start + padding] == b"\x11" * padding
    return data[start + padding:start + size]


class TrackTests(unittest.TestCase):
    def test_relocation_and_indexed_attributes(self):
        for wide in (False, True):
            for road in (False, True):
                for source, target in ((0, 0), (116, 128), (12, 36), (15476, 0x10048)):
                    with self.subTest(wide=wide, road=road, source=source, target=target):
                        raw, _ = fixture(source, wide=wide, road=road)
                        data = convert_root(raw, source, target)
                        self.assertEqual(unpack_from("<II", data), (0x80134000, len(data) - 8))
                        self.assertNotIn(pack("<I", 0x134004), data)
                        self.assertEqual(payload(data, 0x134012), pack("<II", 321, 0))
                        verts = payload(data, 0x134B01, target, 128)
                        self.assertEqual(len(verts), 4 * 24)
                        self.assertEqual(unpack_from("<3f4B2f", verts, 24),
                                         (1, 0, 1, 3, 2, 1, 255, 1, -0.5))
                        self.assertEqual(payload(data, 0x134B03, target, 16),
                                         pack("<6H", 0, 1, 2, 2, 1, 3))
                        material = payload(data, 0x134B02, target, 16)
                        self.assertEqual(unpack_from("<I20xI", material, 32),
                                         (0, 0x40) if road else (255, 0))

    def test_duplicate_hashes_and_empty_meshes(self):
        data = convert_root(fixture(count=0, copies=2)[0])
        self.assertEqual(payload(data, 0x134003), pack("<II", 42, 0) * 2)
        self.assertEqual(data.count(pack("<I", 0x80134010)), 2)
        self.assertEqual(payload(data, 0x134900, 0, 16), bytes(64))
        self.assertEqual(payload(data, 0x134B01, 0, 128), b"")

    def test_wrapped_corner_count(self):
        data = convert_root(fixture(wide=True, count=256)[0])
        meta = payload(data, 0x134900, 0, 16)
        self.assertEqual(unpack_from("<I12xI", meta, 36), (254, 256))

    def test_inline_skin_and_palette_split(self):
        data = convert_root(fixture(skin=True, count=24)[0])
        verts = payload(data, 0x134B01, 0, 128)
        groups = payload(data, 0x134B02, 0, 16)
        faces = payload(data, 0x134B03, 0, 16)
        self.assertEqual(len(groups), 120)
        for group in (0, 60):
            count, = unpack_from("<I", groups, group + 12)
            first, = unpack_from("<I", groups, group + 52)
            for j in range(first, first + count):
                index, = unpack_from("<H", faces, j * 2)
                vertex = unpack_from("<6f4x8f", verts, index * 60)
                self.assertEqual(vertex[:8], (1, 0, 0, 0, 0, -1, 1, -0.5))
                self.assertAlmostEqual(vertex[8], 0.8)
                self.assertAlmostEqual(vertex[9], 0.2)
                self.assertEqual(vertex[10], 0)
                bones = [groups[group + 33 + int(b)] for b in vertex[11:]]
                triangle, corner = divmod(j, 3)
                if triangle % 2 and corner < 2:
                    corner = 1 - corner
                self.assertEqual(bones, [triangle + corner, 7, 2])

    def test_reject_malformed(self):
        raw, at = fixture()
        for tag, delta, fmt, value in [
            (0x134002, 12, "<I", 100), (0x134003, 0, "<I", 0),
            (0x134011, 20, "<H", 1), (0x134011, 25, "B", 2),
            (0x134800, 8, ">I", 0xFFFFFFFF), (0x134800, 16, ">I", 4),
            (0x134801, 0, ">I", 1), (0x134801, 8, "B", 0), (0x134801, 10, "B", 1),
            (0x134801, 12, ">H", 123), (0x134802, 0, "B", 4), (0x134802, 1, "B", 1),
            (0x134802, 2, "B", 1), (0x134802, 3, "B", 1),
            (0x134802, 16, ">f", float("inf")), (0x134802, 67, "B", 128),
        ]:
            with self.subTest(tag=tag, delta=delta):
                broken = bytearray(raw)
                pack_into(fmt, broken, at[tag] + delta, value)
                with self.assertRaises(ValueError):
                    convert_root(bytes(broken))
        for args in ((b"",), (raw[:-1],), (raw + raw,), (raw, -1), (raw, 0, -1), (raw, 4)):
            with self.assertRaises(ValueError):
                convert_root(*args)
        raw, at = fixture(skin=True)
        for offset in (3, 7, 11, 15):
            broken = bytearray(raw)
            broken[at[0x134802] + offset] = 255
            with self.assertRaises(ValueError):
                convert_root(bytes(broken))


if __name__ == "__main__":
    unittest.main()
