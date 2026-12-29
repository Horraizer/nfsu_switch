"""Run with py -3.12 -B builder/test_psdata.py. No game installation needed."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import psdata


def chunk(tag, body):
    return struct.pack("<II", tag, len(body)) + body


def fixture(code=8, compressed=False):
    # A single small texture. Input indices label GS addresses, not output texels.
    key = 0x12345678
    width, height = (32 if code == 4 else 16), 8
    colors = {4: 16, 8: 256, 32: 0}[code]
    palette = b"".join(bytes((i, 9, 7, min(128, i))) for i in range(colors))
    pixels = bytes(range(128)) if colors else b"\x01\x02\x03\x40" * (width * height)
    header = struct.pack("<I32s64s24x", 3, b"TEST", b"TEST.tpk")
    info = bytearray(124)
    info[12:15] = b"ABC"
    struct.pack_into("<I", info, 36, key)
    end = len(pixels) if colors else 0xFFFFFFFF
    struct.pack_into("<5IHH", info, 48, 0, end, len(pixels), len(palette),
                     len(pixels), width, height)
    info[72:75] = bytes((width.bit_length() - 1, 3, code))
    info[78] = 1
    fmt = bytearray(84)
    fmt[4] = {4: 20, 8: 19, 32: 0}[code]
    fmt[16:20] = info[68:72]
    fmt[23] = int(bool(colors))
    body = pixels + palette
    tables = chunk(0x33310001, header) + chunk(0x33310002, struct.pack("<II", key, 0))
    if compressed:
        body = psdata._encode(body)
        tables += chunk(0x33310003, struct.pack("<5I", key, 512, len(body), 256, 0))
    tables += chunk(0x33310004, info) + chunk(0x33310005, fmt)
    meta = chunk(0xB3310000, tables)
    return chunk(0xB3300000, meta + chunk(0x33320001, b"\x11" * (496 - len(meta)) + body))


def output_payload(pack, size):
    pos = pack.index(struct.pack("<I", 0x33310003))
    key, addr, count = struct.unpack_from("<III", pack, pos + 8)
    assert key == 0x12345678
    return psdata._decode(pack[addr:addr + count], size)


def event():
    row = bytearray(320)
    struct.pack_into("<hbb", row, 0x78, 1003, 2, 1)
    row[0x98] = 1
    row[0x11C] = 3
    for i in range(3):
        struct.pack_into("<8sI", row, 0xD4 + 24 * i, b"FULLNAME", 33 + i)
    return row


class AdapterTests(unittest.TestCase):
    def test_reduced_ps2_hud(self):
        w, h = 104, 40
        info = bytearray(124)
        fmt = bytearray(84)
        key = 9
        rows = bytes(i % 251 for i in range(w * h))
        body = psdata._encode(rows + bytes(1024))
        struct.pack_into("<I", info, 36, key)
        struct.pack_into("<5IHH", info, 48, 0, len(rows), len(rows), 1024, len(rows), w, h)
        info[12:17] = b"GAUGE"
        info[72:75] = bytes((7, 6, 8))
        info[78] = 1
        fmt[4] = 19
        fmt[16:20] = info[68:72]

        def build(name=b"HUD"):
            head = struct.pack("<I32s64s24x", 3, name, b"Global\\HudTextures.tpk")
            tables = chunk(0x33310001, head) + chunk(0x33310002, struct.pack("<II", key, 0))
            tables += chunk(0x33310003, struct.pack("<5I", key, 512, len(body), 256, 0))
            tables += chunk(0x33310004, info) + chunk(0x33310005, fmt)
            meta = chunk(0xB3310000, tables)
            return chunk(0xB3300000, meta + chunk(0x33320001, b"\x11" * (496 - len(meta)) + body))

        native = psdata.convert_textures(build())
        pos = native.index(struct.pack("<I", 0x33310004)) + 8
        self.assertEqual(struct.unpack_from("<HH", native, pos + 68), (128, 64))
        pos = native.index(struct.pack("<I", 0x33310003)) + 8
        offset, length = struct.unpack_from("<II", native, pos + 4)
        raw = psdata._decode(native[offset:offset + length], 128 * 64 + 1024)
        for x, y in ((0, 0), (126, 62), (127, 63), (30, 11)):
            self.assertEqual(raw[y * 128 + x],
                             rows[int((y + .5) * h / 64) * w + int((x + .5) * w / 128)])
        self.assertRaises(ValueError, psdata.convert_textures, build(b"TEST"))
        info[72] = 6
        self.assertRaises(ValueError, psdata.convert_textures, build())
        info[72] = 7
        struct.pack_into("<I", info, 52, len(rows) + 64)
        self.assertRaises(ValueError, psdata.convert_textures, build())

    def test_p8_raw_and_compressed(self):
        raw = psdata.convert_textures(fixture())
        self.assertEqual(raw, psdata.convert_textures(fixture(compressed=True)))
        body = output_payload(raw, 1152)
        self.assertEqual(body[:9], bytes((0, 4, 8, 12, 16, 20, 24, 28, 2)))
        self.assertEqual(body[16], 32)
        self.assertEqual(body[32], 17)
        self.assertEqual(body[64], 80)
        self.assertEqual(body[160:164], bytes((7, 9, 16, 32)))
        self.assertEqual(body[192:196], bytes((7, 9, 8, 16)))
        self.assertEqual(body[-4:], bytes((7, 9, 255, 255)))

    def test_p4_expansion(self):
        body = output_payload(psdata.convert_textures(fixture(4)), 1280)
        self.assertEqual(body[:32], bytes((0, 2, 4, 6, 8, 10, 12, 14,
                                          1, 3, 5, 7, 9, 11, 13, 15)) * 2)
        self.assertEqual(body[64:96], bytes(16) + bytes((1,)) * 16)
        self.assertEqual(body[288:292], bytes((7, 9, 8, 16)))
        self.assertEqual(body[320:], bytes(960))

    def test_direct_colour(self):
        body = output_payload(psdata.convert_textures(fixture(32)), 512)
        self.assertEqual(body, b"\x03\x02\x01\x80" * 128)

    def test_gs_lane_order(self):
        # Scalar GS address calculation, independent of grouped word copies.
        for p4, width in ((False, 48), (True, 96)):
            height = 12
            data = bytes((i * 83 + i // 5) & 255 for i in range(width * height // (1 + p4)))
            expected = bytearray()
            for y in range(height):
                for x in range(width):
                    base = ((y & ~3) + 2 * (y & 1)) * width
                    column = (x & 7) ^ ((y + 2) & 4)
                    if p4:
                        # A 32-pixel block has two halves with independent
                        # even/odd bytes. The y pair selects the nibble.
                        addr = base // 2 + (x // 32) * 32 + (x & 16) + 2 * column + ((x >> 3) & 1)
                        expected.append((data[addr] >> (4 * ((y >> 1) & 1))) & 15)
                    else:
                        addr = base + (x // 16) * 32 + 4 * column + ((x >> 2) & 2) + ((y >> 1) & 1)
                        expected.append(data[addr])
            self.assertEqual(psdata._indices(data, width, height, p4, True), expected)
            if not p4:
                view = memoryview(b"".join(bytes((v, 0)) for v in data))[::2]
                self.assertEqual(psdata._indices(view, width, height, p4, True), expected)
            for w, h in ((width - 1, height), (width, height - 1)):
                with self.assertRaisesRegex(ValueError, "Invalid GS transfer dimensions"):
                    psdata._indices(data, w, h, p4, True)
            with self.assertRaises(ValueError):
                psdata._indices(data[:-1], width, height, p4, True)

    def test_jdlz_run_boundaries(self):
        # Pin the previous byte stream, including literal tails after the
        # 4098-byte match limit, adjacent runs, newlines and flag reloads.
        lengths = (1, 2, 3, 4, 5, 4098, 4099, 4100, 4101, 4102, 8197)
        data = b"".join(bytes([i]) * n for i, n in enumerate(lengths))
        data += bytes(range(256)) + b"\xff" * 16394 + b"\0" * 12298
        encoded = psdata._encode(data)
        self.assertEqual(hashlib.sha256(encoded).hexdigest(),
                         "9e6862dce0ce9ae177dd39acaace4589f13e17cafdc4e5f609d24071d657c7d3")
        self.assertEqual(psdata._decode(encoded, len(data)), data)

    def test_jdlz_flag_reloads_and_overlap(self):
        value = (b"a" * 4100 + bytes(range(256)) + b"z" * 5) * 10
        self.assertEqual(psdata._decode(psdata._encode(value), len(value)), value)
        # 17 literal bytes followed by a long-distance match back to byte zero.
        tokens = b"\0\0abcdefgh\0ijklmnop\x02q\0\0"
        blob = b"JDLZ\x02\x10\0\0" + struct.pack("<II", 20, 16 + len(tokens)) + tokens
        self.assertEqual(psdata._decode(blob, 20), b"abcdefghijklmnopqabc")
        with self.assertRaisesRegex(ValueError, "match"):
            psdata._decode(blob[:16] + b"\1" + blob[17:], 20)

    def test_reject_damaged_packs(self):
        pack = fixture()
        with self.assertRaisesRegex(ValueError, "standalone"):
            psdata.convert_textures(pack + chunk(3, b""))
        with self.assertRaisesRegex(ValueError, "parent"):
            psdata.convert_textures(pack[:-1])
        bad = bytearray(pack)
        bad[bad.index(b"ABC") + 24] ^= 1
        with self.assertRaisesRegex(ValueError, "hash"):
            psdata.convert_textures(bad)
        bad = bytearray(fixture(compressed=True))
        bad[512] = 0
        with self.assertRaisesRegex(ValueError, "JDLZ"):
            psdata.convert_textures(bad)

    def test_event_rivals_and_alignment(self):
        container = chunk(0x80034A00, chunk(0x34A02, event()))
        tail = chunk(0x34A01, b"untouched")
        image = fixture() + container + tail
        result = psdata.convert_events(psdata._encode(image))
        decoded = psdata._decode(result, struct.unpack_from("<I", result, 8)[0])
        self.assertTrue(decoded.endswith(tail))
        self.assertEqual((len(decoded) - len(image)) % 128, 0)
        a = decoded.index(struct.pack("<II", 0x34A02, 332)) + 8
        self.assertEqual(decoded[a:a + 0xD4], event()[:0xD4])
        for i in range(3):
            name, key = struct.unpack_from("<12sI", decoded, a + 0xD4 + i * 28)
            self.assertEqual((name, key), (b"FULLNAME" + bytes(4), 33 + i))
        self.assertEqual(decoded[a + 0x128:a + 332], event()[0x11C:])

    def test_bad_event_and_source(self):
        with self.assertRaisesRegex(ValueError, "records"):
            psdata._events(event()[:-1])
        with self.assertRaisesRegex(ValueError, "counts"):
            psdata._events(event() * 2)
        other = type("Source", (), {"edition": "other"})
        with self.assertRaisesRegex(ValueError, "PS2 USA"):
            psdata.convert(other, "FrontEnd/FrontB.lzc")


def verify_native():
    """Optional local regression with owner-supplied media and host probe."""
    import console_source

    parser = argparse.ArgumentParser()
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    args = parser.parse_args()
    source = console_source.open_source(args.iso)
    test = unittest.TestCase()
    test.assertIsNotNone(source)

    def probe(command, *params):
        result = subprocess.run([args.probe.resolve(), command, *params],
                                text=True, capture_output=True, check=False)
        test.assertEqual(result.returncode, 0, result.stderr or result.stdout[-500:])
        test.assertFalse(result.stderr)
        test.assertTrue(result.stdout)
        return result.stdout

    with tempfile.TemporaryDirectory(prefix="psdata-", dir=args.scratch) as folder:
        root = Path(folder)
        for name, count, digest in (
            ("Cars/240SX/TEXTURES.BIN", 119,
             "b270d8c463289a1de63abcb677e3450b4b6ad8d603591f9630fe2ee804883448"),
            ("Tracks/TEX1003TRACK.BIN", 6,
             "5d593761e2126b13c7d5f5d239052c573e093e3c3c0a2403821154b215448fce"),
        ):
            path = root / Path(name).name
            path.write_bytes(psdata.convert(source, name))
            report = probe("textures", path)
            test.assertIn(f"valid textures: {count}\n", report)
            test.assertIn("(path hash matches)", report)
            output = root / path.stem
            report = probe("export-textures", path, output, "tga")
            test.assertIn(f"exported: {count} of {count}", report)
            files = sorted(output.glob("*.tga"))
            test.assertEqual(len(files), count)
            pixels = hashlib.sha256()
            for file in files:
                pixels.update(file.read_bytes()[18:])
            test.assertEqual(pixels.hexdigest(), digest)
            print(name, "native load and pixel digest OK")

        global_b, front, track = root / "GLOBALB.BUN", root / "FrontB.lzc", root / "TRACKB1003.lzc"
        global_b.write_bytes(source.read("Global/GLOBALB.BUN"))
        track.write_bytes(source.read("Tracks/TRACKB1003.lzc"))
        data = psdata.convert(source, "FrontEnd/FrontB.lzc")
        front.write_bytes(data)
        plain = root / "FrontB.bun"
        plain.write_bytes(psdata._decode(data, struct.unpack_from("<I", data, 8)[0]))
        test.assertIn("textures: 487 valid 487", probe("pack-set", plain))
        test.assertIn("count 116\n", probe("race-events", global_b, front))
        test.assertIn("finished yes", probe("race-timing", global_b, front, track,
                                            "1", "--drive", "forward"))
        print("FrontB textures, events and event 1 timing OK")


if __name__ == "__main__":
    if "--iso" in sys.argv:
        verify_native()
    else:
        unittest.main()
