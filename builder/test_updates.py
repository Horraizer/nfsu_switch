"""Exercise release selection without a network dependency."""

import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import build
import updates


def archive(extra=None, missing=None, broken=False):
    output = io.BytesIO()
    files = {name: b"test" for name in updates.REQUIRED}
    for root, platform in updates.SOURCES.items():
        base = root + "/builder/"
        files[base + "build.py"] = b'RELEASE = "59"\n'
        files[base + "platform.txt"] = platform.encode()
        for name in updates.LAUNCH:
            files[base + name] = b"test"
        for name in ("gui.py", "web_builder.py"):
            files[base + name] = (b"raise RuntimeError()" if broken else
                                  b"import sys\nsys.exit(0)\n")
    files["Relink/Files.txt"] = "".join(
        f"{len(data)} {name}\n" for name, data in files.items()).encode()
    with zipfile.ZipFile(output, "w") as kit:
        for name, data in files.items():
            if name != missing:
                kit.writestr(name, data)
        if extra:
            kit.writestr(extra, "bad")
    return output.getvalue()


class UpdateTests(unittest.TestCase):
    def setUp(self):
        self.base = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.source = self.base / "Builder"
        (self.source / "builder").mkdir(parents=True)
        (self.source / "builder/platform.txt").write_text("switch", "ascii")
        (self.base / "Programs").mkdir()
        self.enterContext(patch.object(build, "ROOT", self.source))
        self.enterContext(patch.dict(os.environ, {"UG_UPDATED": "", "UG_BUILDER_OFFLINE": ""}))
        self.download = self.enterContext(patch("updates.urllib.request.urlopen"))
        self.data = archive()
        self.url = f"https://github.com/{updates.OWNER}/releases/download/ports-59/UG-Builder-59.zip"
        self.asset = dict(name="UG-Builder-59.zip", browser_download_url=self.url,
                          digest="sha256:" + hashlib.sha256(self.data).hexdigest(), size=len(self.data))

    def serve(self, data=None):
        index = dict(tag_name="ports-59", assets=[self.asset])
        response = io.BytesIO(self.data if data is None else data)
        response.geturl = lambda: self.url
        self.download.side_effect = [io.BytesIO(json.dumps(index).encode()), response]

    def test_version_and_cache(self):
        for count in (2, 1):
            self.serve()
            self.download.reset_mock()
            with self.assertRaises(SystemExit) as exit_status:
                updates.start(build, "web_builder.py", ["test"])
            self.assertEqual(exit_status.exception.code, 0)
            self.assertEqual(self.download.call_count, count)
            self.assertEqual(len(list((self.base / "Updates").glob("*.zip"))), 1)
            self.assertFalse(list((self.base / "Updates").glob("kit-*")))

    def test_bad_updates_fall_back_on_first_launch_and_cached_launch(self):
        for data in (archive(missing="Builder/builder/platform.txt"),
                     archive(missing="LocalSources/3ds/sdtools/prepare.py"),
                     archive(broken=True)):
            self.data = data
            self.asset.update(size=len(data), digest="sha256:" + hashlib.sha256(data).hexdigest())
            for count in (2, 1):
                self.serve()
                self.download.reset_mock()
                updates.start(build, "web_builder.py", ["test"])
                self.assertEqual(self.download.call_count, count)
                self.assertFalse(list((self.base / "Updates").glob("kit-*")))

    def test_standalone_offline_vita_never_starts_network_build(self):
        with patch.object(build, "ROOT", self.base / "dev/repo"), patch.object(build, "run") as run:
            os.environ.update(UG_BUILDER_OFFLINE="1", DRIVE_VITA2D_SOURCE="")
            with self.assertRaisesRegex(ValueError, "DRIVE_VITA2D_SOURCE"):
                build.vita(build.ROOT, self.base, 1)
            run.assert_not_called()

    def test_skip_current_and_older(self):
        for current in ("59", "60"):
            self.serve()
            self.assertIsNone(updates.latest(current))

    def test_offline_and_smoke(self):
        for option in ("--pick", "--smoke", "--offline"):
            updates.start(build, "gui.py", ["test", option])
        self.download.assert_not_called()

    def test_unavailable_or_damaged(self):
        self.download.side_effect = TimeoutError()
        updates.start(build, "gui.py", ["test"])
        for data in (b"truncated", b"x" * len(self.data)):
            self.serve(data)
            updates.start(build, "gui.py", ["test"])
        self.assertFalse(list((self.base / "Updates").glob("*.zip")))

    def test_wrong_origin(self):
        self.asset["browser_download_url"] = self.url.replace("github.com", "example.org")
        self.serve()
        with self.assertRaises(ValueError):
            updates.latest("58")

    def test_paths_and_mismatched_version(self):
        for name in ("../oops", "/oops", "a\\..\\oops", "Builder/NUL", "c:/x", "Programs/tool:bad"):
            with self.assertRaises(ValueError):
                updates.unpack(archive(name), self.base, "59")
        with self.assertRaises(ValueError):
            updates.unpack(self.data, self.base, "60")

    def test_temporary_kit_is_not_a_destination(self):
        import gui
        import web_builder
        session = web_builder.Session()
        self.addCleanup(lambda: session.scratch and session.scratch.cleanup())
        game = self.base / "game"
        game.mkdir()
        os.environ["UG_UPDATE_ROOT"] = str(self.source)
        for folder in (self.source, self.source / "builder"):
            fields = {"output": str(folder), "pc": str(game), "mw": "", "binary": ""}
            for action in ("prepare", "catalog", "build"):
                with self.assertRaisesRegex(ValueError, "temporary update"):
                    gui.command(action, "switch", fields)
            with self.assertRaisesRegex(ValueError, "temporary update"):
                build.new_destination(folder / "sd")
            session.selected = {k: {"path": str(v)} for k, v in fields.items() if v}
            with self.assertRaisesRegex(ValueError, "temporary update"):
                session.start_build("switch", True)
        self.assertEqual(build.new_destination(self.base / "sd"), (self.base / "sd").resolve())

    def test_cleanup_preserves_unexpected_results(self):
        dest = self.base / "kit-1"
        updates.unpack(self.data, dest, "59")
        result = dest / "UG-switch-59.zip"
        result.write_bytes(b"user output")
        updates.clean_session(dest, self.data)
        self.assertEqual(result.read_bytes(), b"user output")
        self.assertFalse((dest / "Builder").exists())

    def test_source_selection(self):
        work = self.base / "work"
        with patch.object(build, "fetch_current", return_value=self.source) as fetch:
            self.assertEqual(build.source_tree("switch", None, work, compile_kit=True), self.source)
            fetch.assert_called_once_with("switch", work)
            build.source_tree("switch", self.source, work, compile_kit=True)
            build.source_tree("switch", None, work, local_only=True)
            os.environ["UG_BUILDER_OFFLINE"] = "1"
            build.source_tree("switch", None, work, compile_kit=True)
            fetch.assert_called_once()

    def test_fetches_main(self):
        with patch.object(build, "run") as run, patch.object(subprocess, "check_output", return_value="abc\n"):
            build.fetch_current("3ds", self.base)
            self.assertIn("main", run.call_args.args)
            self.assertIn("https://github.com/Horraizer/nfsu_3ds.git", run.call_args.args)


if __name__ == "__main__":
    unittest.main()
