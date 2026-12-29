"""Synthetic PS2 packet and section checks. Run beside pmesh, psdata and world."""

import unittest
from struct import pack, pack_into, unpack_from
from unittest.mock import patch

import pworld
import world


def chunk(tag, data):
    return pack("<II", tag, len(data)) + data


def packet():
    def cmd(address, count, mode, payload=b""):
        return pack("<HBB", address, count, mode) + payload

    buf = (
        cmd(0x8000, 1, 0x6E, bytes((4, 0, 12, 252)))
        + cmd(0xC001, 1, 0x6C, pack("<4I", 0x6000, 0, 0, 0))
        + cmd(0xC002, 2, 0x68, pack("<6f", 4095.99, -0.01, -0.01, 4097.01, 1.01, 0.01))
        + cmd(0xC004, 3, 0x6C, pack("<12f", 4096, 4097, 4096, 4097, 0, 0, 1, 1, 0, 0, 0, 0))
        + cmd(0xC01C, 2, 0x6C, pack("<8f", 0, 0, 0, 1, 0, 1, 1, 1))
        + cmd(0xC02C, 4, 0x6E, bytes((20, 40, 60, 127, 1, 2, 3, 64)) * 2)
        + cmd(0, 0, 0x14)
    )
    return buf + bytes(-len(buf) % 16)


def geometry(*, base=0, bones=0, empty=False, texture=0, mode=0, capacity=4, bounds=None):
    info = bytearray(128)
    pack_into("<I", info, 12, 1)
    key = 0xABC
    directory = (
        chunk(0x134002, info) + chunk(0x134003, pack("<II", key, 0)) + chunk(0x80134008, b"")
    )
    out = bytearray(pack("<4I", world.MESH, 0, 0, 0))
    out.extend(chunk(0x80134001, directory))

    def aligned(tag, payload):
        out.extend(chunk(tag, b"\x11" * (-(base + len(out) + 8) % 16) + payload))

    solid = len(out)
    out.extend(chunk(0x80134010, b""))
    header = bytearray(176)
    maximum = float.fromhex("0x1.fffffep127")
    if bounds is None:
        bounds = (maximum,) * 3 + (-maximum,) * 3 if empty else (4096, 0, 0, 4097, 1, 0)
    face_count, vertex_count, tex_count = (0, 0, 0) if empty else (2, capacity, 1)
    pack_into("<IIHH4B", header, 12, 0x13, key, face_count, vertex_count, bones, tex_count, 0, 0)
    pack_into("<3f4x3f", header, 32, *bounds)
    header[148:152] = b"TEST"
    aligned(0x134011, header)
    out.extend(chunk(0x134012, b"" if empty else pack("<II", 0xF00, 0)))
    draw = len(out)
    out.extend(chunk(0x80134100, b""))
    blob = b"" if empty else packet()
    aligned(0x134A00, pack("<HH4I", 24, mode, int(not empty), len(blob), 0, 0))
    aligned(
        0x134A01,
        b"" if empty else pack("<HBB4xH2x4B", mode, 4, 2, 0, len(blob) // 16, 0, texture, 255),
    )
    aligned(0x134A02, blob)
    for at in (0, solid, draw):
        pack_into("<I", out, at + 4, len(out) - at - 8)
    return bytes(out)


class Source:
    def __init__(self, raw):
        record = pack("<8shBB5I20x", b"Z17", 2617, 0, 0, 0, 1, 128, len(raw), 0)
        table = chunk(0x34107, record) + chunk(0x34108, pack("<3I", 128, 128 + len(raw), 0))
        self.files = {
            "Tracks/TRACKB1001.lzc": table,
            "Tracks/STREAML1RA.BUN": bytes(128) + raw,
            "Tracks/STREAML1RA_1001.BUN": b"",
        }

    def size(self, name):
        return len(self.files[name])

    def read(self, name, offset=0, length=None):
        return self.files[name][offset : None if length is None else offset + length]


class TrackTest(unittest.TestCase):
    def test_packet(self):
        vertices, faces, _ = pworld._static_packet(packet(), 4, 2, 255)
        self.assertEqual(faces, [(0, 1, 2), (2, 1, 3)])
        self.assertEqual(unpack_from("<3f4B2f", vertices[0]), (4096, 0, 0, 60, 40, 20, 255, 0, 0))
        self.assertEqual(unpack_from("<3f4B2f", vertices[1]), (4097, 0, 0, 3, 2, 1, 128, 1, 0))

    def test_bad_packet(self):
        raw = packet()
        for off, value in [
            (0, 1),
            (4, 5),
            (13, 0),
            (35, 0),
            (raw.index(bytes((20, 40, 60))) + 3, 128),
            (-1, 1),
        ]:
            bad = bytearray(raw)
            bad[off] = value
            with self.subTest(off=off), self.assertRaises(ValueError):
                pworld._static_packet(bad, 4, 2, 255)
        with self.assertRaises(ValueError):
            pworld._static_packet(raw[:-16], 4, 2, 255)

    def test_strict_geometry(self):
        invalid = [
            {"texture": 1},
            {"mode": 0x4080},
            {"capacity": 3},
            {"empty": True, "bounds": (0,) * 6},
            {"bounds": (4096, 0, 0, 4096, 1, 0)},
            {"empty": True, "bounds": (1, 1, 1, -1, -1, -1)},
        ]
        for kwargs in invalid:
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                pworld.convert_section(geometry(**kwargs))
        for kwargs in (
            {"empty": True},
            {"mode": 0x40, "capacity": 6},
            {"mode": 0x1000},
            {"mode": 0x8000},
        ):
            converted, _ = pworld.convert_section(geometry(**kwargs))
            self.assertEqual(world._hashes(converted, world.MESH), [0xABC])

    def test_aligned_conversion(self):
        prefix = chunk(0, bytes(12))
        raw = prefix + geometry(base=len(prefix))
        seen = []

        def mesh(data, source, output):
            seen.append((source, output))
            return pworld.convert_root(data, source, output)

        pc, kept = pworld.convert_section(raw, source_offset=256, output_offset=128, mesh=mesh)
        self.assertEqual(kept, len(pc))
        self.assertEqual(seen, [(276, 256)])
        root = pc[128:]
        self.assertEqual(world._texture_references(root), [(0xF00,)])
        solid = world._one(root, 0x80134010, 8)
        draw = world._one(root, 0x80134100, *solid)
        _, end = world._one(root, 0x134B01, *draw)
        self.assertEqual((end - 4 * 24) % 128, 0)
        _start, end = world._one(root, 0x134B03, *draw)
        self.assertEqual(root[end - 12 : end], pack("<6H", 0, 1, 2, 2, 1, 3))

    def test_hashed_names_and_rewritten_sizes(self):
        raw = geometry()
        source = Source(raw)
        track = pworld.Track(source, 1001)
        result, kept = track.section("Z17")
        self.assertEqual(track.section(2617), (result, kept))
        before = track.normalize_table()
        start, stop = world._one(before, world.TABLE)
        self.assertEqual(stop - start, 56)
        self.assertEqual(world.PC.unpack_from(before, start)[6:9], (128, len(raw), len(raw)))
        files = pworld.convert(source, 1001)
        self.assertEqual(files[track.names[1]], result)
        self.assertEqual(
            world.PC.unpack_from(files[track.names[0]], start)[6:9], (0, len(result), kept)
        )
        with self.assertRaises(ValueError):
            track.section("Z18")
        source.files[track.names[1]] = source.files[track.names[1]][:-8]
        with self.assertRaisesRegex(ValueError, "short"):
            track.section(2617)
        with self.assertRaisesRegex(ValueError, "uniquely match"):
            pworld.Track(source, 1001)

    def test_ambiguous_archive(self):
        source = Source(geometry())
        source.files["Tracks/STREAML1RX.BUN"] = source.files["Tracks/STREAML1RA.BUN"]
        source.files["Tracks/STREAML1RX_1001.BUN"] = b""
        with self.assertRaisesRegex(ValueError, "uniquely match"):
            pworld.Track(source, 1001)

    def test_skinned_is_never_silently_dropped(self):
        source = Source(geometry(bones=24))
        with self.assertRaises(pworld.SkinnedGeometry):
            pworld.Track(source, 1001).section("Z17")
        with self.assertRaisesRegex(ValueError, "Z17 at 128") as error:
            pworld.convert(source, 1001)
        self.assertIsInstance(error.exception.__cause__, pworld.SkinnedGeometry)

    def test_corrupt_directory(self):
        raw = geometry()
        for offset in (32 + 12, raw.index(pack("<II", 0xABC, 0)) + 4):
            bad = bytearray(raw)
            bad[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                pworld.convert_root(bytes(bad))
        with self.assertRaises(ValueError):
            pworld.convert_root(raw, output_offset=64)
        with self.assertRaises(ValueError):
            pworld.convert_root(raw, source_offset=-128)

    def test_standalone_padding(self):
        root = chunk(world.TEXTURE, b"")
        with patch.object(
            pworld.psdata, "convert_textures", return_value=root + chunk(0, bytes(8))
        ):
            self.assertEqual(pworld.convert_texture(b"input"), root)
        for extra in (root, chunk(0, b"unexpected")):
            with (
                patch.object(pworld.psdata, "convert_textures", return_value=root + extra),
                self.assertRaises(ValueError),
            ):
                pworld.convert_texture(b"input")


if __name__ == "__main__":
    unittest.main()
