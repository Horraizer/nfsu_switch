"""Run unit tests alone, or add --host DIR and repeat --source DIR_OR_ISO.

The optional check uses nfsu_audio_dump and nfsu_effect_audio_probe without
playback or WAV export. Only the two user-supplied FE banks are converted.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock

if __package__:
    from . import console_source, menu_audio
else:
    import console_source
    import menu_audio


_COMMON = "Sound/GLOBAL/FE_COMMON_MB.abk"
_FE = "Sound/FE/FE_MB.abk"
# Native decoded manifest SHA-256, common slot count, cue rate, and the 48 kHz
# output lengths of up/down/select/back/left/right/dialog/countdown/go.
_PINS = {
    "Original Xbox 45410047": (
        "557d102decadd000412a12f2aff366bb2b30486db737f15aba735e34a8e64354", 12, 48000,
        (16063, 17448, 18016, 17788, 16976, 16976, 24541, 12704, 13217)),
    "GameCube USA GNDE69": (
        "f58fbf517a1eb42a3243184db2eeb64b64db950923476f78bbdaafac91a37e82", 12, 32028,
        (16063, 17448, 18016, 17788, 16976, 16976, 24540, 12703, 13217)),
    "PlayStation 2 USA SLUS_208.11": (
        "031c44a5f5e60915dd725e76ee6db4edb519d0a7bb2dbb4593e713f28e2ce074", 18, 32000,
        (16171, 17557, 18103, 17893, 17095, 17095, 24655, 12811, 13315)),
}


class InputTests(unittest.TestCase):
    def setUp(self):
        self.source = Mock(edition="Original Xbox 45410047")
        self.emit = Mock()

    def test_exact_names(self):
        self.assertEqual(menu_audio.bank_names(), (_COMMON, _FE))

    def test_unsupported(self):
        self.source.edition = "unknown"
        with self.assertRaisesRegex(ValueError, "edition"):
            menu_audio.convert(self.source, self.emit)
        self.source.size.assert_not_called()
        self.emit.assert_not_called()

    def test_missing(self):
        self.source.size.side_effect = KeyError(_COMMON)
        with self.assertRaisesRegex(ValueError, "Missing"):
            menu_audio.convert(self.source, self.emit)
        self.emit.assert_not_called()

    def test_wrong_size(self):
        self.source.size.return_value = 1 << 30
        with self.assertRaisesRegex(ValueError, "size"):
            menu_audio.convert(self.source, self.emit)
        self.source.read.assert_not_called()
        self.emit.assert_not_called()

    def test_truncated_or_unrecognized(self):
        self.source.size.return_value = 129088
        for length in (129087, 129088):
            self.source.read.return_value = bytes(length)
            with self.assertRaisesRegex(ValueError, "identity"):
                menu_audio.convert(self.source, self.emit)
        self.emit.assert_not_called()


def _layout(data, native):
    """Compare all module identities, shared tables, PT slots and loop bounds."""
    order = ">" if not native and data[8] == 4 else "<"

    def word(offset, width="I"):
        return struct.unpack_from(order + width, data, offset)[0]

    modules = []
    tables = {}
    module = word(28)
    for i in range(word(10, "H")):
        label = word(word(56) + 8 + 12 * i)
        name = data[label+4:data.index(0, label+4)]
        players = []
        for j in range(data[module+36]):
            player = word(module+60+4*j)
            table = word(word(module+44) + player + 4)
            players.append((player, table))
            entries = []
            for k in range(word(table)):
                pos = table + 4 + 12 * k
                entries.append((data[pos:pos+4], word(pos+4), word(pos+8)))
            tables[table] = entries
        modules.append((word(module), word(label, "H"), word(label+2, "H"), name, players))
        module += 60 + 4 * (data[module+36] + data[module+39])
    base = word(32)
    slots, aliases = {}, {}
    for index in range(word(base+6, "H")):
        pos = base + 20 + 4 * index
        if not word(pos):
            continue
        pos += word(pos) + 4
        tags = {}
        while data[pos] != 255:
            tag = data[pos]
            pos += 1
            if tag in (252, 253):
                continue
            size = data[pos]
            pos += 1
            tags[tag] = int.from_bytes(data[pos:pos+size], "big")
            pos += size
        alias = aliases.setdefault(tags[0x88], index)
        slots[index] = (tags[0x85], tags[0x84], tags.get(0x86), tags.get(0x87),
                        tags[6], tags[0x13], alias)
    return (data[8], word(16), modules, tables, slots)


def _run(host, tool, *args):
    binary = host / ("nfsu_" + tool + (".exe" if sys.platform == "win32" else ""))
    result = subprocess.run([binary, *map(str, args)], capture_output=True, timeout=60)
    if result.returncode or not result.stdout or result.stderr:
        raise RuntimeError(f"{binary} {args[0]} exited {result.returncode}: {result.stderr!r}")
    return result.stdout.replace(b"\r\n", b"\n")


def verify(path, host):
    check = unittest.TestCase()
    source = console_source.open_source(path)
    manifest_hash, common_count, rate, lengths = _PINS[source.edition]
    originals = {name: source.read(name) for name in (_COMMON, _FE)}
    # A damaged second bank must not publish the already verified first one.
    for name, raw in originals.items():
        changed = bytes([raw[0] ^ 1]) + raw[1:]
        bad = Mock(edition=source.edition)
        bad.size.side_effect = source.size
        bad.read.side_effect = {**originals, name: changed}.__getitem__
        emit = Mock()
        with check.assertRaisesRegex(ValueError, "identity"):
            menu_audio.convert(bad, emit)
        emit.assert_not_called()

    with tempfile.TemporaryDirectory(prefix="menu-audio-") as tmp:
        root = Path(tmp) / "data"
        slots = {}

        def write(name, data):
            check.assertIsInstance(data, bytes)
            check.assertIn(name, originals)
            layout = _layout(data, True)
            check.assertEqual(layout, _layout(originals[name], False))
            slots[name] = layout[-1]
            dest = root / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            with dest.open("xb") as output:
                output.write(data)

        menu_audio.convert(source, write)
        check.assertEqual(set(slots), {_COMMON, _FE})
        if common_count == 18:
            check.assertEqual(slots[_COMMON][5], slots[_COMMON][18])
        # The host scanner expects both stream directories even with zero streams.
        for folder in ("SNDSTREAMS", "SpeechStreams"):
            (root / folder).mkdir()
        manifest = Path(tmp) / "manifest.txt"
        report = _run(host, "audio_dump", root, Path(tmp) / "unused", "--manifest", manifest)
        check.assertIn(f"{_FE} modules=3 entries=78 samples=53".encode(), report)
        check.assertIn(f"{_COMMON} modules=1 entries={common_count} samples={common_count}".encode(), report)
        check.assertEqual(hashlib.sha256(manifest.read_bytes().replace(b"\r\n", b"\n")).hexdigest(),
                          manifest_hash)

        # The first FE player routes entries 45 and 46 to the two samples
        # bound directly by RaceAudioService. The common graph has three voices.
        for name, entries in ((_COMMON, range(common_count)), (_FE, (45, 46))):
            for entry in entries:
                trace = _run(host, "effect_audio_probe", root / name, entry, 22000, 4096, 32768)
                voices = trace.splitlines()[0].split()[1:]
                voice = voices[1 if name == _COMMON else 0]
                sample, state = map(int, voice.split(b",")[:2])
                check.assertEqual((sample, state), (entry+1 if name == _COMMON else entry-20, 1))

        timings = []
        for name, indices in ((_COMMON, (1, 2, 5, 6, 3, 4, 11)), (_FE, (25, 26))):
            for index in indices:
                frames, sample_rate, start, end = slots[name][index][:4]
                check.assertEqual((sample_rate, start, end), (rate, None, None))
                check.assertTrue(0 < frames <= 48000)
                # Mixer::render advances a truncated Q32 step at unity pitch.
                step = (sample_rate << 32) // 48000
                timings.append(((frames << 32) + step - 1) // step)
        check.assertEqual(tuple(timings), lengths)
        print(f"{source.edition} native manifest OK, {common_count} menu slots and "
              f"race samples 25/26 verified. Cue frames at 48 kHz {timings}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path)
    parser.add_argument("--source", type=Path, action="append")
    options = parser.parse_args()
    if bool(options.source) != bool(options.host):
        parser.error("specify both --source and --host for real media")
    tests = unittest.main(argv=[sys.argv[0]], exit=False)
    if not tests.result.wasSuccessful():
        sys.exit(1)
    for path in options.source or []:
        verify(path, options.host.resolve())
