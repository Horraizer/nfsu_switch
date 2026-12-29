"""Synthetic rejection tests and an optional native check on local console banks."""

import hashlib
from pathlib import Path
import struct
import sys
import unittest

if __package__:
    from . import tuning
else:
    import tuning


def chunk(kind, body):
    return struct.pack("<II", kind, len(body)) + body


class TuningTests(unittest.TestCase):
    def setUp(self):
        self.table = chunk(0x34600, b"\x11" * 8 + bytes(35 * 3216))

    def test_missing_or_nested(self):
        for data in (b"", chunk(1, bytes(8)), chunk(0x80000000, self.table)):
            with self.assertRaisesRegex(ValueError, "Missing"):
                tuning.normalize(data)

    def test_compressed(self):
        with self.assertRaisesRegex(ValueError, "uncompressed"):
            tuning.normalize(b"JDLZ" + bytes(12) + self.table)

    def test_truncation_including_after_table(self):
        for data in (self.table[:7], self.table[:-1], self.table + b"\0",
                     self.table + struct.pack("<II", 0, 0xFFFFFFFF)):
            with self.assertRaisesRegex(ValueError, "Truncated"):
                tuning.normalize(data)

    def test_duplicate(self):
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            tuning.normalize(self.table * 2)

    def test_layout(self):
        for data in (chunk(0x34600, bytes(35 * 3216)), chunk(0, b"") + self.table):
            with self.assertRaisesRegex(ValueError, "layout"):
                tuning.normalize(data)

    def test_matching_split_values_do_not_identify_a_table(self):
        candidate = bytearray(self.table)
        for i in range(35):
            value = 0.2 if i < 25 else 0.8 if i < 32 else 0.6
            struct.pack_into("<f", candidate, 16 + i * 3216 + 0x934, value)
        old = bytes(candidate)
        with self.assertRaisesRegex(ValueError, "Unrecognized"):
            tuning.normalize(candidate)
        self.assertEqual(candidate, old)


def verify_native():
    """Verify actual inputs without distributing, replacing or editing them."""
    import argparse
    import subprocess
    import tempfile

    parser = argparse.ArgumentParser()
    parser.add_argument("--verify", type=Path, nargs="+", required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    args = parser.parse_args()
    test = unittest.TestCase()

    def probe(path, expected, work):
        run = subprocess.run([args.probe.resolve(), "vehicle-tuning", path.resolve()],
                             cwd=work, capture_output=True, timeout=30)
        test.assertEqual(run.returncode, expected, run.stderr or run.stdout[-300:])
        test.assertTrue(run.stdout)
        test.assertFalse(run.stderr)
        return run.stdout

    for path in args.verify:
        raw = path.read_bytes()
        original = bytearray(raw)
        result = tuning.normalize(original)
        test.assertIsInstance(result, bytes)
        test.assertEqual(original, raw)
        # Locate the original chunk independently and reconstruct the only
        # permitted changes using measured little-endian IEEE 754 words.
        key = struct.pack("<II", 0x34600, 0x1B7B8) + b"\x11" * 8
        test.assertEqual(raw.count(key), 1)
        start = raw.index(key) + len(key)
        end = start + 35 * 3216
        expected = bytearray(raw)
        counts = [0, 0, 0]
        for i in range(35):
            offset = start + 3216 * i + 0x934
            word = struct.unpack_from("<I", raw, offset)[0]
            if word == 0x3E4CCCCD:
                counts[0] += 1
                struct.pack_into("<I", expected, offset, 0x3E4BC6A8)
            elif word == 0x3F4CCCCD:
                counts[1] += 1
                struct.pack_into("<I", expected, offset, 0x3F4D0E56)
            else:
                counts[2] += 1
                test.assertEqual(word, 0x3F19999A)
        test.assertEqual(counts, [25, 7, 3])
        test.assertEqual(result, expected)
        test.assertEqual(hashlib.sha256(result[start:end]).hexdigest(),
                         "0176c6f429becf69ddf4137634d45bb0abba11ddbeba1d586e68663c669f0578")
        test.assertRaises(ValueError, tuning.normalize, result)
        for offset in (start - 1, start, start + 0x934, end - 1):
            edited = bytearray(raw)
            edited[offset] ^= 1
            before = bytes(edited)
            test.assertRaises(ValueError, tuning.normalize, edited)
            test.assertEqual(edited, before)
        with tempfile.TemporaryDirectory(dir=args.scratch, prefix="tuning-") as folder:
            target = Path(folder) / "GLOBALB.BUN"
            target.write_bytes(result)
            test.assertIn(b"differs from the built-in 240SX tables at +0x934",
                          probe(path, 3, folder))
            report = probe(target, 0, folder)
            test.assertIn(b"equal to the built-in 240SX tables", report)
            test.assertIn(b"tuning: records 35 decoded 35 refused 0", report)
        test.assertEqual(path.read_bytes(), raw)
        print(path.name, "verified all 35 rows, exact delta and native vehicle-tuning")


if __name__ == "__main__":
    if "--verify" in sys.argv:
        verify_native()
    else:
        unittest.main()
