"""Synthetic GameCube texture tests. Run py -3.12 -B builder/test_gtex.py."""

from struct import pack, pack_into, unpack_from
import unittest

if __package__:
    from . import gtex
else:
    import gtex


KEY = 0x9111ABCD
CLUT = pack(">5H", 0, 0xFC00, 0x83E0, 0x801F, 0x4123) + bytes(502)


def chunk(key, payload):
    return pack("<II", key, len(payload)) + payload


def literals(data):
    tokens = b"\0" + b"".join(b"\0"+data[i:i+8] for i in range(0, len(data), 8))
    return b"JDLZ\x02\x10\0\0" + pack("<II", len(data), len(tokens)+16) + tokens


def fixture(code=8, gx=9, w=8, h=4, levels=(bytes(32),), compressed=False):
    """Single-record GC layout, palette first for raw, last for JDLZ."""
    header = bytearray(124)
    header[:4] = pack("<I", 3)
    header[4:8] = b"test"
    header[36:43] = b"art.tpk"
    info = bytearray(124)
    info[12:16] = b"tile"
    pack_into("<II", info, 36, KEY, 0x12345678)
    palette = CLUT if gx == 9 else b""
    chain = b"".join(levels)
    pal_at = (len(chain) if compressed else 0) if palette else 0xFFFFFFFF
    pack_into("<5IHH", info, 48, 0 if compressed else len(palette), pal_at, len(chain),
              len(palette), len(levels[0]), w, h)
    info[72:79] = bytes((w.bit_length()-1, h.bit_length()-1, code, 0, 0, gx == 9, len(levels)))
    info[81:87] = bytes((251, 2, 3, 1, 2, 6))
    fmt = bytes(56)+pack(">I", gx)
    raw = literals(chain+palette) if compressed else palette+chain

    def directory(offset):
        tables = chunk(0x33310001, header) + chunk(0x33310002, pack("<II", KEY, 0))
        if compressed:
            tables += chunk(0x33310003, pack("<5I", KEY, offset, len(raw), 256, 0))
        tables += chunk(0x33310004, info) + chunk(0x33310005, fmt)
        index = chunk(0, b"") + chunk(0xB3310000, tables)
        return index + chunk(0, bytes((-16-len(index)) % 128))

    start = 8+len(directory(0))+128
    payload = b"\x11"*120 + raw + bytes(-len(raw) % 4)
    return chunk(0xB3300000, directory(start) + chunk(0x33320001, payload))


def record_offset(data, key):
    return data.index(pack("<I", key))+8


def output(data):
    result = gtex.convert(data)
    assert unpack_from("<II", result) == (0xB3300000, len(result)-8)
    offset = record_offset(result, 0x33310004)
    info = result[offset:offset+124]
    pos = record_offset(result, 0x33310005)
    fmt = unpack_from("<I", result, pos+20)[0]
    payload = record_offset(result, 0x33320002)
    base = (payload+127) & ~127
    assert result[payload:base] == b"\x11"*(base-payload)
    if pack("<I", 0x33310003) in result:
        key, offset, size = unpack_from("<3I", result, record_offset(result, 0x33310003))
        assert offset == base and key == KEY
        n, pal = unpack_from("<II", info, 56)
        raw = gtex._unpack(result[offset:offset+size], n+pal)
    else:
        raw = result[base:]
    return info, fmt, raw


class GameCubeTextures(unittest.TestCase):
    def test_ci8_tiles_metadata_and_color_modes(self):
        tiled = bytes(range(128))
        linear = bytes(32*((y//4)*2+x//8)+8*(y%4)+x%8 for y in range(8) for x in range(16))
        for code in (8, 0x80, 0x81):
            for compressed in (False, True):
                with self.subTest(code=code, compressed=compressed):
                    data = fixture(code, 9, 16, 8, (tiled,), compressed)
                    info, fmt, raw = output(data)
                    original = record_offset(data, 0x33310004)
                    self.assertEqual(info[:48], data[original:original+48])
                    self.assertEqual(info[68:], data[original+68:original+124])
                    start, palette = (0, 128) if compressed else (1024, 0)
                    self.assertEqual(unpack_from("<5I", info, 48), (start, palette, 128, 1024, 128))
                    self.assertEqual(fmt, 41)
                    self.assertEqual(raw[start:start+128], linear)
                    self.assertEqual(raw[palette:palette+20], bytes.fromhex(
                        "00000000 0000ffff 00ff00ff ff0000ff 33221192"))
                    self.assertEqual(len(raw), 128+1024)
                    result = gtex.convert(data)
                    offset = record_offset(result, 0x33310001)
                    self.assertEqual(unpack_from("<I", result, offset)[0], 4)
                    self.assertEqual(unpack_from("<I", result, offset+96)[0], 0x50C99823)
                    data_header = record_offset(result, 0x33320001)
                    self.assertEqual(unpack_from("<I", result, data_header+12)[0], 0x50C99823)
                    self.assertEqual(result[offset+32:offset+40], b"art.tpk\0")

    def test_padded_ci8_mips_preserve_logical_dimensions(self):
        levels = (bytes(range(32)), bytes(range(32, 64)), bytes(range(64, 96)), bytes(32))
        for compressed in (True, False):
            info, _, raw = output(fixture(levels=levels, compressed=compressed))
            self.assertEqual(info[78], 4)
            self.assertEqual(unpack_from("<III", info, 56), (43, 1024, 32))
            start = 0 if compressed else 1024
            self.assertEqual(raw[start:start+43], bytes(range(36))+bytes((40, 41, 42, 43, 64, 65, 0)))
            pal_at = unpack_from("<I", info, 52)[0]
            self.assertEqual(pal_at, 43 if compressed else 0)
            self.assertEqual(raw[pal_at+4:pal_at+8], b"\0\0\xff\xff")

    def test_cmpr_block_order_endpoints_transparency_and_selectors(self):
        # First block's color0 <= color1 selects the transparent DXT1 mode.
        blocks = [pack(">HH4B", n, 1, 0x1B, 0xE4, 0x55, 0xFF) for n in range(8)]
        info, fmt, raw = output(fixture(0x22, 14, 16, 8,
                                       (b"".join(blocks), b"".join(blocks[:4]))))
        self.assertEqual(fmt, 0x31545844)
        self.assertEqual(unpack_from("<3I", info, 56), (80, 0, 64))
        expected = [pack("<HH4B", n, 1, 0xE4, 0x1B, 0x55, 0xFF)
                    for n in (0, 1, 4, 5, 2, 3, 6, 7, 0, 1)]
        self.assertEqual(raw, b"".join(expected))

    def test_rgba8_planes_alpha_and_small_mip(self):
        tile = bytes(range(64))
        info, fmt, raw = output(fixture(0x20, 6, 8, 4, (tile+bytes(range(64, 128)), tile)))
        self.assertEqual(fmt, 21)
        self.assertEqual(unpack_from("<III", info, 56), (160, 0, 128))
        self.assertEqual(raw[:4], bytes((33, 32, 1, 0)))
        self.assertEqual(raw[16:20], bytes((97, 96, 65, 64)))
        self.assertEqual(raw[32:36], bytes((41, 40, 9, 8)))
        self.assertEqual(raw[-4:], bytes((47, 46, 15, 14)))

    def test_jdlz_both_match_forms(self):
        # 17 literals, 3 bytes at distance 17, then 6 at distance 1.
        tokens = b"\x00\x02abcdefgh\x00ijklmnop\x06q\x00\x00\x00\x03"
        blob = b"JDLZ\x02\x10\0\0" + pack("<II", 26, 16+len(tokens)) + tokens
        self.assertEqual(gtex._unpack(blob, 26), b"abcdefghijklmnopqabc"+b"c"*6)
        for n in (3, 4, 4098, 4099, 4100, 8198, 65536):
            data = b"abcde"+bytes(n)+bytes(range(251))+(b"cccccccd"*17)
            self.assertEqual(gtex._unpack(gtex._compress(data), len(data)), data)

    def test_reject_wrong_scope_and_truncation(self):
        root = fixture(compressed=True)
        for bad in (root+b"\0"*8, bytes(128)+root, root+root, gtex.convert(root)):
            with self.assertRaises(ValueError):
                gtex.convert(bad)
        for end in range(len(root)):
            with self.assertRaises(ValueError):
                gtex.convert(root[:end])

    def test_empty_archive_stays_empty(self):
        header = pack("<I", 3)+bytes(120)
        tables = chunk(0x33310001, header)
        for key in range(0x33310002, 0x33310006):
            tables += chunk(key, b"")
        index = chunk(0, b"")+chunk(0xB3310000, tables)
        index += chunk(0, bytes((-16-len(index)) % 128))
        data = chunk(0xB3300000, index+chunk(0x33320001, b"\x11"*120))
        result = gtex.convert(data)
        for key in range(0x33310002, 0x33310006):
            offset = record_offset(result, key)
            self.assertEqual(unpack_from("<I", result, offset-4)[0], 0)
        self.assertEqual(len(result) % 128, 0)

    def test_bad_tables_and_internal_jdlz_bounds(self):
        data = fixture(compressed=True)
        header = record_offset(data, 0x33310001)
        table = record_offset(data, 0x33310003)
        info = record_offset(data, 0x33310004)
        for offset, patch in (
            (header, pack("<I", 4)), (header+4, b"x"*28),
            (header+36, b"x"*64), (table-8, pack("<I", 0x33310004)),
            (table-8, pack("<I", 0x33310006)), (table-4, bytes([255])*4),
            (info+12, b"x"*24), (info+48, pack("<I", 1)),
        ):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                gtex.convert(data[:offset]+patch+data[offset+len(patch):])
        for tokens in (b"\0", b"\0\0A", b"\x02\x01A\0", b"\x02\x01A\0\x03"):
            blob = b"JDLZ\x02\x10\0\0" + pack("<II", 4, 16+len(tokens)) + tokens
            with self.subTest(tokens=tokens), self.assertRaises(ValueError):
                gtex._unpack(blob, 4)

    def test_bad_metadata_and_ranges(self):
        data = fixture(compressed=True)
        info = record_offset(data, 0x33310004)
        table = record_offset(data, 0x33310003)
        fmt = record_offset(data, 0x33310005)
        blob = unpack_from("<I", data, table+4)[0]
        for offset, patch in (
            (info+36, bytes(4)), (info+52, pack("<I", 0)), (info+56, bytes(4)),
            (info+60, pack("<I", 1024)), (info+64, bytes(4)), (info+68, b"\0\0"),
            (info+72, b"\xff"), (info+74, b"\x24"), (info+77, b"\0"),
            (info+78, b"\0"), (info+78, b"\x05"), (table, bytes(4)),
            (table+4, bytes(4)), (table+8, b"\xff"*4), (fmt+59, b"\x08"),
            (fmt-4, pack("<I", 32)), (blob-1, b"\0"), (blob, b"ZZZZ"),
            (blob+8, bytes(4)), (blob+16, b"\x01\x01"),
        ):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                gtex.convert(data[:offset]+patch+data[offset+len(patch):])
        raw = fixture()
        info = record_offset(raw, 0x33310004)
        for palette in (512, 1024, 0xFFFFFFE0):
            with self.assertRaises(ValueError):
                gtex.convert(raw[:info+52]+pack("<I", palette)+raw[info+56:])


if __name__ == "__main__":
    unittest.main()
