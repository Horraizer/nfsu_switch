"""Exercise the offline console build flow without retail media, SDKs or devices."""

import argparse
from contextlib import redirect_stdout
import hashlib
import io
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import build
import console_source
import prepare_console as prep
import targets54


class KitTests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.base = Path(folder.name).resolve()
        self.original = self.base / "source"
        self.original.mkdir()
        self.out = self.base / "SD"
        self.program = self.base / "local"
        self.program.write_bytes(b"gameplay")
        self.digest = hashlib.sha256(self.program.read_bytes()).hexdigest()
        self.source = SimpleNamespace(edition=prep._GC, summary="synthetic index",
                                      size=lambda name: 0 if name in prep._EMPTY_BANKS else 64,
                                      read=lambda name: b"" if name in prep._EMPTY_BANKS else b"same")
        self.open = self.enterContext(patch.object(console_source, "open_source",
                                                   return_value=self.source))
        self.enterContext(redirect_stdout(io.StringIO()))
        self.enterContext(patch.object(build, "check_program"))
        self.enterContext(patch.object(build, "pc_files", side_effect=AssertionError("PC inputs")))
        self.enterContext(patch.object(build, "pc_root", side_effect=AssertionError("PC staging")))
        self.enterContext(patch.object(build, "run", side_effect=AssertionError("unexpected build")))
        self.enterContext(patch.object(targets54, "VERIFIED_PAIRS", frozenset()))
        self.enterContext(patch.object(targets54, "PROGRAM_SHA256", {}))

    def args(self, tag="switch", **overrides):
        args = dict(target=tag, pc=self.original, binary=self.program, output=self.out,
                    source=None, mw=None, prepared=None, reuse_grids=None, check=False, jobs=2)
        return argparse.Namespace(**{**args, **overrides})

    def enable(self, tag="switch"):
        pair = (targets54.EDITIONS[self.source.edition], tag)
        targets54.VERIFIED_PAIRS = frozenset({pair})
        targets54.PROGRAM_SHA256 = {pair: self.digest}
        return pair

    def converters(self):
        # Exercise the real manifest, emit checks, source binding and staging
        # with small in-memory substitutes for the individual data converters.
        common = (*prep._COMMON[:6], *prep._SHARED)
        cars = "Cars/SUPRA/GEOMETRY.BIN"
        tracks = "Tracks/TRACKB1001.BUN"
        movies = ("Movies/Play.mad", *prep._GC_MISSING)
        names = (*prep._COMMON, *prep._SHARED, cars, tracks, *movies, *prep._STREAMS)
        self.enterContext(patch.object(prep, "_manifest", return_value=names))
        self.enterContext(patch.object(prep.shutil, "which", return_value="ffmpeg"))
        self.enterContext(patch.object(prep.banks, "convert", return_value=b"english"))
        self.enterContext(patch.object(prep.console_trial, "common_banks",
                                       lambda s, emit, *_: [emit(n, s.read(n)) for n in common]))

        def emit_all(paths):
            def convert(src, emit):
                self.assertIs(src, self.source)
                for name in paths:
                    emit(name, src.edition.encode("ascii"))
            return convert

        def movie(src, name, path):
            self.assertIs(src, self.source)
            path.write_bytes(name.encode("ascii"))
            return 1, 2, 3, 4

        streams = SimpleNamespace(bank_names=lambda: prep._STREAMS, convert=emit_all(prep._STREAMS))
        scipy = SimpleNamespace(signal=Mock())
        self.enterContext(patch.dict(sys.modules, {
            "stream_audio": streams, "world": SimpleNamespace(_image=lambda data: data),
            "frontend_tunnel": SimpleNamespace(convert=lambda stored: b"tunnel:" + stored),
            "console_movies": SimpleNamespace(convert=movie),
            "car_set": SimpleNamespace(convert=emit_all([cars])),
            "course_set": SimpleNamespace(convert=emit_all([tracks])),
            "menu_audio": SimpleNamespace(bank_names=tuple, convert=emit_all([])),
            "vehicle_audio": SimpleNamespace(bank_names=tuple, convert=lambda s, d: ()),
            "scipy": scipy, "scipy.signal": scipy.signal, "numpy": Mock(),
        }))
        return streams

    def test_closed_without_pair_and_exact_program(self):
        for tag in build.TARGETS:
            pair = self.enable(tag)
            for record in ({}, {pair: "bad"}, {("ps", tag): self.digest}):
                with patch.object(targets54, "PROGRAM_SHA256", record):
                    with self.assertRaisesRegex(ValueError, "No verified"):
                        build.prepare(self.args(tag))
            with patch.object(targets54, "VERIFIED_PAIRS", frozenset()):
                with self.assertRaisesRegex(ValueError, "No verified"):
                    build.prepare(self.args(tag))
            targets54.PROGRAM_SHA256[pair] = "0" * 64
            with self.assertRaisesRegex(ValueError, "Wrong gameplay"):
                build.prepare(self.args(tag))
        self.assertFalse(self.out.exists())

    def test_inspection_lists_only_complete_pairs(self):
        pair = self.enable("vita")
        targets54.VERIFIED_PAIRS = frozenset((pair, ("gc", "switch")))
        targets54.PROGRAM_SHA256["gc", "3ds"] = self.digest
        with patch.object(build, "say") as say:
            build.prepare(self.args(inspect=True))
        report = say.call_args.args[0]
        self.assertIn("vita", report)
        self.assertNotIn("switch", report)
        self.assertNotIn("3ds", report)
        self.assertFalse(self.out.exists())

    def test_3ds_checkout_is_local_and_required_before_conversion(self):
        self.enable("3ds")
        checkout = self.base / "Builder"
        (checkout / "builder").mkdir(parents=True)
        (checkout / "builder/platform.txt").write_text("switch", encoding="ascii")
        with patch.object(build, "ROOT", checkout), patch.object(prep, "convert_game") as convert:
            with self.assertRaisesRegex(ValueError, "local 3DS converter"):
                build.prepare(self.args("3ds"))
            convert.assert_not_called()
        self.assertFalse(self.out.exists())

    def test_gui_uses_ffmpeg_for_console_conversion_on_any_target(self):
        import gui
        values = {"pc": "disc.iso", "output": str(self.base), "mw": "", "binary": ""}
        app = Mock(paths={"UG_FFMPEG": "D:/FFmpeg/bin"})
        app.fields = {key: Mock() for key in values}
        for name, value in values.items():
            app.fields[name].get.return_value = value
        app.buttons = []
        for label, target in gui.SYSTEMS.items():
            app.platform.get.return_value = label
            for action in ("build", "check", "prepare"):
                with patch.object(gui.threading, "Thread") as thread:
                    gui.Builder.start(app, action)
                    args, env = thread.call_args.kwargs["args"]
                    self.assertTrue(env["PATH"].startswith("D:/FFmpeg/bin"))
                    if action == "build":
                        output = Path(args[args.index("--output") + 1])
                        self.assertEqual(output.name, f"UG-{target}-56")

    def test_console_rejects_pc_inputs_and_unsafe_output(self):
        self.enable("3ds")
        for name in ("prepared", "reuse_grids"):
            with self.assertRaisesRegex(ValueError, "PC"):
                build.prepare(self.args("3ds", **{name: self.base}))
        for output in (self.original, self.original / "new", self.base):
            with self.assertRaisesRegex(ValueError, "outside|exists"):
                build.prepare(self.args("3ds", output=output))
        self.assertEqual(list(self.original.iterdir()), [])

    def test_private_stage_and_original_are_disjoint(self):
        self.converters()
        work = self.base / "work"
        work.mkdir()
        for folder in (self.original / "nested", self.out):
            with self.assertRaisesRegex(ValueError, "outside|staging"):
                prep.convert_game(self.original, folder, work, prep._GC)
            self.assertFalse(folder.exists())

    def test_late_destination_collision_keeps_other_directory(self):
        self.enable()
        streams = self.converters()
        convert = streams.convert

        def create_destination(src, emit):
            convert(src, emit)
            self.out.mkdir()
            (self.out / "owned").write_bytes(b"original")
        streams.convert = create_destination
        with self.assertRaisesRegex(ValueError, "Output changed"):
            build.prepare(self.args())
        self.assertEqual(list(self.out.iterdir()), [self.out / "owned"])
        self.assertEqual((self.out / "owned").read_bytes(), b"original")

    def test_all_pairs_from_one_edition_at_a_time(self):
        self.converters()
        checkout = self.base / "source3ds"
        for name, text in (("builder/platform.txt", "3ds"), ("sdtools/m3_files.py", "")):
            (checkout / name).parent.mkdir(parents=True)
            (checkout / name).write_text(text, encoding="ascii")

        def check_stage(root):
            self.assertFalse((root / "PROBE_ONLY.json").exists())
            front = (root / "FrontEnd/FrontB.lzc").read_bytes()
            self.assertEqual((root / "FrontEnd/Tunnel.bin").read_bytes(), b"tunnel:" + front)
            for name in (*prep._STREAMS, "Cars/SUPRA/GEOMETRY.BIN", "Tracks/TRACKB1001.BUN"):
                self.assertEqual((root / name).read_text("ascii"), self.source.edition)
            for name in prep._GC_MISSING:
                self.assertEqual((root / name).exists(), self.source.edition != prep._GC)
            if self.source.edition == prep._PS2:
                self.assertEqual((root / prep._GC_MISSING[0]).read_bytes(), b"Movies/04_mpc_e.mpc")

        def run(*cmd, **kwargs):
            if "--edition" in cmd:
                self.assertEqual(cmd[cmd.index("--edition") + 1], short)
            if "--pc" in cmd:
                check_stage(cmd[cmd.index("--pc") + 1])
            if "--pack-romfs" in cmd:
                sd = cmd[cmd.index("--output") + 1]
                for name in ("UGData/career50.romfs", "UGCareer31/roads30.bin",
                             "UGCareer31/routes30.bin", "SquareData/v2/square.bin"):
                    path = sd / "3ds" / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(b"fixture")

        for edition, short in targets54.EDITIONS.items():
            self.source.edition = edition
            for tag in build.TARGETS:
                with self.subTest(edition=short, target=tag):
                    self.enable(tag)
                    output = self.base / (short + "-" + tag)
                    args = self.args(tag, output=output, source=checkout if tag == "3ds" else None)
                    with patch.object(build, "run", side_effect=run) as runner, \
                            patch.object(build.shutil, "copytree"):
                        build.prepare(args)
                    self.assertEqual((output / build.TARGETS[tag]).read_bytes(), b"gameplay")
                    self.assertEqual(list(output.rglob("PROBE_ONLY.json")), [])
                    if tag == "3ds":
                        self.assertEqual(sum("--edition" in c.args for c in runner.call_args_list), 2)
                        self.assertFalse((output / "nfsu").exists())
                    else:
                        runner.assert_not_called()
                        check_stage(output / ("ux0/data/nfsu" if tag == "vita" else "nfsu"))

    def test_data_only_check_no_program_or_sd(self):
        self.enable()
        streams = self.converters()
        streams.convert = Mock(wraps=streams.convert)
        build.prepare(self.args(check=True, binary=None, output=None))
        streams.convert.assert_called_once()
        self.assertFalse(self.out.exists())

    def test_game_only_assets_required_and_absent_from_probe(self):
        self.enable()
        self.converters()
        self.assertNotIn("FrontEnd/Tunnel.bin", build.manifest())
        with patch.dict(sys.modules, {"frontend_tunnel": None, "stream_audio": None}):
            report = prep.prepare(self.original, self.base / "diagnostic")
            self.assertFalse(report["playable"])
            self.assertFalse((self.base / "diagnostic/FrontEnd/Tunnel.bin").exists())
            self.assertFalse(set(report["files"]) & prep._STREAMS)
            with self.assertRaisesRegex(ValueError, "frontend_tunnel"):
                build.prepare(self.args())
        with patch.object(sys.modules["frontend_tunnel"], "convert", return_value=b""):
            with self.assertRaisesRegex(ValueError, "Unexpected empty file FrontEnd/Tunnel.bin"):
                build.prepare(self.args())
        self.assertFalse(self.out.exists())

    def test_gui_3ds_program_follows_source_each_time(self):
        import gui
        root = self.base / "Builder"
        programs = self.base / "Programs"
        name = "UGCareer50.3dsx"
        programs.mkdir()
        (programs / name).write_bytes(b"PC only")
        with patch.object(build, "ROOT", root), patch.object(gui, "ROOT", root):
            (root / "builder").mkdir(parents=True)
            (root / "builder/platform.txt").write_text("3ds", encoding="ascii")
            self.assertEqual(gui.local_program("3ds"), str(programs / name))
            (programs / "ps").mkdir()
            setting = Path(gui.local_program("3ds"))
            self.assertEqual(setting, programs)
            self.assertEqual(build.local_program(root, "3ds"), programs / name)
            self.assertIsNone(build.local_program(root, "3ds", "gc"))
            for edition, short in targets54.EDITIONS.items():
                self.source.edition = edition
                pair = self.enable("3ds")
                program = programs / short / name
                program.parent.mkdir(exist_ok=True)
                program.write_bytes(short.encode("ascii"))
                targets54.PROGRAM_SHA256[pair] = hashlib.sha256(program.read_bytes()).hexdigest()
                with patch.object(prep, "convert_game", side_effect=ValueError("stop after selection")), \
                        patch.object(build, "check_program") as check:
                    with self.assertRaisesRegex(ValueError, "stop after selection"):
                        build.prepare(self.args("3ds", binary=setting))
                    check.assert_called_once_with("3ds", program, pc_input=False)
                with self.assertRaisesRegex(ValueError, "Wrong gameplay"):
                    build.prepare(self.args("3ds", binary=programs / name))
            self.assertFalse(self.out.exists())

    def test_missing_duplicate_or_wrong_stream_fails_without_publication(self):
        self.enable()
        streams = self.converters()
        name = next(iter(prep._STREAMS))
        for emit_names in ((), (name, name), ("../escape",)):
            streams.convert = lambda s, emit: [emit(n, b"data") for n in emit_names]
            with self.assertRaisesRegex(ValueError, "Missing files|Unexpected file"):
                build.prepare(self.args())
            self.assertFalse(self.out.exists())
        streams.bank_names = lambda: ()
        with self.assertRaisesRegex(ValueError, "stream bank plan"):
            build.prepare(self.args())
        self.assertEqual(set(self.base.iterdir()), {self.program, self.original})

    def test_changed_edition_or_program_never_publishes(self):
        self.enable()
        streams = self.converters()
        with patch.object(console_source, "open_source", side_effect=[
                self.source, SimpleNamespace(edition=prep._XB)]):
            with self.assertRaisesRegex(ValueError, "edition changed"):
                build.prepare(self.args())
        convert = streams.convert

        def replace_program(src, emit):
            convert(src, emit)
            self.program.write_bytes(b"different")
        streams.convert = replace_program
        with self.assertRaisesRegex(ValueError, "Wrong gameplay"):
            build.prepare(self.args())
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
