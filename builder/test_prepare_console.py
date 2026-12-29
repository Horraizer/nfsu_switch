"""No retail files or installation required."""
from contextlib import contextmanager
from io import BytesIO
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import prepare_console as prep


class DataTests(unittest.TestCase):
    def setUp(self):
        home = tempfile.TemporaryDirectory(prefix="prepare-test-")
        self.addCleanup(home.cleanup)
        self.root = Path(home.name)
        self.src = self.root/"src"
        self.src.mkdir()
        self.out = self.root/"out"
        self.source = SimpleNamespace(edition=prep._PS2)

    def test_archive_bounded(self):
        proc = SimpleNamespace(wait=lambda: 0)

        @contextmanager
        def seven(*args):
            yield proc

        for i, data in enumerate((b"123", b"12345", b"1234")):
            path = self.root/str(i)
            with patch.object(prep.console_source, "_archive_size", return_value=4), \
                    patch.object(prep.console_source, "_seven", seven):
                proc.stdout = BytesIO(data)
                if len(data) != 4:
                    self.assertRaises(ValueError, prep._disc, self.src, path)
                else:
                    prep._disc(self.src, path)
                    self.assertEqual(path.read_bytes(), data)

    def test_partial_export_is_not_published(self):
        def damaged(source, stage, *args):
            (stage/"partial").write_bytes(b"abc")
            raise ValueError("damaged")
        with patch.object(prep.console_source, "open_source", return_value=self.source), \
                patch.object(prep, "_convert", damaged):
            with self.assertRaisesRegex(ValueError, "damaged"):
                prep.prepare(self.src, self.out)
        self.assertEqual(list(self.root.iterdir()), [self.src])

    def test_destination(self):
        for path in (self.root, self.src, self.src/"new"/"more", self.root/"x"/".."/"out"):
            with self.assertRaises(ValueError):
                prep.prepare(self.src, path)
        self.assertEqual(list(self.src.iterdir()), [])

    def test_refuse_if_destination_created_during_read(self):
        def raced(*args):
            self.out.mkdir()
            (self.out/"owned").write_bytes(b"keep")
            return {}
        with patch.object(prep.console_source, "open_source", return_value=self.source), \
                patch.object(prep, "_convert", raced):
            self.assertRaises(ValueError, prep.prepare, self.src, self.out)
        self.assertEqual((self.out/"owned").read_bytes(), b"keep")

    def test_catalog_does_not_open_car_or_movie_data(self):
        empty = prep._EMPTY_BANKS
        self.source.size = lambda name: 0 if name in empty else 4
        self.source.read = lambda name: b"" if name in empty else b"data"

        def common(source, emit, normalize, shared):
            self.assertTrue(normalize)
            for name in (*prep._COMMON[:6], *shared):
                emit(name, b"data")
        with patch.object(prep.console_source, "open_source", return_value=self.source), \
                patch.object(prep.console_trial, "common_banks", common), \
                patch.object(prep.banks, "convert", return_value=b"lang"):
            report = prep.prepare(self.src, self.out, catalog=True)
        self.assertEqual(report, json.loads((self.out/"PROBE_ONLY.json").read_text("ascii")))
        self.assertTrue(report["catalog_only"])
        self.assertFalse(report["playable"])
        self.assertIn("Movies/01_DAY.mad", report["omitted"])
        self.assertIn("Global/GLOBALB.BUN", report["files"])
        self.assertFalse((self.out/"Cars").exists())

    def test_effects_in_movie_free_preparation(self):
        import menu_audio
        import vehicle_audio
        names = prep._manifest()
        required = {"Sound/GLOBAL/FE_COMMON_MB.abk", "Sound/FE/FE_MB.abk"}
        self.assertEqual(set(menu_audio.bank_names()), required)
        self.assertTrue(required.isdisjoint(prep._expected(names, True, {})))
        self.assertTrue(required.issubset(prep._expected(names, False, {})))
        self.assertTrue(required.isdisjoint(vehicle_audio.bank_names()))
        for name in required:
            with self.assertRaisesRegex(ValueError, "Manifest"):
                prep._expected(set(names) - {name}, False, {})

    def test_duplicate_and_missing_outputs(self):
        for twice in (False, True):
            def common(source, emit, *args):
                emit("Global/GLOBALA.BUN", b"a")
                emit("Global/INGAMEB.BUN", b"z")
                if twice:
                    emit("Global/GLOBALA.BUN", b"b")
            self.source.size = lambda name: 0
            self.source.read = lambda name: b"" if name in prep._EMPTY_BANKS else b"z"
            with patch.object(prep.console_source, "open_source", return_value=self.source), \
                    patch.object(prep.console_trial, "common_banks", common), \
                    patch.object(prep.banks, "convert", return_value=b"lang"):
                with self.assertRaisesRegex(ValueError, "Unexpected file" if twice else "Missing files"):
                    prep.prepare(self.src, self.out, catalog=True)
            self.assertFalse(self.out.exists())

    def test_xbox_texture_dependency(self):
        import sys
        self.source.edition = prep._XB
        with patch.dict(sys.modules, {"numpy": None}):
            for catalog, skip in ((True, False), (False, True)):
                with self.assertRaisesRegex(ValueError, "NumPy required for Xbox textures"):
                    prep._convert(self.source, self.out, catalog, skip)
        self.assertFalse(self.out.exists())

    def test_ps2_mixed_banks_use_menu_converter_before_tuning(self):
        results = {}
        import menu_banks
        import tuning
        with patch.object(prep.banks, "convert", return_value=b"text"), \
                patch.object(menu_banks, "convert", side_effect=lambda s, n: b"art:"+n.encode()) as art, \
                patch.object(tuning, "normalize", side_effect=lambda data: b"tuned:"+data):
            prep.console_trial.common_banks(self.source, results.__setitem__, True, ())
        self.assertEqual(art.call_count, 4)
        self.assertEqual(results["Global/GLOBALB.BUN"], b"tuned:art:Global/GLOBALB.BUN")
        for name in ("Global/GLOBALA.BUN", "Global/INGAMEB.BUN", "FrontEnd/FrontB.lzc"):
            self.assertEqual(results[name], b"art:"+name.encode())
        self.assertEqual(results["Languages/LanguageTextures.bin"], b"text")

    def test_movie_mapping(self):
        names = prep._manifest()
        ps = prep._movies(prep._PS2, names)
        gc = prep._movies(prep._GC, names)
        xb = prep._movies(prep._XB, names)
        self.assertEqual(ps["Movies/04_GUM_e.mad"], "Movies/04_mpc_e.mpc")
        self.assertEqual(ps["Movies/04_GUM_s.mad"], "Movies/04_GUM_s.mpc")
        self.assertEqual(set(ps), set(xb))
        self.assertEqual(set(ps)-set(gc), set(prep._GC_MISSING))
        self.assertEqual(len(ps), len(set(ps.values())))
        self.assertRaises(ValueError, prep._movies, "unknown", names)

    def test_gui_separates_data_from_apps(self):
        import gui
        items = dict(pc=str(self.src), output=str(self.root), mw="", binary="game")
        for method in ("catalog", "prepare"):
            for tag in gui.SYSTEMS.values():
                args = gui.command(method, tag, items)
                self.assertEqual(Path(args[0]).name, "prepare_console.py")
                self.assertEqual("--catalog-only" in args, method == "catalog")
                self.assertNotIn("--binary", args)
                self.assertNotIn("--target", args)
                self.assertRaises(ValueError, gui.command, method, tag, dict(items, mw="other"))
                self.assertRaises(ValueError, gui.command, method, tag, dict(items, output=""))
        (self.root/"UG-console-data").mkdir()
        args = gui.command("prepare", "3ds", items)
        self.assertEqual(Path(args[-1]).name, "UG-console-data-2")


if __name__ == "__main__":
    unittest.main()
