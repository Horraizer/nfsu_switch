from pathlib import Path
import struct
import tempfile
import unittest

import console_movies as m


class Tests(unittest.TestCase):
    def test_xa(self):
        val, history = m._xa(bytes([0x0c, 0x1f])+bytes(13), 2, (0, 0))
        self.assertEqual(list(val), [1, -1])
        self.assertEqual(history, (-1, 1))
        block = b"\xee"+struct.pack(">4h", 12, -13, 17, -19)+bytes(52)
        val, history = m._xa(block, 2, (4, 8))
        self.assertEqual(list(val), [17, -19])
        self.assertEqual(history, (12, -13))
        for bad in (b"", b"\xee"+bytes(59), b"\x40"+bytes(14), bytes(14)):
            with self.assertRaises(ValueError):
                m._xa(bad, 1, (0, 0))

    def test_metadata(self):
        for bad in (b"x", b"MADk"+bytes(4), b"MADk\x09\0\0\0"):
            with self.assertRaises(ValueError):
                list(m._parts(bad))
        self.assertEqual(list(m._parts(m._chunk(b"SCEl")))[0][0], b"SCEl")
        self.assertRaises(ValueError, m._format, m._header(44100, 1234))

    def test_keyframe(self):
        frame = m._keyframe(bytes([128]) * 384, 16, 16)
        self.assertEqual(frame[:4], b"MADk")
        # Six blocks of DC (0), EOB (10), padded to a whole word.
        self.assertEqual(frame[24:], self.gray())

    @staticmethod
    def gray():
        raw = int("0000000010"*6+"0000", 2).to_bytes(8, "big")
        return b"".join(raw[p:p+2][::-1] for p in range(0, 8, 2))

    def test_pack(self):
        import numpy as np
        bits = "000001" + "0"*26 + "1010101" + "1"*22
        expected = int(bits+"000", 2).to_bytes(8, "big")
        encoded = m._packbits(np.array([1, 0, 85, 4194303]), np.array([6, 26, 7, 22]))
        self.assertEqual(encoded, b"".join(expected[i:i+2][::-1] for i in range(0, 8, 2)))

    def test_xbox(self):
        samples = struct.pack("<4h", 42, -72, 700, -999)
        data = m._chunk(b"SCDl", struct.pack("<III", 2, 0, 4)+samples)
        pcm, rate = m._unpack_audio([data], (7, 2, 44100, 2))
        self.assertEqual(pcm.tolist(), [[42, -72], [700, -999]])
        self.assertEqual(rate, 44100)
        self.assertEqual(m._pcm_chunk(pcm)[25:29], struct.pack(">2h", 42, -72))
        for broken in (data[:-2], data[:16]+bytes(4)+data[20:], data[:10]):
            self.assertRaises(ValueError, m._unpack_audio, [broken], (7, 2, 44100, 2))
        self.assertRaises(ValueError, m._unpack_audio, [data], (7, 2, 44100, 3))

    def test_failure_cleanup(self):
        class Broken:
            def read(self, *args):
                return bytes(12)

            def size(self, name):
                return 12
        with tempfile.TemporaryDirectory() as root:
            dest = Path(root)/"old.mad"
            self.assertRaises(ValueError, m.convert, Broken(), "X", dest)
            self.assertFalse(dest.exists())
            dest.write_bytes(b"prior")
            self.assertRaises(FileExistsError, m.convert, Broken(), "X", dest)
            self.assertEqual(dest.read_bytes(), b"prior")


if __name__ == "__main__":
    unittest.main()
