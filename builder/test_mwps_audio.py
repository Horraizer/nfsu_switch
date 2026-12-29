"""Unit checks, plus --root DIR for the five staged SLUS_213.51 files."""

import argparse
import hashlib
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import mwps_audio as audio
else:
    import mwps_audio as audio


def word(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


class InputTests(unittest.TestCase):
    def test_missing(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaisesRegex(ValueError, "CAR_66_ENG_MB_EE"):
                audio.build_audio(Path(d))

    def test_invalid_bank(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            bank = root / "SOUND/ENGINE/CAR_66_ENG_MB_EE.abk"
            bank.parent.mkdir(parents=True)
            with patch.object(audio.vehicle_audio, "_pcm_bank") as expand:
                for size in (112983, 112984, 112985):
                    bank.write_bytes(bytes(size))
                    with self.assertRaisesRegex(ValueError, "Unsupported PS2 MW audio"):
                        audio.build_audio(root)
                expand.assert_not_called()


class StagedTests(unittest.TestCase):
    source = None

    def test_ps2(self):
        if self.source is None:
            self.skipTest("supply --root with staged PS2 MW files")
        folder = self.source / "SOUND/ENGINE"
        data = audio.build_audio(self.source)
        self.assertEqual(len(data), 414553)
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         "7ee6868adac986d20fca6b7e8541dc4ac7d79d29269ee4cadc9e88e915a36e4b")
        pos = 0
        for name in ("CAR_66_ENG_MB_EE.abk", "GIN_TVR_Cerbera.gin", "GIN_TVR_Cerbera_DCL.gin"):
            original = (folder / name).read_bytes()
            self.assertEqual(data[pos:pos + len(original)], original)
            pos += len(original)
        for name, samples in (("CAR_WHINE_00.abk", 1), ("SWTN_CAR_66_MB.abk", 12)):
            original = (folder / name).read_bytes()
            size = word(data, pos + 20)
            converted = data[pos:pos + size]
            pos += size
            base = word(converted, 32)
            self.assertEqual(base + word(converted, 36), word(converted, 48))
            self.assertEqual(converted[92:base], original[92:base])
            old, new = word(original, 56), word(converted, 56)
            self.assertEqual(original[word(original, 48):old], converted[word(converted, 48):new])
            self.assertEqual(word(converted, new), word(original, old))
            for i in range(word(original, old)):
                field = 8 + 12 * i
                self.assertEqual(converted[word(converted, new + field):],
                                 original[word(original, old + field):])
            self.assertEqual(struct.unpack_from("<H", converted, base + 6)[0], samples + 1)
            for i in range(1, samples + 1):
                slot = base + 20 + 4 * i
                before = audio.vehicle_audio._patches(original, slot + word(original, slot), len(original), 5)
                after = audio.vehicle_audio._patches(converted, slot + word(converted, slot), len(converted), 0)
                self.assertEqual(after[0xa0], 8)
                for tag in (0x84, 0x85, 0x86, 0x87):
                    self.assertEqual(after.get(tag), before.get(tag))
                start = base + after[0x88]
                end = start + after[0x85] * 2
                self.assertLessEqual(end, word(converted, 48))
                # The source SWTN slot 3 contains 336 frames of silence.
                # Retain the slot and all original sample IDs.
                if i == 3:
                    self.assertEqual(after[0x85], 336)
                    offset = base + before[0x88]
                    for block in range(offset, offset + 12 * 16, 16):
                        self.assertEqual(original[block + 2:block + 16], bytes(14))
                    self.assertEqual(converted[start:end], bytes(672))
                else:
                    self.assertTrue(any(converted[start:end]))
        self.assertEqual(pos, len(data))

    def test_each_damaged_input(self):
        if self.source is None:
            self.skipTest("supply --root with staged PS2 MW files")
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            folder = root / "SOUND/ENGINE"
            folder.mkdir(parents=True)
            with patch.object(audio.vehicle_audio, "_pcm_bank") as expand:
                for name, _, _ in audio._FILES:
                    target = folder / name
                    data = (self.source / "SOUND/ENGINE" / name).read_bytes()
                    target.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
                    with self.assertRaisesRegex(ValueError, name):
                        audio.build_audio(root)
                    target.write_bytes(data)
                expand.assert_not_called()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path)
    args, rest = parser.parse_known_args()
    StagedTests.source = args.root
    unittest.main(argv=[__file__, *rest])
