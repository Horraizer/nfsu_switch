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


def archive(extra=None):
    output = io.BytesIO()
    with zipfile.ZipFile(output, "w") as kit:
        kit.writestr("Builder/builder/build.py", 'RELEASE = "59"\n')
        for name in ("gui.py", "web_builder.py"):
            kit.writestr("Builder/builder/" + name, "import sys\nsys.exit(23)\n")
        for name in ("NFSU_switch.nro", "NFSU-Vita.vpk", "UGCareer50.3dsx",
                     "ps/UGCareer50.3dsx", "gc/UGCareer50.3dsx", "xb/UGCareer50.3dsx"):
            kit.writestr("Programs/" + name, "test")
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
            self.assertEqual(exit_status.exception.code, 23)
            self.assertEqual(self.download.call_count, count)
            self.assertEqual(len(list((self.base / "Updates").glob("*.zip"))), 1)
            self.assertFalse(list((self.base / "Updates").glob("kit-*")))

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
