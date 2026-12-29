"""Exercise GUI to CLI donor routing without game data or SDKs."""

import hashlib
import io
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

import build
import donor
import gui
import prepare_console
import targets54


SUPRA = "Cars/SUPRA/GEOMETRY.BIN"


class DonorTests(unittest.TestCase):
    def setUp(self):
        self.base = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.ug = self.base / "Underground"
        donor.store(self.ug, SUPRA, b"pc")
        self.mw = self.base / "MW PC"
        for name in donor.REQUIRED:
            donor.store(self.mw, name, b"pc")
        self.iso = self.base / "renamed disc.img"
        self.iso.write_bytes(bytes(16 * 2048) + b"\x01CD001\x01\0PLAYSTATION".ljust(40))
        self.reader = Mock()
        self.reader.identify.return_value = True
        self.reader.stage.side_effect = lambda path, root: donor.store(root, "GLOBAL/GLOBALB.BUN", b"ps2")
        self.ps2 = Mock()
        self.enterContext(patch.dict(sys.modules, {"mwps_source": self.reader, "mwps": self.ps2}))
        self.enterContext(patch.object(build, "manifest", return_value=[SUPRA]))
        self.enterContext(patch.object(build, "BANKS", {}))
        self.enterContext(patch.object(build, "say"))
        self.enterContext(patch.object(build, "run", side_effect=AssertionError("Unexpected SDK")))
        self.enterContext(patch.object(donor, "_SUPRA", {
            tag: hashlib.sha256((tag or "pc").encode("ascii")).hexdigest()
            for tag in (None, "ps", "gc", "xb")
        }))
        self.pc = self.enterContext(patch.object(donor, "create_addons"))

    def test_gui_builds_every_source_target_and_donor(self):
        program = self.base / "program"
        program.write_bytes(b"fixture")
        pairs = {(code, tag): hashlib.sha256(program.read_bytes()).hexdigest()
                 for code in targets54.EDITIONS.values() for tag in build.TARGETS}
        self.enterContext(patch.object(targets54, "VERIFIED_PAIRS", frozenset(pairs)))
        self.enterContext(patch.object(targets54, "PROGRAM_SHA256", pairs))
        self.enterContext(patch.object(build, "check_program"))
        self.enterContext(patch.object(build, "source_tree", return_value=self.base))

        def convert(path, stage, work, edition):
            self.assertEqual(path, self.ug)
            self.assertNotEqual(stage, path)
            self.assertEqual(edition, label)
            donor.store(stage, SUPRA, code.encode("ascii"))
            return [SUPRA]

        def pack(ug, staged, dest, tools):
            self.assertEqual((ug / SUPRA).read_bytes(), origin)
            self.assertEqual((staged / "GLOBAL/GLOBALB.BUN").read_bytes(), donor_id)
            self.assertEqual((staged / "speed.exe").exists(), donor_id == b"pc")
            self.assertEqual(tools, build.ROOT / "tools")
            for name in donor.PACKS:
                donor.store(dest, name, origin + donor_id)

        def check_packs(folder):
            self.assertEqual({p.name for p in folder.iterdir()}, set(donor.PACKS))
            for name in donor.PACKS:
                self.assertEqual((folder / name).read_bytes(), origin + donor_id)

        def new3ds(source, work, sd, addons, args):
            self.assertEqual(addons, work / "Addons")
            self.assertEqual(args.edition, code)
            check_packs(addons)
            return args.binary

        self.pc.side_effect = pack
        self.ps2.create_addons.side_effect = pack
        self.enterContext(patch.object(prepare_console, "convert_game", side_effect=convert))
        self.enterContext(patch.object(build, "new3ds", side_effect=new3ds))
        info = self.enterContext(patch.object(build, "console_info"))
        for label, code in [(None, None), *targets54.EDITIONS.items()]:
            info.return_value = label, label
            origin = (code or "pc").encode("ascii")
            for tag in build.TARGETS:
                for path, donor_id in ((self.mw, b"pc"), (self.iso, b"ps2")):
                    with self.subTest(edition=label, target=tag, mw=donor_id):
                        parent = self.base / (code or "pc")
                        items = dict(pc=str(self.ug), mw=str(path), binary=str(program), output=str(parent))
                        with patch.object(sys, "argv", gui.command("build", tag, items)):
                            build.main()
                        suffix = "" if path == self.mw else "-2"
                        out = parent / f"UG-{tag}-56{suffix}"
                        self.assertEqual((out / build.TARGETS[tag]).read_bytes(), b"fixture")
                        if tag == "3ds":
                            self.assertEqual(list(out.rglob("Addons")), [])
                        else:
                            check_packs(out / ("ux0/data/nfsu" if tag == "vita" else "nfsu") / "Addons")
        self.assertEqual(self.pc.call_count, 12)
        self.assertEqual(self.ps2.create_addons.call_count, 12)
        self.assertEqual(self.reader.stage.call_count, 12)
        self.assertEqual((self.ug / SUPRA).read_bytes(), b"pc")

    def test_mismatched_underground_geometry_stops_both_converters(self):
        for code in ("ps", "gc", "xb"):
            (self.ug / SUPRA).write_bytes(code.encode("ascii"))
            for kind in ("pc", "ps2"):
                with self.assertRaisesRegex(ValueError, "Supra geometry"):
                    donor.pack_addons(kind, self.ug, self.mw, self.base / "out",
                                      build.ROOT / "tools", ug_edition=None)
        self.pc.assert_not_called()
        self.ps2.create_addons.assert_not_called()

    def test_bad_disc_never_reaches_pc_archive_reader(self):
        self.reader.identify.return_value = False
        with patch.object(donor.game_archive, "stage") as archive:
            with self.assertRaisesRegex(ValueError, "SLUS_213.51"):
                donor.stage_mw(self.iso, self.base / "mw")
            archive.assert_not_called()
        self.reader.stage.assert_not_called()

    def test_empty_cli_mw_keeps_stock_data(self):
        args = ["build.py", "--target", "switch", "--pc", str(self.ug), "--mw", "", "--check"]
        with patch.object(sys, "argv", args), patch.dict(sys.modules, {"donor": None}):
            build.main()
        self.assertNotIn("BMW", build.say.call_args.args[0])

    def test_kit_dependencies_use_only_local_wheels(self):
        app = Mock(fields={"mw": Mock()}, paths={}, buttons=[])
        app.platform.get.return_value = "Nintendo Switch"
        app.fields["mw"].get.return_value = str(self.iso)
        with patch.object(build, "ROOT", self.base / "Builder"), \
                patch.object(gui.messagebox, "askyesno", return_value=True), \
                patch.object(gui.filedialog, "askdirectory", side_effect=["", str(self.base)]), \
                patch.object(gui.threading, "Thread") as thread:
            gui.Builder.start(app, "deps")
            thread.assert_not_called()
            gui.Builder.start(app, "deps")
        args, env = thread.call_args.kwargs["args"]
        self.assertEqual(env["PIP_CONFIG_FILE"], os.devnull)
        self.assertIn("--isolated", args)
        self.assertEqual(Path(args[args.index("-r") + 1]).name, "requirements.txt")
        self.assertIn("--no-index", args)
        self.assertIn("--disable-pip-version-check", args)
        self.assertEqual(args[args.index("--find-links") + 1], str(self.base))

    def test_ps2_pack_failure_cannot_publish_or_fall_back_to_pc(self):
        items = dict(pc=str(self.ug), mw=str(self.iso), binary="", output=str(self.base))

        def partial(ug, staged, dest, tools):
            donor.store(dest, donor.PACKS[0], b"partial")

        for action in ("check", "build"):
            for effect in (ValueError("bad disc"), partial):
                self.ps2.create_addons.side_effect = effect
                with patch.object(sys, "argv", gui.command(action, "switch", items)), \
                        patch.object(sys, "stderr", io.StringIO()) as err, self.assertRaises(SystemExit) as stopped:
                    build.main()
                self.assertEqual(stopped.exception.code, 1)
                self.assertIn("bad disc" if effect != partial else "three complete BMW", err.getvalue())
                self.assertFalse((self.base / "UG-switch-56").exists())
        self.pc.assert_not_called()
        for action in ("prepare", "catalog"):
            with self.assertRaisesRegex(ValueError, "only Underground"):
                gui.command(action, "switch", items)

    def test_incomplete_kit_cannot_fetch_missing_sources(self):
        root = self.base / "Builder"
        donor.store(root, "builder/platform.txt", b"switch")
        with patch.object(build, "ROOT", root), patch.dict(os.environ, DRIVE_VITA2D_SOURCE=""):
            with self.assertRaisesRegex(ValueError, "local 3ds"):
                build.source_tree("3ds", None, self.base)
            with self.assertRaisesRegex(ValueError, "DRIVE_VITA2D_SOURCE"):
                build.vita(root, self.base, 2)
        build.run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
