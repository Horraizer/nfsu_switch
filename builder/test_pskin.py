"""Synthetic PS2 crowd regression checks. Run with pworld, pmesh, psdata and world."""

from struct import iter_unpack, pack, pack_into, unpack_from
import unittest
from unittest.mock import patch

import pmesh
import pskin
import pworld
import world


def _cmd(address, count, kind, payload=b""):
    return pack("<HBB", address, count, kind) + payload


def _lane(value, octet):
    raw = bytearray(pack("<f", value))
    raw[0] = octet
    return raw


def _packet(bone=6, weight=60, masks=0x6000):
    # The second vertex uses (U,V) = (1,0) and three influences.
    xyz = b"".join(_lane(x, joint * 4) for joint, values in (
        (2, (0, 1, 0, 1)), (4, (0, 0, 1, 1)), (bone, (0, 0, 0, 0)),
    ) for x in values)
    uv = b"".join(_lane(x, w) for x, w in (
        (0, 128), (0, weight), (0, weight), (1, 128),
        (0, 128), (1, weight), (1, weight), (1, 128),
    ))
    packet = (
        _cmd(0x8000, 1, 0x6E, bytes((4, 0, 12, 0)))
        + _cmd(0xC001, 1, 0x6C, pack("<4I", masks, 0, 0, 0))
        + _cmd(0xC002, 2, 0x68, pack("<6f", -0.01, -0.01, -0.01, 1.01, 1.01, 0.01))
        + _cmd(0xC004, 3, 0x6C, xyz)
        + _cmd(0xC01C, 2, 0x6C, uv)
        + _cmd(0xC02C, 4, 0x6E, bytes((20, 40, 60, 127)) * 4)
        + _cmd(0x804C, 3, 0x6E, bytes(8) + bytes([127]) * 4)
        + _cmd(0, 0, 0x14)
    )
    return packet + bytes(-len(packet) % 16)


def _root(packet, *, base=0, faces=2, vertices=4, key=0):
    out = bytearray(base)

    def append(tag, body=b"", align=1):
        at = len(out)
        pmesh._append(out, tag, body, align)
        return at

    def finish(at):
        pack_into("<I", out, at + 4, len(out) - at - 8)

    root = append(world.MESH)
    append(0)
    directory = append(0x80134001)
    append(0x134002, pack("<12xI112x", 1))
    append(0x134003, pack("<II", 123, 0))
    append(0x80134008)
    finish(directory)
    solid = append(0x80134010)
    header = bytearray(176)
    pack_into("<IIHH4B", header, 12, 0x400013, 123, faces, vertices, 24, 1, 1, 0)
    pack_into("<3f4x3f", header, 32, 0, 0, 0, 1, 1, 0)
    header[148:152] = b"TEST"
    append(0x134011, header, 16)
    append(0x134012, pack("<II", 100, 0))
    append(0x134013, pack("<II", 200, 0))
    draw = append(0x80134100)
    append(0x134A00, pack("<HH4I", 24, 0x4080, 1, len(packet), 0, 0), 16)
    append(0x134A01, pack("<HBB4xH2x4B", 0x4080, 4, 2, 0, len(packet) // 16, 0, 0, key), 16)
    append(0x134A02, packet, 16)
    for start in (draw, solid, root):
        finish(start)
    return bytes(out[base:])


class SkinTests(unittest.TestCase):
    def test_shifted_root_and_skin_data(self):
        raw = _root(_packet(), base=48)
        out = pskin.convert_root(raw, 48, 128)
        start, stop = world._one(out, 0x80134010, 8)
        start, stop = world._one(out, 0x80134100, start, stop)
        tables = {tag: out[a + 8 + (-(a + 8) % (128 if tag == 0x134B01 else 16)):b]
                  for tag, a, b in world._chunks(out, start, stop)}
        self.assertEqual(unpack_from("<II", tables[0x134900], 12), (0x4081, 1))
        self.assertEqual(len(tables[0x134B01]), 4 * 60)
        self.assertEqual(tables[0x134B02][33:36], bytes((2, 4, 6)))
        self.assertEqual(unpack_from("<6H", tables[0x134B03]), (0, 1, 2, 2, 1, 3))
        v = unpack_from("<6f4B2f3f3f", tables[0x134B01], 60)
        self.assertEqual(v[:12], (1, 0, 0, 0, 0, 1, 60, 40, 20, 255, 1, 0))
        self.assertEqual(v[-3:], (0, 1, 2))
        for scalar, raw_weight in zip(v[12:15], (128, 60, 67)):
            self.assertAlmostEqual(scalar, raw_weight / 255)
        self.assertAlmostEqual(sum(v[12:15]), 1)

    def test_split_palette(self):
        draw = pskin._Draw()
        for i in range(3):
            corners = [((i, j, 0), (0, 0, 1), (1, 2, 3, 255), (0, 0),
                        (0.5, 0.25, 0.25), tuple(range(i * 9 + j * 3, i * 9 + j * 3 + 3)))
                       for j in range(3)]
            draw.triangle((0, 0, 0), corners)
        draw.finish()
        records = list(iter_unpack("<12xI17x19sI4x", draw.materials))
        self.assertEqual(records, [(6, bytes(range(18)) + b"\0", 0),
                                   (3, bytes(range(18, 27)) + bytes(10), 6)])

    def test_fail_closed(self):
        for raw in (_root(_packet(bone=24)), _root(_packet(weight=129)),
                    _root(_packet(masks=0)), _root(_packet(), key=2),
                    _root(_packet(), faces=1), _root(_packet(), vertices=3),
                    _root(_packet()[:-16]), _root(_packet())[:-1]):
            with self.assertRaises(ValueError):
                pskin.convert_root(raw)
        bad = bytearray(_packet())
        bad[60] = 3
        with self.assertRaisesRegex(ValueError, "joint"):
            pskin.convert_root(_root(bad))
        bad = bytearray(_packet())
        pack_into("<f", bad, 32, -7)
        with self.assertRaisesRegex(ValueError, "bounds"):
            pskin.convert_root(_root(bad))

    def test_delegation(self):
        with patch.object(pworld, "convert_root", return_value=b"static") as convert:
            self.assertEqual(pskin.convert_root(b"raw", 16, 128), b"static")
            convert.assert_called_once_with(b"raw", 16, 128)
        with patch.object(pworld, "convert_root", side_effect=ValueError("other")):
            with self.assertRaisesRegex(ValueError, "other"):
                pskin.convert_root(_root(_packet()))

    def test_relocatable_driver_pack(self):
        def chunk(kind, data):
            return pack("<II", kind, len(data)) + data

        header = pack("<I32s64s24x", 3, b"DRIVER", b"TEST.tpk")
        info = bytearray(124)
        info[12:16] = b"TEST"
        pack_into("<I", info, 36, 123)
        pack_into("<5IHH", info, 48, 0, 128, 128, 1024, 128, 16, 8)
        info[72:75] = bytes((4, 3, 8))
        info[78] = 1
        fmt = pack("<4xI8xHH64x", 19, 16, 8)
        tables = chunk(0xB3310000, chunk(0x33310001, header)
                       + chunk(0x33310002, pack("<II", 123, 0))
                       + chunk(0x33310004, info) + chunk(0x33310005, fmt))
        pixels = bytes(range(128))
        data = b"\x11" * (496 - len(tables)) + pixels + bytes(1024)
        raw = chunk(world.TEXTURE, tables + chunk(0x33320001, data))
        packed = pskin.convert_texture(raw)
        self.assertTrue(packed.endswith(pixels + bytes(1024)))
        self.assertNotIn(b"JDLZ", packed)
        self.assertEqual(world._place_texture(packed, 512)[0], packed)
        other = raw.replace(b"DRIVER", b"OTHERS")
        self.assertEqual(pskin.convert_texture(other), pworld.convert_texture(other))


if __name__ == "__main__":
    unittest.main()
