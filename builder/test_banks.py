"""Synthetic regression tests. No game data or platform adapters required."""

import struct
import unittest

if __package__:
    from . import banks
else:
    import banks


class Source:
    def __init__(self, files):
        self.files = files

    def read(self, name):
        return self.files[name]


def english():
    chars = b"ENGLISH\0A\x99\0"
    wide = b"".join(bytes([c, 255 if c >= 128 else 0]) for c in chars)
    return banks._chunk(0x39000, struct.pack("<5I", 2, 1, 0, 5, 16) + wide)


def font(name, magic=b"FNTX"):
    order = ">" if magic == b"FNTG" else "<"
    buf = bytearray(152)
    buf[:4] = magic
    struct.pack_into(order + "IHHI", buf, 4, 7, 9, 1, 0x40000)
    buf[18] = 10
    struct.pack_into(order + "II", buf, 20, 128, 144)
    struct.pack_into(order + "HBBHHbbbbHh", buf, 128, 65, 4, 5, 1, 2, 0, -1, -2, 1, 0, 6)
    struct.pack_into("<I", buf, 144, 1)
    struct.pack_into(order + "Hbb", buf, 148, 66, -2, 0)
    return struct.pack("256s", name.encode("ascii")) * 2 + buf


def race_rows():
    drivers = b"".join(bytes([n + 65]) * 8 + struct.pack("<I3f", 54 + n, 0.5, 1, 2)
                       for n in range(3))
    return b"".join(struct.pack("<I", i) + bytes(208) + drivers + struct.pack("<I", 3)
                    + bytes([i]) * 32 for i in range(116))


def raw_pack(name, width=8):
    key = banks._key(name)
    rec = bytearray(124)
    struct.pack_into("<24sI", rec, 12, name.upper().encode("ascii"), key)
    struct.pack_into("<5IHH", rec, 48, 0, 64, 64, 1024, 64, width, 8)
    chunk = banks._chunk
    index = (chunk(0x33310001, struct.pack("<I120x", 3))
             + chunk(0x33310002, struct.pack("<II", key, 0))
             + chunk(0x33310004, rec) + chunk(0x33310005, bytes(60)))
    return chunk(0xB3310000, index) + chunk(0x33320001, b"\x11" * 120 + bytes(1088))


def indexed_pack():
    # A miniature raw pack in the engine layout emitted by gtex.
    keys = sorted(banks._key(n) for path in banks._LANG_BANKS for n in banks._BANKS[path])
    header = struct.pack("<I28s64s28x", 3, b"TEST", b"Test.tpk")
    hashes, info, formats = bytearray(), bytearray(), bytearray()
    for key in keys:
        hashes.extend(struct.pack("<II", key, 0))
        record = bytearray(124)
        struct.pack_into("<I", record, 36, key)
        struct.pack_into("<5IHH", record, 48, 0, 4, 4, 1024, 4, 2, 2)
        record[78] = 1
        info.extend(record)
        formats.extend(struct.pack("<20xI8x", 41))
    chunk = banks._chunk
    index = (chunk(0x33310001, header) + chunk(0x33310002, hashes)
             + chunk(0x33310004, info) + chunk(0x33310005, formats))
    pixel_offset = 32 + len(index)
    payload = b"\x11" * (-pixel_offset % 128) + b"\x02\x01\0\x03" + bytes(range(256)) * 4
    return chunk(0xB3300000, chunk(0xB3310000, index) + chunk(0xB3320000, chunk(0x33320002, payload)))


class BankTests(unittest.TestCase):
    def test_language_directory(self):
        data = english()
        self.assertEqual(banks.normalize_text(data), banks._chunk(
            0x39000, struct.pack("<8I", 0, 2, 16, 32, 1, 0, 5, 8) + b"ENGLISH\0A\x99\0\0"))
        src = Source({"Languages/LANGUAGE_ENGLISH.BIN": data})
        self.assertEqual(banks.convert(src, r"languages\Language_English.bin"), data)
        with self.assertRaises(ValueError):
            banks.convert(src, "Languages/French.bin")

    def test_bad_language_offsets_and_code_units(self):
        for pos, val in ((4, 0), (8, 0), (20, 1), (24, 13), (24, 14), (24, 22),
                         (29, 255), (47, 1), (48, 32)):
            data = bytearray(english())
            data[pos] = val
            with self.subTest(pos=pos, value=val), self.assertRaises(ValueError):
                banks.normalize_text(data)

    def test_font_endian_and_ranges(self):
        expected = font("sample", b"FNTF")
        for magic in (b"FNTG", b"FNTX", b"FNTS"):
            body = font("sample", magic)
            self.assertEqual(banks._font(body), ("sample", expected))
            for pos in (532, 536, 651, 656):
                invalid = bytearray(body)
                invalid[pos] = 8
                with self.subTest(magic=magic, pos=pos), self.assertRaises(ValueError):
                    banks._font(invalid)

    def test_shared_font_collection(self):
        files = {"Languages/LANGUAGE_ENGLISH.BIN": english()}
        names = []
        for path in banks._LANG_BANKS:
            names.extend(banks._BANKS[path])
            files[path] = b"".join(banks._chunk(0x30201, font(n))
                                   + banks._chunk(0xB3300000, raw_pack(n))
                                   for n in banks._BANKS[path])
        src = Source(files)
        items = list(banks._chunks(banks.convert(src, "Languages/English.bin")))
        self.assertEqual([k for k, body in items], [0x39000] + [0x30201] * 5)
        self.assertEqual([body for k, body in items[1:]], [font(n, b"FNTF") for n in names])
        pack = banks._one(banks.font_pack(src), 0xB3300000)
        index = banks._one(pack, 0xB3310000)
        hashes = struct.iter_unpack("<II", banks._one(index, 0x33310002))
        self.assertEqual(list(hashes), sorted((banks._key(n), 0) for n in names))
        files[banks._LANG_BANKS[0]] = banks._chunk(0x30201, font(names[0]))
        with self.assertRaisesRegex(ValueError, "missing font texture"):
            banks.font_pack(src)
        files[banks._LANG_BANKS[0]] += banks._chunk(0xB3300000, raw_pack(names[0], width=4))
        with self.assertRaisesRegex(ValueError, "outside atlas"):
            banks.font_pack(src)

    def test_palette_expansion_and_absolute_offsets(self):
        converted = indexed_pack()
        data = banks._standalone_atlas(converted)
        directory = banks._one(data[8:], 0xB3310000)
        header = banks._one(directory, 0x33310001)
        self.assertEqual(banks._u32(header, 0), 4)
        self.assertEqual(banks._u32(header, 96), banks._bin_hash("Test.tpk"))
        blobs = banks._one(directory, 0x33310003)
        self.assertEqual(len(blobs), 5 * 20)
        for _, offset, length, flags, reserved in struct.iter_unpack("<5I", blobs):
            self.assertEqual((flags, reserved), (256, 0))
            self.assertEqual(banks._image(data[offset:offset+length]),
                             bytes(range(8, 12)) + bytes(range(4, 8)) + bytes(range(4)) + bytes(range(12, 16)))
        with self.assertRaises(ValueError):
            banks._standalone_atlas(converted[:-1])
        with self.assertRaises(ValueError):
            banks._standalone_atlas(converted + b"extra")
        with self.assertRaises(ValueError):
            banks._validate_pack(data)

    def test_front_layout(self):
        path = "FrontEnd/FrontB.lzc"
        table = race_rows()
        chunk = banks._chunk
        front = b"".join(chunk(0x30201, font(n)) for n in banks._BANKS[path])
        front += chunk(0x80034A00, chunk(0x34A01, b"abcd") + chunk(0x34A02, table))
        trailer = chunk(0x7654, b"keep")
        result = banks.convert(Source({path: banks._literals(front + trailer)}), path)
        self.assertEqual((len(result) - len(trailer)) % 128, len(front) % 128)
        self.assertTrue(result.endswith(trailer))
        career = banks._one(result, 0x80034A00)
        self.assertEqual(banks._one(career, 0x34A01), b"abcd")
        events = banks._one(career, 0x34A02)
        self.assertEqual(len(events), 116 * 332)
        for row in range(116):
            old = table[row * 320:row * 320 + 320]
            new = events[row * 332:row * 332 + 332]
            self.assertEqual(new[:212], old[:212])
            self.assertEqual(new[296:], old[284:])
            for at, src in zip((212, 240, 268), (212, 236, 260)):
                self.assertEqual(new[at:at+28], old[src:src+8] + bytes(4) + old[src+8:src+24])

    def test_reject_damaged_rows(self):
        table = race_rows()
        for invalid in (table[:-1], table[:320] + table[:-320], table[:284] + b"\4" + table[285:]):
            with self.assertRaises(ValueError):
                banks._events(invalid)

    def test_jdlz(self):
        for length in (1, 7, 8, 9, 256):
            data = bytes(range(length))
            self.assertEqual(banks._image(banks._literals(data)), data)
        encoded = b"JDLZ\x02\x10\0\0" + struct.pack("<II", 6, 21) + b"\x02\x01A\0\x02"
        self.assertEqual(banks._image(encoded), b"AAAAAA")
        for bad in (encoded[:-1], encoded[:-2] + b"\x01\x02", encoded[:-1] + b"\x03"):
            with self.assertRaises(ValueError):
                banks._image(bad)


if __name__ == "__main__":
    unittest.main()
