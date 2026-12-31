"""Run with py -3.12 -B builder/test_builder.py from any working directory."""
import argparse
import hashlib
import io
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch
import zipfile
import zlib

import build
import donor
import game_archive


class BuilderTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)

    def test_zip_only_stages_game_inputs(self):
        archive = self.base / "MW copy.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for name in donor.REQUIRED:
                z.writestr("PC copy/" + name.lower(), b"fixture")
            z.writestr("../unexpected", b"private")
            z.writestr("PC copy/Profile/save", b"save")
        donor.stage_mw(archive, self.base / "donor")
        self.assertEqual(sorted(p.relative_to(self.base / "donor").as_posix()
                                for p in (self.base / "donor").rglob("*") if p.is_file()),
                         sorted(donor.REQUIRED))
        self.assertFalse((self.base / "unexpected").exists())

    def test_one_root(self):
        with self.assertRaisesRegex(ValueError, "Multiple"):
            donor.select_members([p + member for p in ("A/", "B/") for member in donor.REQUIRED])
        with self.assertRaisesRegex(ValueError, "Multiple"):
            donor.select_members([*donor.REQUIRED, "SPEED.EXE"])
        with self.assertRaisesRegex(ValueError, "Missing"):
            donor.select_members(["../" + item for item in donor.REQUIRED])

    def test_ps2_disc(self):
        with self.assertRaisesRegex(ValueError, "PlayStation 2"):
            donor.select_members(["SYSTEM.CNF", "NFS/ZDIR.BIN"])

    def test_incomplete(self):
        with self.assertRaisesRegex(ValueError, "Missing"):
            build.pc_files(self.base)
        with self.assertRaisesRegex(ValueError, "Missing"):
            donor.select_members(donor.REQUIRED[:-1])

    def test_existing_output_and_originals_protected(self):
        for item in ("pc", "mw", "old"):
            (self.base / item).mkdir()
        for output in ("old", "pc/fresh", "mw/fresh"):
            args = argparse.Namespace(pc=self.base / "pc", mw=self.base / "mw",
                                      target="switch", check=False, binary=None,
                                      source=None, prepared=None, reuse_grids=None, output=self.base / output)
            with self.assertRaisesRegex(ValueError, "Destination exists|outside"):
                build.prepare(args)
        self.assertFalse((self.base / "pc/fresh").exists())
        self.assertEqual(list((self.base / "old").iterdir()), [])

    def test_layout_and_manifest(self):
        self.assertEqual(build.TARGETS["switch"], "switch/nfsu-switch/NFSU_switch.nro")
        names = (build.HERE / "assets.txt").read_text("ascii").splitlines()
        self.assertTrue({"Global/GLOBALA.BUN", "Global/GLOBALB.BUN", "Languages/English.bin", "Cars/SUPRA/GEOMETRY.BIN"} <= set(names))
        self.assertEqual(len(names), len(set(name.lower() for name in names)))
        allowed = set("Cars FrontEnd Global Languages Movies SNDSTREAMS Sound SpeechStreams Tracks fx".split())
        for name in names:
            self.assertIn(name.split("/")[0], allowed)
            self.assertNotIn("..", name)
            self.assertNotIn(Path(name).suffix.lower(), {".exe", ".bak", ".bacc", ".dll", ".asi", ".sav"})

    def test_truncated_switch_program(self):
        path = self.base / "NFSU_switch.nro"
        size = 0x110000
        raw = bytearray(size + 56 + 32 + 16384 + 8192)
        raw[16:20] = b"NRO0"
        struct.pack_into("<I", raw, 24, size)
        struct.pack_into("<6I", raw, 32, 0, 0x100000, 0x100000, 32768, 0x108000, 32768)
        struct.pack_into("<4sI6Q", raw, size, b"ASET", 0, 56, 32, 88, 16384, 16472, 8192)
        raw[128:144] = b"nfsu_switch_race"
        raw[200:214] = b"Go Underground"
        path.write_bytes(raw)
        build.check_program("switch", path)
        for end in (size - 1, size + 55, len(raw) - 4096):
            path.write_bytes(raw[:end])
            with self.assertRaisesRegex(ValueError, "Truncated"):
                build.check_program("switch", path)
        struct.pack_into("<I", raw, 40, size + 1)
        path.write_bytes(raw)
        with self.assertRaisesRegex(ValueError, "segment"):
            build.check_program("switch", path)

    def test_reports_survive_only_as_diagnostics(self):
        self.assertIsNone(build.save_reports(self.base / "missing", self.base))
        with TemporaryDirectory(dir=self.base) as temp:
            stage = Path(temp)
            (stage / "pack").mkdir()
            (stage / "manifest.json").write_bytes(b"{}")
            (stage / "pack/cars.log").write_bytes(b"failure")
            (stage / "pack/user.bin").write_bytes(b"private")
            (stage / "game.bin").write_bytes(b"private")
            saved = build.save_reports(stage, self.base)
            self.assertNotEqual(saved, build.save_reports(stage, self.base))
        self.assertEqual(sorted(p.name for p in saved.iterdir()), ["cars.log", "manifest.json"])
        self.assertEqual((saved / "cars.log").read_bytes(), b"failure")

    def test_gui_program_defaults(self):
        import gui
        root = self.base.resolve() / "Builder"
        programs = root.parent / "Programs"
        binary = Mock()
        app = Mock(binary_target=None, fields={"binary": binary})
        with patch.object(gui, "ROOT", root):
            for label, name in (("Nintendo Switch", "NFSU_switch.nro"),
                                ("PS Vita", "NFSU-Vita.vpk"),
                                ("New Nintendo 3DS", "UGCareer50.3dsx")):
                app.platform.get.return_value = label
                with patch.object(Path, "is_file", autospec=True, return_value=True) as exists:
                    gui.Builder.hint(app)
                    exists.assert_called_once_with(programs / name)
                binary.set.assert_called_once_with(str(programs / name))
                binary.set.reset_mock()
                # Reselecting the same platform must preserve a manual path or an empty field.
                gui.Builder.hint(app, object())
                binary.set.assert_not_called()
            app.platform.get.return_value = "Nintendo Switch"
            gui.Builder.hint(app, object())
            binary.set.assert_called_once_with("")

    def test_foreign_binary(self):
        file = self.base / "other.3dsx"
        file.write_bytes(b"3DSX" + bytes(1024 * 1024))
        with self.assertRaisesRegex(ValueError, "Wrong executable"):
            build.check_program("switch", file)


class ImportTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name).resolve()
        self.pc = self.base / "Parent/PC game"
        self.files = {"Global/GLOBALA.BUN": b"ref", "FrontEnd/FRONTA.BUN": b"",
                      "Cars/SUPRA/GEOMETRY.BIN": b"model"}
        for name, data in self.files.items():
            path = self.pc / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.enterContext(patch.object(build, "manifest", return_value=list(self.files)))
        self.enterContext(patch.object(build, "BANKS", {"Global/GLOBALA.BUN": hashlib.sha256(b"ref").hexdigest()}))
        self.enterContext(patch.object(build, "say"))
        self.program = self.base / "app"
        self.program.write_bytes(b"program")

    def args(self, target="switch", check=False):
        return argparse.Namespace(pc=self.pc, mw=None, target=target, check=check, binary=self.program,
                                  source=None, prepared=None, reuse_grids=None, output=None if check else
                                  self.base / target, jobs=2)

    def test_no_donor_check_all_targets(self):
        with patch.dict(sys.modules, {"donor": None, "unicorn": None}), patch.object(build, "run") as run:
            for tag in build.TARGETS:
                build.prepare(self.args(tag, check=True))
                self.assertNotIn("BMW", build.say.call_args.args[0])
            run.assert_not_called()

    def program_3ds(self, label):
        raw = bytearray(1024 * 1024)
        raw[:4] = b"3DSX"
        struct.pack_into("<III", raw, 32, 64, 0x36C0, 0)
        raw[64:68] = b"SMDH"
        raw.extend(b"career50.romfs routes30.bin ug-launch.log " + label.encode("ascii"))
        return bytes(raw)

    def test_pc_refuses_console_3ds_by_content_before_conversion(self):
        import gui
        import targets54
        programs = self.base / "Programs"
        pins = {}
        with patch.object(targets54, "PROGRAM_SHA256", pins), patch.object(build, "source_tree") as checkout:
            for code in ("ps", "gc", "xb"):
                binary = programs / code / "UGCareer50.3dsx"
                binary.parent.mkdir(parents=True)
                data = self.program_3ds(code)
                binary.write_bytes(data)
                pins[code, "3ds"] = hashlib.sha256(data).hexdigest()
                renamed = self.base / "renamed.bin"
                renamed.write_bytes(data)
                for path in (binary, renamed):
                    for prepared in (None, self.base / "prior"):
                        with self.subTest(edition=code, file=path.name, prepared=bool(prepared)):
                            args = self.args("3ds")
                            args.binary, args.prepared = path, prepared
                            with self.assertRaisesRegex(ValueError, "requires console data"):
                                build.prepare(args)
                            self.assertFalse(args.output.exists())
                # A manually selected file persists when the source changes in the GUI.
                items = dict(pc=str(self.pc), mw="", output=str(self.base), binary=str(binary))
                with patch.object(sys, "argv", gui.command("build", "3ds", items)), \
                        patch.object(sys, "stderr", io.StringIO()) as err:
                    with self.assertRaises(SystemExit) as stopped:
                        build.main()
                    self.assertEqual(stopped.exception.code, 1)
                    self.assertIn("requires console data", err.getvalue())
            checkout.assert_not_called()

    def test_pc_refuses_retired_3ds_after_program_refresh(self):
        import targets54
        self.assertGreaterEqual(len(build.LEGACY_CONSOLE_3DS_SHA256), 9)
        self.assertTrue(build.LEGACY_CONSOLE_3DS_SHA256.isdisjoint(targets54.PROGRAM_SHA256.values()))
        self.program.write_bytes(self.program_3ds("renamed"))
        with patch.object(targets54, "PROGRAM_SHA256", {}), patch.object(build, "source_tree") as checkout:
            for digest in build.LEGACY_CONSOLE_3DS_SHA256:
                with self.subTest(digest=digest), patch.object(build.hashlib, "sha256") as sha:
                    self.assertRegex(digest, "^[0-9a-f]{64}$")
                    sha.return_value.hexdigest.return_value = digest
                    args = self.args("3ds")
                    args.prepared = self.base / "prior"
                    with self.assertRaisesRegex(ValueError, "requires console data"):
                        build.prepare(args)
                    self.assertFalse(args.output.exists())
            checkout.assert_not_called()
            build.check_program("3ds", self.program, pc_input=True)

    def test_pc_3ds_auto_custom_and_staged_check(self):
        import targets54
        programs = self.base / "Programs"
        programs.mkdir()
        standard = programs / "UGCareer50.3dsx"
        standard.write_bytes(self.program_3ds("pc"))
        self.program.write_bytes(self.program_3ds("custom"))
        console = self.program_3ds("gc")
        pins = {("gc", "3ds"): hashlib.sha256(console).hexdigest()}
        self.enterContext(patch.object(targets54, "PC_3DS_SHA256", hashlib.sha256(standard.read_bytes()).hexdigest()))
        with patch.object(build, "ROOT", self.base / "Builder"), \
                patch.object(targets54, "PROGRAM_SHA256", pins), \
                patch.object(build, "source_tree"), patch.object(build, "new3ds") as stage:
            for choice, expected in ((programs, standard), (self.program, self.program)):
                args = self.args("3ds")
                args.binary, args.output = choice, self.base / ("SD-" + choice.name)
                stage.side_effect = lambda *cmd: cmd[-1].binary
                build.prepare(args)
                self.assertEqual((args.output / build.TARGETS["3ds"]).read_bytes(), expected.read_bytes())

            args = self.args("3ds")
            args.binary = programs
            standard.write_bytes(self.program.read_bytes())
            with self.assertRaisesRegex(ValueError, "Wrong gameplay program"):
                build.prepare(args)
            self.assertFalse(args.output.exists())

            # The selected program can change during a long conversion.
            def swap(*cmd):
                self.program.write_bytes(console)
                return self.program
            stage.side_effect = swap
            args = self.args("3ds")
            with self.assertRaisesRegex(ValueError, "requires console data"):
                build.prepare(args)
            self.assertFalse(args.output.exists())

    def test_pc_3ds_incomplete_kit_does_not_start_an_sdk_build(self):
        programs = self.base / "Programs"
        (programs / "gc").mkdir(parents=True)
        args = self.args("3ds")
        args.binary = programs
        with patch.object(build, "ROOT", self.base / "LocalSources/3ds"), \
                patch.object(build, "source_tree") as checkout:
            with self.assertRaisesRegex(ValueError, "Missing the PC program"):
                build.prepare(args)
            checkout.assert_not_called()
        self.assertFalse(args.output.exists())

    def test_empty_data_rejected_before_check_or_publication(self):
        self.assertEqual(len(build.EMPTY_OK), 19)
        blank = "Cars/SUPRA/GEOMETRY.BIN"
        (self.pc / blank).write_bytes(b"")
        archive = self.base / "blank.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for name in self.files:
                z.write(self.pc / name, name)
        with patch.object(build, "check_program"):
            for pc in (self.pc, archive):
                for check in (True, False):
                    args = self.args(check=check)
                    args.pc = pc
                    with self.assertRaisesRegex(ValueError, "empty Underground file: " + blank):
                        build.prepare(args)
                    self.assertFalse((self.base / "switch").exists())

    def test_folder_and_zip_without_addons(self):
        source = self.base / "UG.zip"
        with zipfile.ZipFile(source, "w") as z:
            for name, data in self.files.items():
                z.writestr("Wrapper/PC/" + name.lower(), data)
            for extra in ("../escape", "speed.exe", "Addons/M3GTR.bin", "Profiles/save"):
                z.writestr("Wrapper/PC/" + extra, b"ignore")
        with patch.dict(sys.modules, {"donor": None}), patch.object(build, "check_program"):
            for tag, pc, folder in (("switch", self.pc.parent, "nfsu"), ("vita", source, "ux0/data/nfsu")):
                args = self.args(tag)
                args.pc = pc
                build.prepare(args)
                files = {p.relative_to(args.output).as_posix(): p.read_bytes()
                         for p in args.output.rglob("*") if p.is_file()}
                expected = {folder + "/" + name: data for name, data in self.files.items()}
                expected[build.TARGETS[tag]] = b"program"
                self.assertEqual(files, expected)

    def test_mw_is_validated_when_provided(self):
        for tag in build.TARGETS:
            args = self.args(tag, check=True)
            args.mw = self.base / "missing"
            with self.assertRaisesRegex(ValueError, "Most Wanted"):
                build.prepare(args)
            args.mw = self.pc
            with self.assertRaisesRegex(ValueError, "Most Wanted"):
                build.prepare(args)
            def packs(ug, staged, dest, tools):
                for name in donor.PACKS:
                    donor.store(dest, name, b"fixture")

            with patch.object(donor, "_SUPRA", {None: hashlib.sha256(b"model").hexdigest()}), \
                    patch.object(donor, "stage_mw", return_value="pc"), \
                    patch.object(donor, "create_addons", side_effect=packs) as convert:
                build.prepare(args)
                convert.assert_called_once()
                self.assertIn("BMW", build.say.call_args.args[0])

    def test_3ds_addons_only_when_selected(self):
        args = self.args("3ds")
        args.binary = None
        args.prepared = self.base / "prepared"
        (self.base / "sdtools").mkdir()
        (self.base / "sdtools/m3_files.py").touch()
        sd = self.base / "sd"
        for name in ("3ds/UGData/career50.romfs", "3ds/UGCareer31/roads30.bin", "3ds/SquareData/v2/square.bin"):
            path = sd / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(b"x")
        for addon in (None, self.base / "Addons"):
            with patch.object(build, "run") as run:
                build.new3ds(self.base, self.base, sd, addon, args)
                prep, pack, compile_game = run.call_args_list
                self.assertEqual("--addons" in prep.args, addon is not None)
                if addon:
                    self.assertEqual(prep.args[prep.args.index("--addons") + 1], addon)
                self.assertEqual(pack.args[3:], ("--pack-romfs", self.base / "stage/romfs", "--output", sd))
                self.assertEqual(compile_game.args[3:], ("--pc", self.pc, "--output", self.base / "bin", "--jobs", 2))

    def test_offline_source_priority(self):
        def checkout(name, tag):
            root = self.base / name
            (root / "builder").mkdir(parents=True)
            (root / "builder/platform.txt").write_text(tag, encoding="ascii")
            return root
        local = checkout("Switch", "switch")
        checkout("LocalSources/switch", "switch")
        adjacent = checkout("LocalSources/3ds", "3ds")
        explicit = checkout("updated", "3ds")
        checkout("LocalSources/vita", "3ds")
        work = self.base / "temp"
        with patch.object(build, "ROOT", local), patch.object(build, "run") as run:
            self.assertEqual(build.source_tree("switch", None, work), local)
            self.assertEqual(build.source_tree("3ds", None, work), adjacent)
            self.assertEqual(build.source_tree("3ds", explicit, work), explicit)
            with self.assertRaisesRegex(ValueError, "Wrong platform"):
                build.source_tree("vita", None, work)
            run.assert_not_called()

    def test_3ds_outdated_source(self):
        args = self.args("3ds")
        with patch.object(build, "run") as run:
            with self.assertRaisesRegex(ValueError, "Update.*sdtools/m3_files.py.*--source"):
                build.new3ds(self.base, self.base, self.base / "sd", None, args)
            run.assert_not_called()

    def test_single_complete_archive_root(self):
        names = list(self.files)
        for bad in ([*names, names[0].lower()], [*names, *("two/" + n for n in names)],
                    ["../" + n for n in names], ["X:/" + n for n in names], names[:-1]):
            with self.assertRaises(ValueError):
                game_archive.select_members(bad, names, "Underground")
        archive = self.base / "bad.zip"
        with zipfile.ZipFile(archive, "w") as z:
            for name in names:
                z.writestr(name, b"wrong")
        with self.assertRaisesRegex(ValueError, "Expected the original"):
            build.pc_files(build.pc_root(archive, self.base / "staged"))
        with self.assertRaisesRegex(ValueError, "Invalid"):
            game_archive.stage(archive, self.base / "small", names, "Underground", 1)

    def test_gui_commands(self):
        import gui
        items = dict(pc="D:/Inputs/UG.iso", output="", mw="", binary="")
        for tag in build.TARGETS:
            self.assertEqual(gui.command("inspect", tag, items)[1:], ["--inspect", items["pc"]])
            self.assertNotIn("--binary", gui.command("build", tag, items))
            program = str(self.base / Path(build.TARGETS[tag]).name)
            self.assertEqual(gui.command("build", tag, dict(items, binary=program))[-2:],
                             ["--binary", program])
            for action in ("check", "build"):
                self.assertNotIn("--mw", gui.command(action, tag, items))
                self.assertIn("--mw", gui.command(action, tag, dict(items, mw="D:/MW")))

    def test_7z_and_iso_streams(self):
        self.enterContext(patch.object(shutil, "which", return_value=sys.executable))
        listing = self.enterContext(patch.object(subprocess, "check_output"))
        popen = self.enterContext(patch.object(subprocess, "Popen"))
        proc = popen.return_value.__enter__.return_value
        proc.wait.return_value = 0
        for ext in ("7z", "iso"):
            paths = {"PC/" + name: data for name, data in reversed(self.files.items())}
            paths["PC/speed.exe"] = b"ignore"
            listing.return_value = "".join(
                f"Path = {name}\nSize = {len(data)}\n" +
                (f"CRC = {zlib.crc32(data):08X}\n" if ext == "7z" else "") + "\n"
                for name, data in paths.items()).encode("ascii")
            def stream(cmd, **kwargs):
                self.assertIn("-so", cmd)
                self.assertIn("-spd", cmd)
                self.assertNotIn("PC/speed.exe", cmd)
                requested = cmd[cmd.index("--") + 2:]
                self.assertEqual(len(requested), len(self.files) if ext == "7z" else 1)
                proc.stdout = io.BytesIO(b"".join(paths[key] for key in requested))
                return popen.return_value
            popen.side_effect = stream
            dest = self.base / ext
            game_archive.stage(self.base / ("game." + ext), dest, list(self.files), "UG", 128)
            self.assertEqual({name: (dest / name).read_bytes() for name in self.files}, self.files)
        with self.assertRaisesRegex(ValueError, "CRC"):
            game_archive.copy_member(io.BytesIO(b"bad"), self.base / "corrupt", 3, 0)

    def test_optional_console_module_cli(self):
        for name in ("build.py", "game_archive.py"):
            shutil.copyfile(build.HERE / name, self.base / name)
        (self.base / "console_source.py").write_text(
            "def inspect(path):\n"
            "    assert path.is_absolute() and path.is_file()\n"
            "    return 'Recognized console source. Use PC data for conversion.'\n", encoding="ascii")
        def cli(*args):
            return subprocess.run([sys.executable, "-S", "-B", "build.py", *args],
                                  cwd=self.base, capture_output=True, text=True)
        for args in (("--inspect", "app"), ("--pc", "app", "--inspect")):
            proc = cli(*args)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("Recognized console", proc.stdout)
        for action in ([], ["--check"]):
            proc = cli("--pc", "app", "--target", "vita", "--output", "missing", *action)
            self.assertEqual(proc.returncode, 1)
            self.assertIn("Recognized console", proc.stderr)
            self.assertIn("cannot be converted", proc.stderr)
            self.assertFalse((self.base / "missing").exists())

    def test_failed_inspection_never_reports_success(self):
        for name in ("build.py", "game_archive.py", "assets.txt"):
            shutil.copyfile(build.HERE / name, self.base / name)
        for paired in (False, True):
            if paired:
                (self.base / "console_source.py").write_text(
                    "def inspect(path):\n"
                    "    if path.is_file(): return 'Cannot index console source. Truncated.'\n",
                    encoding="ascii")
            for name in ("broken.iso", "broken.7z", "Parent"):
                if name != "Parent":
                    (self.base / name).write_bytes(b"truncated")
                proc = subprocess.run([sys.executable, "-S", "-B", "build.py", "--inspect", name],
                                      cwd=self.base, capture_output=True, text=True)
                self.assertEqual(proc.returncode, 1, (paired, name, proc.stdout, proc.stderr))
                if name == "Parent":
                    self.assertIn("Missing", proc.stderr)
                elif paired:
                    self.assertIn("Cannot index console source.", proc.stderr)


if __name__ == "__main__":
    unittest.main()
