"""Partial console exports must never be mistaken for SD releases."""
from argparse import Namespace
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import console_movies
import console_trial as trial


class Trial(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="trial-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.src = self.root/"disc"
        self.src.mkdir()
        self.args = Namespace(source=self.src, out=self.root/"output",
                              pc_tuning=False, effects=False, section=None)
        fake = Namespace(edition="GameCube USA")
        p = patch.object(trial.console_source, "open_source", return_value=fake)
        p.start()
        self.addCleanup(p.stop)

    def test_relocated_table_wrapper(self):
        import world
        for size in (1, 7, 8, 9, 511, 512):
            raw = bytes(i % 256 for i in range(size))
            encoded = trial._track_table(raw)
            self.assertEqual(encoded[:4], b"JDLZ")
            self.assertEqual(world._image(encoded), raw)
        with patch.object(world, "MAX_TABLE", 26):
            self.assertEqual(len(trial._track_table(bytes(8))), 26)
            self.assertRaises(ValueError, trial._track_table, bytes(9))
            self.assertRaises(ValueError, trial._track_table, b"")

    def test_unsupported(self):
        with patch.object(trial.console_source, "open_source", return_value=None):
            self.assertRaises(ValueError, trial.run, self.args)
        self.assertFalse(self.args.out.exists())

    def test_empty_section(self):
        for value in ("", "  "):
            self.args.section = value
            with self.assertRaisesRegex(ValueError, "nonempty"):
                trial.run(self.args)
            self.assertFalse(self.args.out.exists())

    def test_source_and_existing_destination(self):
        for dest in (self.root, self.src, self.src/"nested"/"data"):
            self.args.out = dest
            self.assertRaises(ValueError, trial.run, self.args)
        self.assertEqual(list(self.src.iterdir()), [])

    def test_rejects_partial(self):
        def fail(s, args, emit):
            emit("ok", b"ok")
            emit("../outside", b"x")
        with patch.object(trial, "_plan", fail):
            self.assertRaises(ValueError, trial.run, self.args)
        self.assertEqual(list(self.root.iterdir()), [self.src])

    def test_report(self):
        with patch.object(trial, "_plan", lambda s, a, w: w("test/test.bin", b"abc")):
            trial.run(self.args)
        rep = json.loads((self.args.out/"PROBE_ONLY.json").read_text("ascii"))
        self.assertIs(rep["playable"], False)
        self.assertEqual(rep["files"], {"test/test.bin": 3})
        self.assertIs(rep["pc_tuning"], False)

    def test_padding(self):
        unit = b"root\x02\0\0\0xx"
        trail = b"\0\0\0\0\0\x10\0\0" + bytes(4096)
        f = trial._single(lambda b: b[:4])
        self.assertEqual(f(unit+trail), unit[:4]+trail)
        self.assertEqual(f(unit), unit[:4])
        for bad in (unit+b"x", unit+trail[:-1], b"root"):
            self.assertRaises(ValueError, f, bad)

    def test_no_decoder(self):
        with patch.object(console_movies.shutil, "which", return_value=None):
            hdr = b"MPCh\0\0\0\0\0\0\1\xb3\x20\1\0\x14"
            with self.assertRaisesRegex(ValueError, "FFmpeg"):
                next(console_movies._mpeg([hdr]))


if __name__ == "__main__":
    unittest.main()
