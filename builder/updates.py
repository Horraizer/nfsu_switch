"""Find a complete published kit before opening the local picker."""

import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile
import zlib
from http.client import HTTPException
from urllib.parse import urlsplit


OWNER = "Horraizer/nfsu_switch"
INDEX = f"https://api.github.com/repos/{OWNER}/releases/latest"
MAX_KIT = 128 * 1024**2
MAX_UNPACKED = 512 * 1024**2


def latest(current):
    with urllib.request.urlopen(INDEX, timeout=4) as response:
        info = json.loads(response.read(1024**2))
    if info.get("draft") or info.get("prerelease"):
        return None
    for asset in info["assets"]:
        match = re.fullmatch(r"UG-Builder-([1-9][0-9]{0,5})\.zip", asset["name"])
        if not match or int(match[1]) <= int(current):
            continue
        tag = info["tag_name"]
        url = f"https://github.com/{OWNER}/releases/download/{tag}/{asset['name']}"
        if (not re.fullmatch(r"ports-" + match[1] + r"|v[0-9]+(?:\.[0-9]+){1,3}", tag)
                or asset["browser_download_url"] != url
                or not re.fullmatch(r"sha256:[0-9a-f]{64}", asset["digest"])
                or not 0 < asset["size"] <= MAX_KIT):
            raise ValueError("Unexpected release metadata")
        return match[1], url, asset["size"], asset["digest"][7:]
    return None


def payload(cache, url, size, digest):
    archive = cache / (digest + ".zip")
    if archive.is_file() and archive.stat().st_size == size:
        data = archive.read_bytes()
        if hashlib.sha256(data).hexdigest() == digest:
            return data
    deadline = time.monotonic() + 120
    with urllib.request.urlopen(url, timeout=15) as response:
        location = urlsplit(response.geturl())
        if location.scheme != "https" or location.hostname not in (
                "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"):
            raise ValueError("Unexpected download origin")
        data = bytearray()
        while len(data) <= size:
            if time.monotonic() > deadline:
                raise TimeoutError("Update timed out")
            block = response.read(min(262144, size + 1 - len(data)))
            if not block:
                break
            data.extend(block)
    if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("Incomplete or mismatched release")
    with tempfile.NamedTemporaryFile(dir=cache, delete=False) as tmp:
        tmp.write(data)
    Path(tmp.name).replace(archive)
    return data


SOURCES = {"Builder": "switch", "LocalSources/vita": "vita", "LocalSources/3ds": "3ds"}
LAUNCH = ("web_builder.py", "gui.py", "updates.py", "game_archive.py", "targets54.py",
          "prepare_console.py", "index.html", "panel.css", "panel.js", "coupe.svg")
REQUIRED = ("Build.cmd", "Programs/NFSU_switch.nro", "Programs/NFSU-Vita.vpk",
            "Programs/UGCareer50.3dsx", "LocalSources/vita/vita/package/build.py",
            "LocalSources/3ds/build_source.py", "LocalSources/3ds/host/CMakeLists.txt",
            "LocalSources/3ds/sdtools/prepare.py", "LocalSources/3ds/sdtools/convert.py",
            "LocalSources/3ds/sdtools/editions.py", "LocalSources/3ds/sdtools/m3_files.py",
            *(f"Programs/{code}/UGCareer50.3dsx" for code in ("gc", "ps", "xb")))


def check_layout(bundle, version):
    sizes = {i.filename: i.file_size for i in bundle.infolist() if not i.is_dir()}
    # The publisher inventories all source and converter files, including
    # modules imported only after the user starts a particular conversion.
    index = "Relink/Files.txt"
    if not 0 < sizes.pop(index, 0) <= 4 * 1024**2:
        raise ValueError("Missing kit inventory")
    entries = bundle.read(index).decode("ascii").splitlines()
    if sorted(entries) != sorted(f"{size} {name}" for name, size in sizes.items()):
        raise ValueError("Incomplete kit inventory")
    if not all(sizes.get(name) for name in REQUIRED):
        raise ValueError("Missing program or converter")
    for source, platform in SOURCES.items():
        base = source + "/builder/"
        if (not all(sizes.get(base + name) for name in LAUNCH)
                or bundle.read(base + "platform.txt").strip() != platform.encode()
                or not re.search(rb'(?m)^RELEASE = "' + version.encode() + rb'"\r?$',
                                 bundle.read(base + "build.py"))):
            raise ValueError("Incomplete launcher or wrong platform version")


def unpack(data, destination, version):
    # Only extract into a new private directory. Never overlay a running kit.
    with zipfile.ZipFile(io.BytesIO(data)) as bundle:
        names = set()
        total = 0
        for item in bundle.infolist():
            path = PurePosixPath(item.filename)
            key = item.filename.casefold()
            total += item.file_size
            if (not path.parts or not item.filename.isascii() or path.is_absolute()
                    or "\\" in key or ":" in key or ".." in path.parts
                    or any(p.endswith((" ", ".")) or Path(p).is_reserved() for p in path.parts)
                    or key in names or stat.S_ISLNK(item.external_attr >> 16)
                    or total > MAX_UNPACKED):
                raise ValueError("Invalid kit entry")
            names.add(key)
        check_layout(bundle, version)
        bundle.extractall(destination)


def clean_session(dest, data):
    # Only remove this download's own entries. Unexpected output survives
    # even if a future launcher omits the destination guard.
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as bundle:
            folders = {dest}
            for item in bundle.infolist():
                path = dest / item.filename
                if not path.resolve().is_relative_to(dest.resolve()):
                    continue
                if not item.is_dir():
                    path.unlink(missing_ok=True)
                    path = path.parent
                while path != dest:
                    folders.add(path)
                    path = path.parent
            for path in sorted(folders, key=lambda p: -len(p.parts)):
                try:
                    path.rmdir()
                except OSError:
                    pass
    except OSError as exc:
        print(f"Could not clean update directory {dest}: {exc}", flush=True)


def start(build, entry, argv):
    if "--offline" in argv:
        os.environ["UG_BUILDER_OFFLINE"] = "1"
        argv.remove("--offline")
    if (os.environ.get("UG_BUILDER_OFFLINE") == "1" or "--smoke" in argv
            or "--pick" in argv or os.environ.get("UG_UPDATED") == "1"):
        return
    root = build.kit_root(build.ROOT)
    if not (root / "Programs").is_dir() or not (root / "Builder").is_dir():
        return
    try:
        update = latest(build.RELEASE)
        if not update:
            print(f"Using installed Builder {build.RELEASE}.", flush=True)
            return
        version, url, size, digest = update
        print(f"Loading published Builder {version} from GitHub...", flush=True)
        cache = root / "Updates"
        cache.mkdir(exist_ok=True)
        data = payload(cache, url, size, digest)
        session = tempfile.TemporaryDirectory(dir=cache, prefix="kit-", delete=False)
        try:
            dest = Path(session.name)
            unpack(data, dest, version)
            script = dest / build.ROOT.relative_to(root) / "builder" / entry
            if not script.is_file():
                raise ValueError("Updated launcher missing")
            env = {**os.environ, "UG_UPDATED": "1", "UG_UPDATE_ROOT": str(dest)}
            subprocess.run([sys.executable, "-B", script, "--smoke"], env=env,
                           check=True, timeout=30, capture_output=True)
        except Exception:
            session.cleanup()
            raise
    except (OSError, HTTPException, KeyError, TypeError, ValueError, AttributeError,
            zipfile.BadZipFile, RuntimeError, EOFError, zlib.error, subprocess.SubprocessError) as exc:
        print(f"Update unavailable ({exc}). Using installed Builder {build.RELEASE}.", flush=True)
        return
    try:
        result = subprocess.call([sys.executable, "-B", script, *argv[1:]], env=env)
        if not result:
            raise SystemExit(0)
        print(f"Updated launcher failed. Using installed Builder {build.RELEASE}.", flush=True)
    finally:
        clean_session(dest, data)
