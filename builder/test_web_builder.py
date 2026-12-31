"""Offline UI integration tests. Do not open a desktop or a browser."""
import http.client
import io
import json
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import zipfile

import web_builder as web


class LocalBuilderTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name).resolve()
        self.session = web.Session()
        self.addCleanup(lambda: self.session.scratch and self.session.scratch.cleanup())

    def test_platforms(self):
        with patch.object(web, "KIT", self.base):
            for target in web.build.TARGETS:
                with self.assertRaisesRegex(ValueError, "UG-Builder-57.zip"):
                    web.command(target, "game", None, "sd")
            programs = self.base / "Programs"
            programs.mkdir()
            for name in web.build.TARGETS.values():
                (programs / Path(name).name).touch()
            with self.assertRaisesRegex(ValueError, "converters"):
                web.command("3ds", "game", None, "sd")
            file = self.base / "LocalSources/3ds/sdtools/prepare.py"
            file.parent.mkdir(parents=True)
            file.touch()
            for target in ("3ds", "switch", "vita"):
                for mw in (None, "Most Wanted.iso", "installed"):
                    args = web.command(target, "game", mw, "sd")
                    binary = Path(args[args.index("--binary")+1])
                    expected = self.base / "Programs"
                    if target != "3ds":
                        expected /= Path(web.build.TARGETS[target]).name
                    self.assertEqual(binary, expected)
                    self.assertEqual("--source" in args, target == "3ds")
                    self.assertEqual("--mw" in args, bool(mw))
                    if mw:
                        self.assertEqual(args[args.index("--mw")+1], mw)
            with self.assertRaises(ValueError):
                web.command("invalid", "game", None, "sd")

    def test_portable_kit_launchers_find_same_programs_and_sources(self):
        import gui
        roots = {"switch": self.base / "Builder",
                 "vita": self.base / "LocalSources/vita",
                 "3ds": self.base / "LocalSources/3ds"}
        for tag, root in roots.items():
            (root / "builder").mkdir(parents=True)
            (root / "builder/platform.txt").write_text(tag, encoding="ascii")
        prepare = roots["3ds"] / "sdtools/prepare.py"
        prepare.parent.mkdir()
        prepare.touch()
        programs = self.base / "Programs"
        (programs / "gc").mkdir(parents=True)
        for name in web.build.TARGETS.values():
            (programs / Path(name).name).touch()
        for platform, root in roots.items():
            kit = web.build.kit_root(root)
            self.assertEqual(kit, self.base)
            with patch.object(web, "KIT", kit), patch.object(web, "PLATFORM", platform), \
                    patch.object(web, "HERE", root / "builder"), patch.object(gui, "ROOT", root), \
                    patch.object(web.build, "ROOT", root), patch.object(web.build, "run") as run:
                self.assertTrue(web.build.offline_kit())
                session = web.Session()
                self.assertEqual(session.status()["target"], platform)
                session.selected = {"pc": {"path": str(programs)},
                                    "output": {"path": str(roots["switch"])}}
                with self.assertRaisesRegex(ValueError, "separate from the builder"):
                    session.start_build("switch", False)
                for target in roots:
                    args = web.command(target, "game", None, "sd")
                    self.assertEqual(args[args.index("--binary") + 1], gui.local_program(target))
                    if target == "3ds":
                        self.assertEqual(Path(args[args.index("--source") + 1]), roots[target])
                    self.assertEqual(web.build.source_tree(target, None, self.base), roots[target])
                run.assert_not_called()

    def test_exclusive_paths(self):
        folder = self.base / "game"
        folder.mkdir()
        self.assertEqual(web.path_for(str(folder)), folder)
        with self.assertRaises(ValueError):
            web.path_for("relative")
        with patch.object(web, "recognize", return_value={}):
            for slot in ("output", "pc"):
                self.session.select(slot, str(folder))
        with self.assertRaisesRegex(ValueError, "outside"):
            self.session.start_build("switch", False)
        self.assertEqual(list(folder.iterdir()), [])
        self.session.select("pc", None)
        with self.assertRaisesRegex(ValueError, "Underground"):
            self.session.start_build("switch", False)
        self.assertEqual(self.session.state, "idle")

    def test_real_drop(self):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr("example", b"user file")
        data = buf.getvalue()
        for role in ("mw", "pc"):
            info = self.session.drop(role, "disc.zip", len(data), io.BytesIO(data))
            self.assertEqual(info["edition"], "archive")
            self.assertTrue(info["upload"])
            with self.assertRaises(ValueError):
                self.session.drop(role, "partial.iso", 5, io.BytesIO(b"hello"))
            self.assertTrue(Path(info["path"]).is_file())
            self.session.select(role, None)
        self.assertEqual(list(Path(self.session.scratch.name).iterdir()), [])

    def test_drop_lifetime(self):
        original = self.base / "own.iso"
        original.write_bytes(b"user")
        with patch.object(web, "recognize", return_value={"label": "Disc"}):
            s = self.session
            s.select("pc", str(original))
            with self.assertRaises(ValueError):
                s.drop("pc", "disc.iso", 10, io.BytesIO(b"partial"))
            self.assertEqual(Path(s.selected["pc"]["path"]), original)
            entry = s.drop("pc", "../../disc.iso", 3, io.BytesIO(b"123"))
            local = Path(entry["path"])
            self.assertEqual(local.parent, Path(s.scratch.name).resolve())
            self.assertEqual(local.read_bytes(), b"123")
            s.select("pc", None)
            self.assertFalse(local.exists())
            self.assertEqual(original.read_bytes(), b"user")
            for role, name, size in [("output", "d.iso", 1), ("pc", "x.exe", 1),
                                     ("mw", "mw.iso", 0), ("pc", "huge.iso", web.MAX_DROP+1)]:
                with self.assertRaises(ValueError):
                    s.drop(role, name, size, io.BytesIO(b""))

    def test_publication(self):
        converter = self.base / "fake.py"
        source = self.base / "disc.zip"
        source.touch()
        session = self.session
        with patch.object(web, "recognize", return_value={}):
            session.select("pc", str(source))
            session.select("output", str(self.base))
        def command(target, game, mw, folder):
            return [web.sys.executable, "-B", str(converter), str(folder)]
        target = "switch/nfsu-switch/NFSU_switch.nro"
        code = ("from pathlib import Path\nimport sys\n"
                f"p = Path(sys.argv[1]) / '{target}'\n"
                "p.parent.mkdir(parents=True)\np.write_bytes(b'program')\n")
        with patch.object(web, "command", side_effect=command):
            for index, (suffix, zipped, end) in enumerate([
                    ("", False, "error"), ("print('Ready: fake')\nraise SystemExit(1)", True, "error"),
                    ("print('Ready: fake')", True, "done"), ("print('Ready: fake')", False, "done"),
                    ("print('Ready: fake')", True, "done")]):
                converter.write_text(code + suffix, encoding="ascii")
                session.start_build("switch", zipped)
                deadline = time.monotonic()+25
                while session.status()["state"] == "running" and time.monotonic() < deadline:
                    time.sleep(.05)
                self.assertEqual(session.state, end, session.error)
                self.assertFalse(list(self.base.glob("ug57-*")))
                if end == "error":
                    self.assertFalse(list(self.base.glob("UG-switch-*")))
                elif zipped:
                    with zipfile.ZipFile(session.result) as z:
                        self.assertEqual(z.namelist(), [target])
                        self.assertEqual(z.read(target), b"program")
                    if index == 4:
                        self.assertEqual(Path(session.result).name, "UG-switch-57-2.zip")
                else:
                    self.assertEqual((Path(session.result) / target).read_bytes(), b"program")

    def test_failed_conversion_reports_survive(self):
        session = self.session
        converter = self.base / "failed.py"
        converter.write_text(
            "from pathlib import Path\nimport sys\n"
            "p = Path(sys.argv[1]) / 'ug57-diagnostics-test'\np.mkdir()\n"
            "(p/'manifest.json').write_bytes(b'{}')\n"
            "(p/'field.log').write_bytes(b'error')\n"
            "print('3DS conversion reports saved in ' + str(p))\n"
            "print('invalid data')\nraise SystemExit(1)\n", encoding="ascii")
        def command(target, game, mw, folder):
            return [web.sys.executable, "-B", str(converter), str(folder.parent)]
        reports = set()
        with patch.object(web, "command", side_effect=command):
            for zipped in (False, True):
                session.run("3ds", zipped, {"pc": converter, "output": self.base})
                self.assertEqual(session.state, "error")
                msg = session.pages[-1]
                self.assertIn(msg, session.error)
                report = Path(msg.removeprefix("3DS conversion reports saved in "))
                self.assertEqual(report.parent, self.base)
                self.assertEqual((report/"manifest.json").read_bytes(), b"{}")
                self.assertEqual((report/"field.log").read_bytes(), b"error")
                reports.add(report)
                self.assertEqual(set(self.base.glob("ug57-*")), reports)
        self.assertEqual(len(list(self.base.glob("ug57-diagnostics-*"))), 2)
        self.assertFalse(list(self.base.glob("UG-3ds-*")))

    def test_served_page_and_controls(self):
        with web.Server() as server:
            thread = threading.Thread(target=server.loop, daemon=True)
            thread.start()
            def send(route, fields=None, **headers):
                conn = http.client.HTTPConnection(*server.server_address, timeout=5)
                try:
                    if fields is None:
                        conn.request("GET", route, headers=headers)
                    else:
                        h = {"Content-Type": "application/json", "Origin": server.origin,
                             "X-Builder": server.key}
                        h.update(headers)
                        conn.request("POST", route, json.dumps(fields), headers=h)
                    resp = conn.getresponse()
                    return resp.status, resp.read()
                finally:
                    conn.close()
            try:
                self.assertEqual(server.server_address[0], "127.0.0.1")
                page = send("/")[1]
                self.assertIn(server.key.encode(), page)
                self.assertIn(f'id="release">{web.build.RELEASE}</span>'.encode(), page)
                self.assertEqual(web.build.TAG, "ports-57")
                for name in ("coupe.svg", "panel.js", "panel.css"):
                    self.assertEqual(send("/"+name)[0], 200)
                self.assertEqual(send("/build.py")[0], 404)
                self.assertEqual(send("/", Host="unrelated.invalid")[0], 403)
                self.assertEqual(send("/status", {}, Origin="null")[0], 403)
                self.assertEqual(send("/status", {}, **{"X-Builder": ""})[0], 403)
                with patch.object(web, "choose", return_value=str(self.base)):
                    self.assertEqual(send("/choose", {"role":"output", "mode":"folder"})[0], 200)
                self.assertIn("output", json.loads(send("/status", {})[1])["fields"])
                self.assertEqual(send("/build", {"target":"vita", "zip":False})[0], 400)
                self.assertEqual(send("/close", {})[0], 200)
            finally:
                server.session.stop = True
                thread.join(4)
                self.assertFalse(thread.is_alive())


if __name__ == "__main__":
    unittest.main()
