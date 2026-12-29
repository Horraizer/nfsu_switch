"""Run standalone or pass --host BUILD and repeated --source DISC_OR_FOLDER.

Real-media checks run nfsu_audio_dump in manifest mode without playback.
"""

import argparse
import hashlib
import io
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock

if __package__:
    from . import console_source, stream_audio
else:
    import console_source
    import stream_audio


_NAMES = (
    "SNDSTREAMS/STRM_Music_UG0_MB.ast",
    "SNDSTREAMS/STRM_SpecialStream_MB.ast",
    "Sound/STRMBANK/STRM_English_Speech_MB.abk",
    "Sound/STRMBANK/STRM_Music_UG0_MB.abk",
    "Sound/STRMBANK/STRM_SpecialStream_MB.abk",
    "SpeechStreams/STRM_English_Speech_MB.ast",
)


def _block(platform, left, right, count, codec):
    # Two planar channels. GameCube mixes little-endian chunk sizes with
    # big-endian counts. Only PS2 explicitly stores the rate.
    patches = b"PT" + bytes(({2: 5, 3: 7, 4: 6}[platform], 0))
    patches += bytes((0x80, 1, 3, 0x85, 1, count, 0x82, 1, 2, 0xa0, 1, codec))
    if platform == 2:
        patches += b"\x84\x02\x5d\xc0"
    patches += b"\xff"
    endian = ">" if platform == 4 else "<"
    data = struct.pack("<4sI", b"SCHl", len(patches)+8) + patches
    data += b"SCCl\x0c\0\0\0" + struct.pack(endian+"I", 1)
    data += struct.pack("<4sI", b"SCDl", 20+len(left)+len(right))
    data += struct.pack(endian+"III", count, 0, len(left)) + left + right
    data += b"SCEl\x08\0\0\0"
    return data + bytes(-len(data) % 128)


def _convert_segment(data, platform):
    stream = io.BytesIO()
    stream_audio._segment(data, platform, stream)
    return stream.getvalue()


class StreamTests(unittest.TestCase):
    def test_inventory(self):
        self.assertEqual(stream_audio.bank_names(), _NAMES)
        catalog = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
        self.assertEqual(tuple(name for name in catalog if name in _NAMES), _NAMES)

    def test_wrong_source_or_archive(self):
        emit = Mock()
        for source in (None, Mock(edition="PC"),
                       Mock(edition="PlayStation 2 USA SLUS_208.11", _image=Mock(archive=True))):
            with self.assertRaises(ValueError):
                stream_audio.convert(source, emit)
        emit.assert_not_called()

    def test_size_and_identity_before_output(self):
        source = Mock(edition="Original Xbox 45410047", _image=None)
        emit = Mock()
        source.size.side_effect = KeyError(_NAMES[3])
        with self.assertRaisesRegex(ValueError, "Missing"):
            stream_audio.convert(source, emit)
        source.size.side_effect = [1 << 30]
        with self.assertRaisesRegex(ValueError, "size"):
            stream_audio.convert(source, emit)
        source.read.assert_not_called()
        source.size.side_effect = [944, 152024832]
        source.read.return_value = bytes(944)
        with self.assertRaisesRegex(ValueError, "identity"):
            stream_audio.convert(source, emit)
        source.read.assert_called_once_with(_NAMES[3])
        emit.assert_not_called()

    def test_offsets_and_pointers(self):
        data = bytearray(stream_audio._stream_bank(0x594, [0, 128]))
        data[8] = 2

        def offsets(raw):
            return stream_audio._offsets(raw, 2, 0x594, 2, 256)

        self.assertEqual(offsets(data), [0, 128, 256])
        for pos, value in ((28, 0xffffffff), (136, 0), (160, 188), (164, 3),
                           (168, 2), (172, 128), (176, 1), (184, 0), (184, 1), (184, 256)):
            with self.subTest(pos=pos, value=value), self.assertRaises(ValueError):
                changed = data.copy()
                struct.pack_into("<I", changed, pos, value)
                offsets(changed)

    def test_ea_xa_unchanged_and_rate_explicit(self):
        left, right = b"\xee" + bytes(60), b"\x22" + bytes(14)
        for platform in (2, 3, 4):
            raw = _block(platform, left, right, 28, 10)
            result = _convert_segment(raw, platform)
            self.assertEqual(result[:12], b"SCHl\x20\0\0\0PT\0\0")
            self.assertIn(b"\x84\x02\x5d\xc0", result[:32])
            self.assertIn(b"\xa0\x01\x0a", result[:32])
            self.assertEqual(struct.unpack_from("<4sII4sIIII", result, 32),
                             (b"SCCl", 12, 1, b"SCDl", 96, 28, 0, 61))
            self.assertEqual(result[64:140], left + right)
            self.assertEqual(result[140:], b"SCEl\x08\0\0\0" + bytes(108))

    def test_xbox_ima_to_planar_pcm(self):
        left = bytes(4) + b"\x17" + bytes(31)
        right = struct.pack("<h", -77) + bytes(34)
        result = _convert_segment(_block(3, left, right, 64, 20), 3)
        self.assertIn(b"\xa0\x01\x08", result[:32])
        self.assertEqual(struct.unpack_from("<4sIIII", result, 44), (b"SCDl", 276, 64, 0, 128))
        self.assertEqual(struct.unpack_from("<hhh", result, 64), (0, 11, 17))
        self.assertEqual(result[192:320], struct.pack("<h", -77)*64)
        self.assertEqual(result[320:324], b"SCEl")
        with self.assertRaises(ValueError):
            _convert_segment(_block(3, left[:-1], right, 64, 20), 3)
        with self.assertRaises(ValueError):
            _convert_segment(_block(4, left, right, 64, 20), 4)

    def test_malformed_blocks(self):
        raw = _block(2, bytes(15), bytes(15), 28, 10)
        pos = raw.index(b"SCDl")
        for offset, value in ((4, 0xffffffff), (pos-4, 2), (pos+4, 0xffffffff),
                              (pos+8, 27), (pos+12, 1), (pos+16, 16), (pos+50, 0)):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                changed = bytearray(raw)
                struct.pack_into("<I", changed, offset, value)
                _convert_segment(changed, 2)
        for changed in (raw[:7], raw[:pos+10], raw[:pos+57], raw[:-1]+b"\x01", raw+bytes(128)):
            with self.assertRaises(ValueError):
                _convert_segment(changed, 2)


# SHA-256 of the host decoder's manifest, including all PCM frame digests.
_COMMON = "d3db285dc0a91a7fc9b91438634684b0778c81c9f9c0d069b2cc4796d9e83325"
_MANIFESTS = {
    "PlayStation 2 USA SLUS_208.11": _COMMON,
    "GameCube USA GNDE69": _COMMON,
    "Original Xbox 45410047": "18ec5c924026cccc3fa6e2adcc82d3618844f89d38b8e8b89abf6ecec9880fef",
}


def verify(path, host):
    check = unittest.TestCase()
    source = console_source.open_source(path)
    check.assertIsNotNone(source)
    special = "Sound/Streams/STRM_SpecialStream_MB.ast"

    # Corrupt one payload byte in the last pair, preserving size and layout.
    # No output from any pair may reach the caller.
    def damaged(name, offset=0, length=None):
        data = source.read(name, offset, length)
        if name == special and not offset:
            index = data.index(b"SCDl") + 23
            data = data[:index] + bytes([data[index] ^ 1]) + data[index+1:]
        return data

    bad = Mock(edition=source.edition, _image=None, size=source.size, read=damaged)
    emit = Mock()
    with check.assertRaisesRegex(ValueError, "stream identity"):
        stream_audio.convert(bad, emit)
    emit.assert_not_called()

    with tempfile.TemporaryDirectory(prefix="stream-audio-") as tmp:
        root = Path(tmp) / "data"
        names = []

        def write(name, data):
            check.assertIsInstance(data, bytes)
            check.assertIn(name, _NAMES)
            names.append(name)
            dest = root / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            with dest.open("xb") as out:
                out.write(data)

        stream_audio.convert(source, write)
        check.assertEqual(tuple(names), _NAMES)
        # These two identities are used in the front-end's bank checks.
        for i, size, digest in (
            (3, 492, "7e271d482ea24c8e74ff14944caa4a65ad2e9a0d026067baa9c3ec468320acb6"),
            (2, 3492, "559026e18384f37a0a1df7fa4f2c09ebef75bb1faa69c430978031bde684dd02"),
        ):
            bank = (root / _NAMES[i]).read_bytes()
            check.assertEqual((len(bank), hashlib.sha256(bank).hexdigest()), (size, digest))

        manifest = Path(tmp) / "manifest.txt"
        binary = host / ("nfsu_audio_dump.exe" if sys.platform == "win32" else "nfsu_audio_dump")
        result = subprocess.run([binary, root, Path(tmp) / "unused", "--manifest", manifest],
                                capture_output=True, timeout=180)
        check.assertEqual((result.returncode, result.stderr), (0, b""))
        check.assertIn(b"total banks=3 samples=0 streams=3 segments=337 absent_companions=0",
                       result.stdout)
        check.assertEqual(result.stdout.count(b" rate=24000 "), 337)
        digest = hashlib.sha256(manifest.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
        check.assertEqual(digest, _MANIFESTS[source.edition])
        print(f"{source.edition} OK, six files, 337 decoded stream segments, damaged AST rejected")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path)
    parser.add_argument("--source", type=Path, action="append")
    args = parser.parse_args()
    if bool(args.host) != bool(args.source):
        parser.error("supply --host and --source together")
    if not unittest.main(argv=[sys.argv[0]], exit=False).result.wasSuccessful():
        sys.exit(1)
    for path in args.source or []:
        verify(path, args.host.resolve())
