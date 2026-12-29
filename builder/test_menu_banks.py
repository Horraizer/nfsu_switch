"""Offline menu bank checks. No installation, console image or game assets."""

import struct
import unittest

if __package__:
    from . import banks, menu_banks as menu, psdata
else:
    import banks
    import menu_banks as menu
    import psdata


def chunk(tag, data):
    return struct.pack("<4sI", tag, len(data)) + data


def package(fields):
    header = bytes(16) + struct.pack("<II", 6, 0) + b"T.fng\0"
    objects = chunk(b"FOb\xea", chunk(b"ObjD", fields))
    return chunk(b"FEn\xe7", chunk(b"PkHd", header) + chunk(b"Obj\xcc", objects))


def fixture(*, palette_offset=800, side=40):
    # A small linear P4 image with independently observable low and high lanes.
    info = bytearray(124)
    info[12:29] = b"CENTER_DIAL_SPEED"
    struct.pack_into("<I", info, 36, 0x91033E69)
    struct.pack_into("<5IHHBBB", info, 48, 0, palette_offset, 800, 64, 800, side, 40, 6, 6, 4)
    info[78] = 1
    fmt = bytearray(84)
    fmt[4] = 20
    fmt[16:20] = info[68:72]
    header = struct.pack("<I32s64s24x", 3, b"TEST", b"test.tpk")
    hashes = struct.pack("<II", 0x91033E69, 0)
    tables = b"".join(banks._chunk(k, v) for k, v in (
        (psdata._HEADER, header), (psdata._HASHES, hashes),
        (psdata._INFO, info), (psdata._FORMAT, fmt)))
    root = banks._chunk(psdata._TABLES, tables)
    pixels = b"\x11" * (-(16 + len(root)) % 128) + b"\xba" * 800 + bytes(64 + 4096)
    return banks._chunk(psdata._ROOT, root + banks._chunk(psdata._DATA, pixels))


class MenuTests(unittest.TestCase):
    def test_fng_layouts(self):
        fng = package(b"On\x04\0Car\0SH\x04\0" + struct.pack("<I", 3))
        raw = banks._chunk(0x30203, fng)
        packed = banks._chunk(0x30210, bytes(4) + psdata._encode(fng))
        image = raw + packed + banks._chunk(0x30203, packed)
        found = list(menu.packages(image))
        self.assertEqual([p.offset for p in found], [8, len(raw)+12, len(raw)+len(packed)+20])
        self.assertEqual([p.compressed for p in found], [False, True, True])
        for item in found:
            self.assertEqual(item.name, "T.fng")
            self.assertEqual(item.objects, ("Car",))
            self.assertEqual(item.language_keys, {3})

    def test_invalid_fng(self):
        bad = package(b"On\x04\0x")
        for data in (banks._chunk(0x30203, bad), banks._chunk(0x30210, bytes(20)),
                     banks._chunk(0x30203, b"JDLZ" + bytes(20))):
            with self.assertRaises(ValueError):
                list(menu.packages(data))

    def test_grid_and_absolute_addresses(self):
        base = banks._chunk(0, bytes(120))
        after = banks._chunk(7, b"untouched")
        image = base + fixture() + after
        result = menu._ps2_bank(image)
        self.assertEqual(len(result), len(image))
        self.assertTrue(result.endswith(after))
        root_size = banks._u32(result, 132)
        tables = banks._one(result[136:136+root_size], psdata._TABLES)
        info = banks._one(tables, psdata._INFO)
        self.assertEqual(struct.unpack_from("<HHB", info, 68), (64, 64, 6))
        directory = banks._one(tables, psdata._BLOBS)
        at, length = struct.unpack_from("<II", directory, 4)
        pixels = banks._image(result[at:at+length])
        self.assertEqual(len(pixels), 4096+1024)
        self.assertEqual(pixels[:4], bytes((10, 10, 11, 10)))
        self.assertEqual(pixels[4095], 11)

    def test_reject_bad_rasters(self):
        for bad in (fixture(palette_offset=700), fixture(side=39), fixture()[:-1]):
            with self.assertRaises(ValueError):
                menu._ps2_bank(bad)

    def test_post_race_pair(self):
        class Source:
            def read(self, path):
                if path == "Global/InGameB.lzc":
                    return bytes(psdata._encode(b"original"))
                return b"other"

        with self.assertRaisesRegex(ValueError, "does not match"):
            menu.convert(Source(), "Global/InGameB.lzc")


if __name__ == "__main__":
    unittest.main()
