"""Unit tests and optional --stage DIR checks against a raw PS2 MW stage."""

import argparse
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

if __package__:
    from . import mwps_textures as mw
else:
    import mwps_textures as mw


def _huff(bits, length, escape=3):
    stream = bits + "0" * (-len(bits) % 8)
    data = b"\x30\xfb" + length.to_bytes(3, "big") + bytes([escape])
    data += int(stream, 2).to_bytes(len(stream)//8, "big")
    return b"HUFF\x01\x10\0\0" + struct.pack("<II", length, len(data)) + data


# One 1-bit code and two 2-bit codes. Byte values 0, 2, 3 (escape).
_TREE = "101110" + "100101100"
_END = "111001"


class HuffTests(unittest.TestCase):
    def test_literal_repeat_and_escape(self):
        # Decode 0, 2, four more copies of 2 and a raw byte.
        bits = _TREE + "010" + "1101000" + "11100000111000" + _END
        self.assertEqual(mw._huff(_huff(bits, 7), 7), b"\0" + b"\x02"*5 + b"8")

    def test_circular_alphabet(self):
        # First symbol is 255. Subsequent zero skips select 0 then 1.
        tree = "101110" + "000000100000011" + "100100"
        blob = _huff(tree + "010" + _END, 2, 1)
        self.assertEqual(mw._huff(blob, 2), b"\xff\0")

    def test_bad_trees_and_runs(self):
        for bits in ("111", "0"*24, "100"*16, "101110000000100000100",
                     _TREE+"11101", _TREE+"011101", _TREE+"00", _TREE+_END):
            with self.subTest(bits=bits), self.assertRaises(ValueError):
                mw._huff(_huff(bits, 1), 1)

    def test_bad_size_end_and_pad(self):
        bits = _TREE + "0" + _END
        blob = _huff(bits, 1)
        self.assertEqual(mw._huff(blob, 1), b"\0")
        for data, expected in ((blob[:-1], 1), (blob, 2), (_huff(_TREE+"0", 1), 1),
                               (_huff(bits+"1", 1), 1), (_huff(bits+"0"*16, 1), 1),
                               (_huff(bits, 1 << 20), 1 << 20)):
            with self.subTest(size=len(data), expected=expected), self.assertRaises(ValueError):
                mw._huff(data, expected)


def _surface(code):
    width = 32 if code == 4 else 16
    info, fmt = bytearray(124), bytearray(84)
    struct.pack_into("<I", info, 36, 9)
    colors = 16 if code == 4 else 256
    struct.pack_into("<5IHH", info, 48, 0, 256, 256, colors*4, 256, width, 16)
    info[72:75] = bytes((width.bit_length()-1, 4, code))
    info[78] = 1
    fmt[4] = 20 if code == 4 else 19
    fmt[16:20] = info[68:72]
    fmt[23] = 1
    palette = b"".join(bytes((i, 17, 19, i)) for i in range(colors))
    return info, fmt, bytes(range(256)) + palette


class SurfaceTests(unittest.TestCase):
    def test_indexed_vinyl_and_alpha(self):
        for code in (8, 128):
            image = mw._image(9, *_surface(code), True)
            self.assertEqual(image.mode, "RGBA")
            self.assertEqual(image.size, (16, 16))
            # Transfer index 8 reads palette slot 16 in GS CSM1.
            self.assertEqual(image.getpixel((2, 0)), (16, 17, 19, 32))
            self.assertEqual(image.getchannel("A").getextrema(), (0, 255))

    def test_underbody_with_palette_before_pixels(self):
        info, fmt, data = _surface(4)
        struct.pack_into("<II", info, 48, 64, 0)
        image = mw._image(9, info, fmt, data[256:]+data[:256], False)
        self.assertEqual(image.size, (32, 16))
        self.assertEqual(image.getpixel((1, 0)), (2, 17, 19, 4))
        self.assertEqual(image.getpixel((0, 2)), (0, 17, 19, 0))

    def test_wrong_id_swizzle_dimensions_and_ranges(self):
        for index in (36, 48, 52, 56, 60, 64, 68, 72, 74, 78):
            info, fmt, data = _surface(8)
            info[index] ^= 1
            with self.subTest(index=index), self.assertRaises(ValueError):
                mw._image(9, info, fmt, data, True)
        info, fmt, data = _surface(4)
        for field in (4, 16, 23):
            with self.subTest(field=field), self.assertRaises(ValueError):
                changed = fmt.copy()
                changed[field] ^= 1
                mw._image(9, info, changed, data, False)
        with self.assertRaises(ValueError):
            mw._image(9, info, fmt, data[:-1], False)

    def test_missing_or_mismatched_files(self):
        with tempfile.TemporaryDirectory(prefix="mwps-test-") as tmp:
            root = Path(tmp)
            with self.assertRaisesRegex(ValueError, "Missing"):
                mw.materials(root)
            path = root / "CARS/BMWM3GTRE46/TEXTURES.BIN"
            path.parent.mkdir(parents=True)
            path.write_bytes(bytes(143616))
            with self.assertRaisesRegex(ValueError, "identity"):
                mw.materials(root)


def verify(root):
    check = unittest.TestCase()
    images = mw.materials(root)
    expected = [(512, 512), (256, 256), (256, 256), (128, 128), (128, 128),
                (128, 64), (128, 64)] + [(4, 4)]*5 + [(128, 64), (128, 64)]
    check.assertIsInstance(images, list)
    check.assertEqual([image.size for image in images], expected)
    digest = hashlib.sha256()
    for image in images:
        check.assertEqual(image.mode, "RGBA")
        digest.update(struct.pack("<II", *image.size))
        digest.update(image.tobytes())
    check.assertEqual(digest.hexdigest(),
                      "eb138bbafadb85a60ebf64d519a11b190ebb544d3815f7a988574f37ae1ef46d")
    check.assertEqual(images[0].getchannel("A").getextrema(), (255, 255))
    check.assertEqual(images[0].getpixel((0, 0)), (186, 192, 198, 255))
    check.assertEqual(images[0].getpixel((200, 200)), (23, 48, 106, 255))
    check.assertEqual(images[4].getchannel("A").getextrema(), (0, 255))
    check.assertEqual(images[6].getpixel((27, 40)), (40, 11, 13, 255))
    check.assertEqual(images[13].getpixel((27, 40)), (84, 25, 17, 255))

    # Exercise layout checks independently of whole-file authentication.
    data = (root / "CARS/BMWM3GTRE46/TEXTURES.BIN").read_bytes()
    table = data.index(struct.pack("<I", 0x33310003)) + 8
    slot = data.index(struct.pack("<I", 0x051ae6de), table)
    for offset in (0, 4, 8, 12, 16, 20):
        changed = bytearray(data)
        struct.pack_into("<I", changed, slot+offset, 0xffffffff)
        with check.assertRaisesRegex(ValueError, "blob record"):
            mw._surfaces(changed, ("KIT00_BRAKELIGHT_OFF",))
    preset = bytearray((root / "GLOBAL/GLOBALB.BUN").read_bytes())
    preset[preset.index(b"M3GTRCAREERSTART\0")+364] ^= 1
    with check.assertRaisesRegex(ValueError, "career preset"):
        mw._bottom(preset)
    print(f"PS2 M3 GTR 14 RGBA images OK, M3GTR03 texture SHA-256 {digest.hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path)
    args = parser.parse_args()
    if not unittest.main(argv=[sys.argv[0]], exit=False).result.wasSuccessful():
        sys.exit(1)
    if args.stage:
        verify(args.stage)
