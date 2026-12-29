"""Unit checks plus optional non-playing verification on user-supplied media."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import vehicle_audio as audio


class ConversionTests(unittest.TestCase):
    def test_allowlist(self):
        names = audio.bank_names()
        self.assertEqual(len(set(names)), 92)
        self.assertEqual(sum(n.endswith(("_ENG_MB.abk", "_EXH_MB.abk")) for n in names), 32)
        self.assertTrue(all(n.isascii() and "music" not in n.lower() for n in names))

    def test_xbox_blocks(self):
        # Independent IMA steps from index zero. Nibble 63 must be discarded.
        data = bytes(4) + b"\x17" + bytes(30) + b"\xf0" + struct.pack("<h", -77) + bytes(34)
        pcm = audio._xbox(data, 65)
        self.assertEqual(struct.unpack_from("<hhh", pcm), (0, 11, 17))
        self.assertEqual(struct.unpack_from("<h", pcm, 128), (-77,))
        self.assertEqual(len(pcm), 130)
        with self.assertRaises(audio.AudioError):
            audio._xbox(data[:-1], 65)
        with self.assertRaises(audio.AudioError):
            audio._xbox(bytes(2) + b"\x59" + bytes(33), 64)

    def test_ps2_history(self):
        frame = bytes((12, 0)) + bytes(13) + b"\x7f"
        next_frame = bytes((28, 1)) + bytes(14)
        pcm = audio._ps2(frame + next_frame, 56)
        self.assertEqual(struct.unpack_from("<hhhh", pcm, 52), (-1, 7, 6, 5))
        with self.assertRaises(audio.AudioError):
            audio._ps2(b"\x50" + frame[1:], 28)

    def test_gc_dsp_and_resident_pcm(self):
        coefs = struct.pack(">h", 1024) + bytes(31)
        data = b"\x01\x4f\x00" + bytes(5)
        self.assertEqual(audio._gamecube(data, 3, coefs), struct.pack("<hhh", 8, 2, 1))
        self.assertEqual(audio._gamecube(memoryview(b"\xff\x81\x12\x34"), 2, None),
                         struct.pack("<hh", -127, 4660))
        with self.assertRaises(audio.AudioError):
            audio._gamecube(b"\x80" + data[1:], 3, coefs)

    def test_bad_graphs_and_metadata(self):
        with self.assertRaises(audio.AudioError):
            list(audio._descriptors(b"\x01\x01\0\0", 0, 4))
        with self.assertRaises(audio.AudioError):
            list(audio._records(bytes(32), 0, 32, False, []))
        for node in [(15, [(-1, 16)], 16), (99, [], 16), (27, [], 16)]:
            with self.assertRaises(audio.AudioError):
                audio._program([node], 100, 200, 40, [], [])
        with self.assertRaises(audio.AudioError):
            audio._patches(b"PT\x07\0\x85\x03\0", 0, 7, 7)

    def test_reject_input_before_output(self):
        class Unrecognized:
            edition = "Original Xbox 45410047"

            def size(self, name):
                return 92

            def read(self, name):
                return bytes(92)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaisesRegex(audio.AudioError, "unrecognized or damaged"):
                audio.convert(Unrecognized(), root / "out")
            self.assertFalse((root / "out").exists())
            (root / "Sound").mkdir()
            with self.assertRaisesRegex(audio.AudioError, "existing Sound"):
                audio.convert(Unrecognized(), root)
            original = Unrecognized()
            original._root = root
            with self.assertRaisesRegex(audio.AudioError, "inside original"):
                audio.convert(original, root / "out")


# SHA-256 of native PCM manifest and concatenated native control traces.
_TRACES = {
    "Original Xbox 45410047": (
        "d18a186fc8c87151f78fdf9f041d5dca25c8038ff0d8c2da525a37e5ed5250a8",
        "3de5b19cedfdad07a0533bfd9a6b09020dd8077c5d6cee2a51981361cfc7a142"),
    "GameCube USA GNDE69": (
        "15ec2756a97545067fe0d0db55a297805e4bb409c9c85052a0d668d5e7b39d53",
        "4e6a6a0f34b988eba66e1fc248243add42cfde862ca32afa7971250250b7441b"),
    "PlayStation 2 USA SLUS_208.11": (
        "4de897e3d1b3ea1376a4f274c1950afdf24f8537a06ba6337465e656847ad971",
        "3de5b19cedfdad07a0533bfd9a6b09020dd8077c5d6cee2a51981361cfc7a142"),
}


def controls(name):
    return {
        "ENV": [0] * 5,
        "IMPACT": [0] * 5,
        "ROADNOISE": [0] * 6,
        "SCRAPE": [0] * 5,
        "Nitrous": [0, 22000, 4096, 0, 0],
        "SHIFTING": [1, 22000, 4096, 32768, 0, 0],
        "SKID": [32766, 32766, 32766, 680, 120, 90, 0, 0, 4096, 4096, 4096, 37, 60, 0],
        "Sparkchatter": [1, 22000, 4096, 32768, 0, 0, 0, 0],
        "TURBO": [1, 22000, 4096, 32768, 0, 0],
    }[Path(name).name.split("_")[0]]


def verify(source_path, host):
    import console_source

    def run(tool, *args):
        binary = "nfsu_" + tool + (".exe" if sys.platform == "win32" else "")
        result = subprocess.run([host / binary, *map(str, args)], capture_output=True, timeout=60)
        if result.returncode or not result.stdout or result.stderr:
            raise RuntimeError(f"{binary} {args[0]} exited {result.returncode}: {result.stderr!r}")
        return result.stdout.replace(b"\r\n", b"\n")

    source = console_source.open_source(source_path)
    with tempfile.TemporaryDirectory(prefix="verify-vehicle-") as tmp:
        root = Path(tmp) / "data"
        names = audio.convert(source, root)
        expected = _TRACES[source.edition]
        actual = {f.relative_to(root).as_posix() for f in root.rglob("*") if f.is_file()}
        if actual != set(names):
            raise RuntimeError("unexpected output set")
        # Native manifest discovery requires these directories even with zero streams.
        (root / "SpeechStreams").mkdir()
        (root / "SNDSTREAMS").mkdir()
        manifest = Path(tmp) / "manifest.txt"
        summary = run("audio_dump", root, Path(tmp) / "unused", "--manifest", manifest)
        if b"total banks=92 samples=498 streams=0 segments=0 absent_companions=0" not in summary:
            raise RuntimeError("incomplete bank scan")
        digest = hashlib.sha256()
        engines = effects = 0
        for name in names:
            path = root / name
            if path.name.startswith(("SKIDS_DRIFT", "SKID_PAV2", "WIND_")):
                # PCM covered above. The native graph limits are documented.
                continue
            if name.endswith(("_ENG_MB.abk", "_EXH_MB.abk")):
                group, upgrade = name.split("/")[1:3]
                trace = run("engine_audio_check", path, group[-1], upgrade[-1])
                if len(trace.splitlines()) != 961:
                    raise RuntimeError(f"incomplete engine trace {name}")
                engines += 1
            else:
                trace = run("effect_audio_probe", path, *controls(name))
                effects += 1
            digest.update(trace)
        pcm = hashlib.sha256(manifest.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
        if (pcm, digest.hexdigest()) != expected or (engines, effects) != (32, 55):
            raise RuntimeError(f"native trace mismatch for {source.edition}: {pcm} {digest.hexdigest()}")
        print(f"{source.edition} native manifest and traces OK. "
              f"{engines} engine/exhaust graphs, {effects} effect graphs, 5 graphs unsupported.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, action="append")
    parser.add_argument("--host", type=Path, help="directory containing the native probes")
    options = parser.parse_args()
    if bool(options.source) != bool(options.host):
        parser.error("specify both --source and --host for real media")
    tests = unittest.main(argv=[sys.argv[0]], exit=False)
    if not tests.result.wasSuccessful():
        sys.exit(1)
    for path in options.source or []:
        verify(path, options.host.resolve())
