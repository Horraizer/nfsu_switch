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
        if (not {"builder/builder/web_builder.py", "builder/builder/gui.py",
                 "programs/nfsu_switch.nro", "programs/nfsu-vita.vpk",
                 "programs/ugcareer50.3dsx",
                 *(f"programs/{code}/ugcareer50.3dsx" for code in ("gc", "ps", "xb"))}
                <= names or not re.search(rb'(?m)^RELEASE = "' + version.encode() + rb'"\r?$',
                                          bundle.read("Builder/builder/build.py"))):
            raise ValueError("Incomplete kit or wrong version")
        bundle.extractall(destination)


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
        session = tempfile.TemporaryDirectory(dir=cache, prefix="kit-")
        try:
            dest = Path(session.name)
            unpack(data, dest, version)
            script = dest / build.ROOT.relative_to(root) / "builder" / entry
            if not script.is_file():
                raise ValueError("Updated launcher missing")
        except Exception:
            session.cleanup()
            raise
    except (OSError, HTTPException, KeyError, TypeError, ValueError, AttributeError,
            zipfile.BadZipFile, RuntimeError, EOFError, zlib.error) as exc:
        print(f"Update unavailable ({exc}). Using installed Builder {build.RELEASE}.", flush=True)
        return
    with session:
        raise SystemExit(subprocess.call([sys.executable, "-B", script, *argv[1:]],
                                       env={**os.environ, "UG_UPDATED": "1"}))
