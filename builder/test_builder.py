"""Run with py -3.12 -B builder/test_builder.py from any working directory."""
import argparse
import struct
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
import zipfile

import build
import donor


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

    def test_foreign_binary(self):
        file = self.base / "other.3dsx"
        file.write_bytes(b"3DSX" + bytes(1024 * 1024))
        with self.assertRaisesRegex(ValueError, "Wrong executable"):
            build.check_program("switch", file)


if __name__ == "__main__":
    unittest.main()
