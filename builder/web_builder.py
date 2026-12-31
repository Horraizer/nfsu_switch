"""Offline HTML front end. The browser never needs to handle a disc in memory."""
from __future__ import annotations

import argparse
import contextlib
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
import zipfile
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import build


HERE = Path(__file__).resolve().parent
KIT = build.kit_root(HERE.parent)
PLATFORM = (HERE / "platform.txt").read_text("ascii").strip()
MAX_DROP = 9 * 1024**3
SUFFIXES = (".iso", ".gcm", ".xiso", ".zip", ".7z")
LOCAL = "127.0.0.1"


def path_for(value):
    if not isinstance(value, str) or not value or any(ord(c) < 32 for c in value):
        raise ValueError("Choose a local folder or file.")
    path = Path(value)
    if not path.is_absolute() or path.drive.startswith("\\\\"):
        raise ValueError("Choose a local, absolute path.")
    return path.resolve(strict=True)


def choose(role, mode):
    # Each native dialog owns its Tcl interpreter on a fresh main thread.
    output = subprocess.check_output(
        [sys.executable, "-B", str(Path(__file__).resolve()), "--pick", role, mode],
        stdin=subprocess.DEVNULL, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return json.loads(output)


def pick(role, mode):
    import tkinter as tk
    from tkinter import filedialog
    root = tk.Tk()
    try:
        root.withdraw()
        root.attributes("-topmost", True)
        title = {"pc": "Underground", "mw": "Most Wanted", "output": "Output folder"}[role]
        if mode == "folder":
            return filedialog.askdirectory(parent=root, title=title, mustexist=True)
        return filedialog.askopenfilename(
            parent=root, title=title,
            filetypes=[("Images and archives", "*.iso *.gcm *.xiso *.zip *.7z"), ("All", "*.*")])
    finally:
        root.destroy()


def archive(path, label):
    if path.suffix.lower() == ".zip":
        if not zipfile.is_zipfile(path):
            raise ValueError("Invalid ZIP archive.")
    elif path.suffix.lower() == ".7z":
        with path.open("rb") as f:
            if f.read(6) != b"7z\xbc\xaf\x27\x1c":
                raise ValueError("Invalid 7z archive.")
    elif path.suffix.lower() == ".iso":
        with path.open("rb") as f:
            f.seek(16 * 2048)
            if f.read(6)[1:] not in (b"CD001", b"BEA01", b"NSR02", b"NSR03"):
                raise ValueError("Not a recognized disc image.")
    else:
        raise ValueError("Choose a folder, supported disc image or archive.")
    return {"label": label, "edition": "archive"}


def recognize(role, path):
    if role == "output":
        if not path.is_dir():
            raise ValueError("Choose a folder for the result.")
        return {"label": str(path), "free": shutil.disk_usage(path).free}
    if role == "mw":
        import mwps_source
        if path.is_file() and path.suffix.lower() == ".iso" and mwps_source.identify(path):
            return {"label": "Most Wanted Black Edition / PS2", "edition": "ps"}
        if path.suffix.lower() == ".iso" and build.console_info(path)[0]:
            raise ValueError("Underground is the base game. Choose Most Wanted as the optional donor.")
        if path.is_dir():
            choices = [path] if (path / "speed.exe").is_file() else [
                p for p in path.iterdir() if p.is_dir() and (p / "speed.exe").is_file()]
            if len(choices) != 1 or not (choices[0] / "CARS/BMWM3GTRE46/GEOMETRY.BIN").is_file():
                raise ValueError("Select the PC Most Wanted folder or the supported PS2 ISO.")
            return {"label": "Most Wanted / PC", "edition": "pc"}
        return archive(path, "Most Wanted / PC archive")
    if path.suffix.lower() == ".iso":
        import mwps_source
        if mwps_source.identify(path):
            raise ValueError("Use Most Wanted in the BMW row. Select Underground first.")
    edition, report = build.console_info(path)
    if report and not edition:
        raise ValueError(report)
    if edition:
        import targets54
        code = targets54.EDITIONS.get(edition)
        if not code:
            raise ValueError("Unsupported Underground disc.")
        return {"label": edition, "edition": code}
    if path.is_dir():
        build.pc_files(build.pc_root(path, None))
        return {"label": "Underground 1.4 USA / PC", "edition": "pc"}
    return archive(path, "Underground / PC archive")


def command(tag, source, donor, folder):
    if tag not in build.TARGETS:
        raise ValueError("Choose a console.")
    programs = KIT / "Programs"
    binary = programs if tag == "3ds" else programs / Path(build.TARGETS[tag]).name
    if not (binary.is_dir() if tag == "3ds" else binary.is_file()):
        raise ValueError(f"Missing {binary}. Extract the full UG-Builder-{build.RELEASE}.zip "
                         "or use the desktop builder for a source build.")
    args = [sys.executable, "-B", "-u", str(HERE / "build.py"), "--target", tag,
            "--pc", str(source), "--binary", str(binary), "--output", str(folder)]
    if donor:
        args.extend(["--mw", str(donor)])
    if tag == "3ds":
        converters = KIT / "LocalSources/3ds"
        if PLATFORM == "3ds" and build.kit_root(HERE.parent) == KIT:
            converters = HERE.parent
        if not (converters / "sdtools/prepare.py").is_file():
            raise ValueError("Missing local New 3DS converters.")
        args.extend(["--source", str(converters)])
    return args


def destination(parent, tag, zipped):
    name = build.output_name(tag)
    for i in range(1, 10001):
        path = parent / (name + ("-" + str(i) if i > 1 else "") + (".zip" if zipped else ""))
        if not os.path.lexists(path):
            return path
    raise ValueError("Choose another output folder.")


def keep_reports(work, parent):
    # The CLI places its diagnostics beside the private SD staging tree.
    # Pick them from our own work area, never from a path printed by a child.
    for item in work.glob(build.REPORT_PREFIX + "*"):
        if (not item.is_dir() or item.is_symlink() or item.is_junction()
                or item.resolve().parent != work.resolve()):
            continue
        target = parent / item.name
        while os.path.lexists(target):
            target = parent / (build.REPORT_PREFIX + secrets.token_hex(8))
        item.rename(target)
        return target
    return None


def package(folder, dest, log):
    files = sorted(p for p in folder.rglob("*") if p.is_file())
    if not files:
        raise ValueError("Empty build.")
    with zipfile.ZipFile(dest, "x", compression=zipfile.ZIP_STORED, allowZip64=True) as z:
        for i, file in enumerate(files, 1):
            if i == 1 or i % 20 == 0 or i == len(files):
                log(f"ZIP {i}/{len(files)}")
            z.write(file, file.relative_to(folder).as_posix())


class Session:
    def __init__(self):
        self.lock = threading.Lock()
        self.preview = threading.Lock()
        self.pages = deque(maxlen=120)
        self.last = time.monotonic()
        self.state = "idle"
        self.error = ""
        self.result = ""
        self.start = self.end = 0
        self.selected = {}
        self.uploads = {}
        self.target = PLATFORM
        self.zipped = False
        self.scratch = None
        self.stop = False

    def status(self):
        with self.lock:
            seconds = int((self.end or time.monotonic()) - self.start) if self.start else 0
            return {"state": self.state, "error": self.error, "result": self.result,
                    "elapsed": seconds, "log": list(self.pages), "target": self.target,
                    "zip": self.zipped, "fields": self.selected.copy()}

    def log(self, value):
        if value.strip():
            with self.lock:
                self.pages.append(value.strip()[-600:])

    def select(self, role, value=None, upload=None):
        info = None
        if value:
            path = path_for(value)
            info = dict(recognize(role, path), path=str(path), upload=bool(upload))
        if info and upload:
            info["name"] = upload
        with self.lock:
            if self.state == "running":
                raise ValueError("Build in progress.")
            previous = self.uploads.pop(role, None)
            if upload:
                self.uploads[role] = path
            if info:
                self.selected[role] = info
            else:
                self.selected.pop(role, None)
            self.state, self.result, self.error = "idle", "", ""
        if previous:
            previous.unlink(missing_ok=True)
        return info

    def drop(self, role, name, length, stream):
        suffix = Path(name).suffix.lower()
        if role not in ("pc", "mw") or suffix not in SUFFIXES or not 0 < length <= MAX_DROP:
            raise ValueError("Drop one image or archive of up to 9 GiB.")
        if self.scratch is None:
            self.scratch = tempfile.TemporaryDirectory(prefix=build.WORK_PREFIX + "drop-")
        base = Path(self.scratch.name)
        if length > shutil.disk_usage(base).free:
            raise ValueError("Not enough temporary space. Use the file picker instead.")
        file = base / (secrets.token_hex(10) + suffix)
        try:
            with file.open("xb") as output:
                while length:
                    data = stream.read(min(length, 1024**2))
                    if not data:
                        raise ValueError("Incomplete file. Drop it again.")
                    output.write(data)
                    length -= len(data)
            return self.select(role, str(file), name)
        except Exception:
            file.unlink(missing_ok=True)
            raise

    def start_build(self, target, zipped):
        if target not in build.TARGETS or type(zipped) is not bool:
            raise ValueError("Invalid build options.")
        with self.lock:
            if self.state == "running":
                raise ValueError("Build in progress.")
            if "pc" not in self.selected or "output" not in self.selected:
                raise ValueError("Select Underground and an output folder first.")
            paths = {k: path_for(v["path"]) for k, v in self.selected.items()}
            parent = paths["output"]
            build.guard_output(parent)
            for k in ("pc", "mw"):
                if k in paths and parent.is_relative_to(paths[k]):
                    raise ValueError("Use a destination outside the input trees.")
            if any(parent.is_relative_to(p) for p in
                   (HERE.parent, KIT / "Builder", KIT / "Programs", KIT / "LocalSources")):
                raise ValueError("Keep output separate from the builder programs.")
            self.state, self.result, self.error = "running", "", ""
            self.target, self.zipped = target, zipped
            self.pages.clear()
            self.start, self.end = time.monotonic(), 0
        threading.Thread(target=self.run, args=(target, zipped, paths), daemon=False).start()

    def run(self, target, zipped, paths):
        result, error = "", ""
        try:
            parent = paths["output"]
            dest = destination(parent, target, zipped)
            with tempfile.TemporaryDirectory(prefix=build.WORK_PREFIX, dir=parent) as work:
                folder = Path(work) / "sd"
                args = command(target, paths["pc"], paths.get("mw"), folder)
                env = dict(os.environ, PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1",
                           OMP_NUM_THREADS="1", OPENBLAS_NUM_THREADS="1")
                with subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, env=env, text=True,
                                      encoding="utf-8", errors="replace",
                                      creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as proc:
                    ready = False
                    monitor = threading.Thread(target=self.road_progress, args=(proc, Path(work)),
                                               daemon=True)
                    monitor.start()
                    for line in proc.stdout:
                        if line.startswith("Ready: "):
                            ready = True
                        elif not line.startswith("3DS conversion reports saved in "):
                            self.log(line)
                    code = proc.wait()
                    monitor.join(2)
                if code or not ready or not (folder / build.TARGETS[target]).is_file():
                    message = self.pages[-1] if self.pages else f"Build failed ({code})."
                    if target == "3ds":
                        saved = keep_reports(Path(work), parent)
                        if saved:
                            detail = "3DS conversion reports saved in " + str(saved)
                            self.log(detail)
                            message = detail + "\n" + message
                    raise ValueError(message)
                data = folder
                if zipped:
                    data = Path(work) / "complete.zip"
                    package(folder, data, self.log)
                if os.path.lexists(dest):
                    raise ValueError("Output changed. Pick a new destination.")
                data.rename(dest)
            result = str(dest)
        except Exception as exc:
            error = str(exc)[:600] or type(exc).__name__
        finally:
            with self.lock:
                self.end = self.last = time.monotonic()
                self.result, self.error = result, error
                self.state = "error" if error else "done"

    def road_progress(self, proc, work):
        previous = None
        while proc.poll() is None:
            try:
                file = max(work.glob("ug*/stage/pack/*.log"), default=None,
                           key=lambda p: p.stat().st_mtime_ns)
                if file:
                    with file.open("rb") as f:
                        f.seek(max(0, file.stat().st_size - 65536))
                        rows = f.read().decode("utf-8", "replace").splitlines()
                    progress = [r for r in rows if r.startswith(
                        ("Grids ", "Surveyed world ", "Packing ", "Building ", "Compiling "))]
                    if progress and previous != progress[-1]:
                        previous = progress[-1]
                        self.log(previous)
            except OSError:
                pass
            time.sleep(1)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = False

    def __init__(self):
        self.session = Session()
        self.key = secrets.token_urlsafe(24)
        super().__init__((LOCAL, 0), Handler)
        self.host = "%s:%d" % self.server_address
        self.origin = "http://" + self.host
        self.timeout = 1

    def loop(self):
        while not self.session.stop:
            self.handle_request()
            if (self.session.state != "running" and not self.session.preview.locked()
                    and time.monotonic() - self.session.last > 900):
                break
        if self.session.scratch:
            self.session.scratch.cleanup()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, status, value, mime="application/json"):
        data = value if isinstance(value, bytes) else json.dumps(value).encode()
        self.send_response(status)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; style-src 'self' 'unsafe-inline'; "
                         "object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        self.end_headers()
        with contextlib.suppress(ConnectionError):
            self.wfile.write(data)

    def do_GET(self):
        if self.headers.get("Host") != self.server.host:
            return self.reply(403, {})
        if self.path in ("/", "/index.html"):
            html = (HERE / "index.html").read_bytes().replace(b"__LOCAL_KEY__", self.server.key.encode())
            return self.reply(200, html, "text/html")
        if self.path in ("/panel.js", "/panel.css", "/coupe.svg"):
            mime = {".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml"}
            file = HERE / self.path[1:]
            return self.reply(200, file.read_bytes(), mime[file.suffix])
        self.reply(404, {})

    def do_POST(self):
        if (self.headers.get("Host") != self.server.host
                or self.headers.get("Origin") != self.server.origin
                or self.headers.get("X-Builder") != self.server.key):
            return self.reply(403, {})
        session = self.server.session
        session.last = time.monotonic()
        try:
            length = int(self.headers["Content-Length"] or "-1")
            if self.path == "/drop":
                from urllib.parse import unquote
                with self.exclusive():
                    result = session.drop(self.headers["X-Role"],
                                          unquote(self.headers["X-Name"] or ""), length, self.rfile)
            else:
                if not 0 <= length <= 32768 or self.headers.get_content_type() != "application/json":
                    raise ValueError("Expected a short JSON request.")
                fields = json.loads(self.rfile.read(length))
                if not isinstance(fields, dict):
                    raise ValueError("Expected an object.")
                if self.path == "/status":
                    result = session.status()
                else:
                    with self.exclusive():
                        result = self.action(fields)
            self.reply(200, result)
        except Exception as exc:
            self.reply(400, {"error": str(exc)[:600]})

    @contextlib.contextmanager
    def exclusive(self):
        session = self.server.session
        if not session.preview.acquire(blocking=False):
            raise ValueError("Still reading the previous selection.")
        try:
            if session.state == "running":
                raise ValueError("Build in progress.")
            yield
        finally:
            session.last = time.monotonic()
            session.preview.release()

    def action(self, fields):
        session = self.server.session
        if self.path == "/close":
            session.stop = True
            return {}
        if self.path == "/build":
            session.start_build(fields["target"], fields["zip"])
            return session.status()
        if self.path == "/show":
            if session.state != "done" or not session.result:
                raise ValueError("No completed build.")
            file = Path(session.result)
            os.startfile(str(file.parent if file.is_file() else file))
            return {}
        role = fields.get("role")
        if role not in ("pc", "mw", "output"):
            raise ValueError("Unknown input.")
        if self.path == "/select":
            return session.select(role, fields["path"])
        if self.path == "/choose":
            mode = fields["mode"]
            if mode not in ("folder", "file") or (role == "output" and mode != "folder"):
                raise ValueError("Unknown picker.")
            value = choose(role, mode)
            return session.select(role, value) if value else None
        raise ValueError("Unknown operation.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--serve", action="store_true")
    parser.add_argument("--pick", nargs=2, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.pick:
        print(json.dumps(pick(*args.pick)))
        return
    with Server() as server:
        print(f"Underground {build.RELEASE} / {server.origin}", flush=True)
        if args.smoke:
            for name in ("index.html", "panel.css", "panel.js", "coupe.svg"):
                if not (HERE / name).read_bytes().isascii():
                    raise ValueError("Unexpected file encoding.")
            return
        if not args.serve:
            webbrowser.open(server.origin)
        try:
            server.loop()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    import updates
    updates.start(build, Path(__file__).name, sys.argv)
    main()
