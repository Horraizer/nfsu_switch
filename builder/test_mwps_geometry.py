"""PS2 BMW strip fixtures and optional owner-only MW Black Edition checks."""

import hashlib
from pathlib import Path
from struct import iter_unpack, pack, pack_into, unpack_from
import sys
import unittest

if __package__:
    from . import mwps_geometry as geo
else:
    import mwps_geometry as geo


def packet(key=0):
    # Three vertices covering the odd UV tail and signed positions and normals.
    out = bytearray(pack("<I4B", 0x6E018000, 3, 0, 23, key * 4))
    out.extend(pack("<IIfII", 0x6C01C001, 0x6000, .0002, 0, 0))
    out.extend(pack("<I6f", 0x6802C002, -.01, -.01, -.51, .51, .51, -.49))
    out.extend(pack("<I4f", 0x6C01C004, 0, 0, -1, -.5))
    out.extend(pack("<I9h2x", 0x69038005, 5000, 7500, 5000, 5000, 5000, 7500, 2500, 2500, 2500))
    out.extend(pack("<I8h", 0x6D02801D, -1024, 0, 2048, 4096, 0, 4096, 0, 4096))
    out.extend(pack("<I12b", 0x6E03804D, *([0]*8 + [-127]*3 + [0])))
    out.extend(pack("<I", 0x14000000))
    out.extend(bytes(-len(out) % 16))
    return out


def fixture():
    data = bytearray(pack("<8I", 0xDE3AD3C6, 0, 0xBD1F0E0A, 0, 0x1234, 0, 0x5678, 0))
    info = bytearray(160)
    pack_into("<I", info, 20, 2)
    info[25:27] = bytes([2, 2])
    pack_into("<3f4x3f", info, 32, 0, 0, -.5, .5, .5, -.5)

    def leaf(tag, content):
        pad = -(len(data) + 8) % 16
        data.extend(pack("<II", tag, pad + len(content)) + b"\x11" * pad)
        data.extend(content)
        return len(data) - len(content)

    units = len(packet()) // 16
    leaf(0x134A00, pack("<HH4I", 32, 0x4180, 2, units * 32, 0, 0))
    strips = leaf(0x134A01, pack("<HBB4xH2x4B", 0x4080, 3, 1, 0, units, 0, 1, 0) +
                  pack("<HBB4xH2x4B", 0x4180, 3, 1, units, units, 1, 0, 1))
    leaf(0x134A02, packet() + packet(1))
    parts = {0x134012: (0x134012, 0, 16), 0x134013: (0x134013, 16, 32),
             0x80134100: (0x80134100, 32, len(data))}
    return data, info, parts, strips


class GeometryTests(unittest.TestCase):
    def test_odd_tail(self):
        vertices, faces = geo._packet(packet(), 3, 1, 0)
        self.assertEqual(faces, [(0, 1, 2)])
        self.assertEqual(list(iter_unpack("<6fI2f", b"".join(vertices))), [
            (0, 0, -.5, 0, 0, -1, 0xFFFFFFFF, -.25, 0),
            (.5, 0, -.5, 0, 0, -1, 0xFFFFFFFF, 1, .5),
            (0, .5, -.5, 0, 0, -1, 0xFFFFFFFF, 0, 1),
        ])

    def test_packet_damage(self):
        original = packet()
        for end in range(len(original)):
            with self.subTest(end=end), self.assertRaises(ValueError):
                geo._packet(original[:end], 3, 1, 0)
        # Material, restart, scale, bounds, XYZ padding, UV tail, normals, end.
        for offset in (7, 13, 16, 35, 99, 119, 135, 139, 143):
            damaged = bytearray(original)
            damaged[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                geo._packet(damaged, 3, 1, 0)

    def test_independent_texture_and_material_indices(self):
        data, info, parts, _ = fixture()
        name, vertices, indices, groups = geo._decode(data, "BODY_A", info, parts)
        self.assertEqual(name, "BODY_A")
        self.assertEqual(len(vertices), 3 * 36)
        self.assertEqual(indices, pack("<3H", 0, 1, 2) * 2)
        self.assertEqual(groups, [(13, 0x1234, 0x4080, 0, 3), (0, 0x5678, 0x4180, 3, 3)])

    def test_bad_strips_and_totals(self):
        for offset, value in ((0, 1), (3, 2), (8, 4), (12, 0), (13, 1), (14, 2),
                              (15, 2), (16 + 8, 0), (16 + 13, 0)):
            data, info, parts, strips = fixture()
            data[strips + offset] = value
            with self.subTest(strip=offset), self.assertRaises(ValueError):
                geo._decode(data, "BODY_A", info, parts)
        for offset in (20, 25, 26, 51):
            data, info, parts, _ = fixture()
            info[offset] ^= 1
            with self.subTest(header=offset), self.assertRaises(ValueError):
                geo._decode(data, "BODY_A", info, parts)

    def test_invalid_archives(self):
        for data in (b"", b"short", pack("<II", 0x80134000, 48), bytes(40)):
            with self.assertRaises(ValueError):
                list(geo.models(data))
            with self.assertRaises(ValueError):
                list(geo.attachment_points(data))


def verify_media(root):
    """Check all three owner-supplied PS2 banks in the packer's binary layout."""
    check = unittest.TestCase()
    for car, count, faces, digest in (
        ("BMWM3GTRE46", 18, 5906, "d6517b4a15f33f148a01606c3b79a104436e64151208600d739dcf47edace761"),
        ("BMWM3", 36, 13963, "0c92f3305f5a628fa44266fbb19f043450c4f016141b048d2f348f32d0ba9be2"),
        ("SPOILER", 60, 17794, "2f06162070329a601f36781d409fc85c980b7a66ce87457c907264290b890d8a"),
    ):
        data = (Path(root) / "CARS" / car / "GEOMETRY.BIN").read_bytes()
        meshes = list(geo.models(data, car))
        check.assertEqual(len(meshes), count)
        check.assertEqual(sum(len(m[2]) // 6 for m in meshes), faces)
        output = hashlib.sha256()
        for name, vertices, indices, groups in meshes:
            output.update(pack("<64sIII", name.encode("ascii"), len(vertices)//36,
                               len(indices)//6, len(groups)))
            output.update(vertices)
            output.update(indices)
            for group in groups:
                output.update(pack("<5I", *group))
        check.assertEqual(output.hexdigest(), digest)
        with check.assertRaises(ValueError):
            list(geo.models(data[:-1], car))
        if car == geo.CAR:
            anchors = b"".join(geo.attachment_points(data))
            check.assertEqual(len(anchors), 6 * 68)
            check.assertEqual(hashlib.sha256(anchors).hexdigest(),
                              "9c7869006767717beaf590d9b433e1cb1d9679e3c6fc095b4ae674c92f559a38")
            # Corrupt an actual marker matrix in memory, keeping every span valid.
            marker = data.index(anchors[4:68])
            check.assertEqual(unpack_from("<I", data, marker-16), unpack_from("<I", anchors))
            damaged = bytearray(data)
            pack_into("<f", damaged, marker, float("nan"))
            with check.assertRaises(ValueError):
                list(geo.attachment_points(damaged))
        print("PASS", car, count, faces, output.hexdigest())


if __name__ == "__main__":
    if sys.argv[1:2] == ["--media"]:
        verify_media(*sys.argv[2:])
    else:
        unittest.main()
