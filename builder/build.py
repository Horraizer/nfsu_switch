"""Prepare a private SD folder from the owner's PC copies. Python 3.12."""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

import donor

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TAG = "ports-50"
TARGETS = {
    "switch": "switch/nfsu-switch/NFSU_switch.nro",
    "vita": "NFSU-Vita.vpk",
    "3ds": "3ds/UGCareer50/UGCareer50.3dsx",
}
BANKS = {
    "Global/GLOBALA.BUN": "1502d9305f37e51503d4c4e57cae32890059497ac450feee6d72b50323568953",
    "Global/GLOBALB.BUN": "39df38fac2be7ca0f0d0a92e0113caaeda5b1c60e14436c612b3d0874afc8db9",
    "FrontEnd/FrontB.lzc": "76f368d5e5e30f96a8182bf457dba4491395e075c3f336d86a32012b56e16f90",
}


def say(message):
    print(message, flush=True)


def run(*args, cwd=ROOT, env=None):
    subprocess.run([str(x) for x in args], cwd=cwd, env=env, check=True,
                   stdin=subprocess.DEVNULL)


def pc_files(pc):
    names = (HERE / "assets.txt").read_text("ascii").splitlines()
    missing = []
    files = []
    for name in names:
        path = pc / name
        if not path.is_file():
            missing.append(name)
        elif path.resolve().is_relative_to(pc):
            files.append((path, name))
        else:
            raise ValueError("Unexpected link in source: " + name)
    if missing:
        raise ValueError(f"Missing {len(missing)} Underground files. Check PC 1.4 USA. "
                         + ", ".join(missing[:5]))
    for name, expected in BANKS.items():
        if hashlib.sha256((pc / name).read_bytes()).hexdigest() != expected:
            raise ValueError("Expected the original PC 1.4 USA file " + name)
    return files


def source_tree(target, path, work):
    source = path or ROOT
    if not path and (ROOT / "builder/platform.txt").read_text("ascii").strip() != target:
        source = work / "source"
        say(f"Getting {target} source {TAG} from GitHub...")
        run("git", "clone", "--depth", "1", "--branch", TAG, "--single-branch",
            f"https://github.com/Horraizer/nfsu_{target}.git", source)
    marker = source / "builder/platform.txt"
    if not marker.is_file() or marker.read_text("ascii").strip() != target:
        raise ValueError("Wrong platform in source folder: " + str(source))
    return source


def switch(source, work, jobs):
    # Keep all toolchain paths in the MSYS2 namespace for devkitPro.
    executable = Path(os.getenv("NFSU_MSYS", "C:/msys64")) / "usr/bin/bash.exe"
    if not executable.is_file():
        raise ValueError("Set NFSU_MSYS to your devkitPro MSYS2 directory.")
    script = """
set -eu
src=$(cygpath -au "$1")
build=$(cygpath -au "$2")
py=$(cygpath -au "$3")
cd "$src"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$src/cmake/switch-toolchain.cmake" \
    -DPython3_EXECUTABLE="$py" -DNFSU_RACE_BUILD_TAG=ports50
cmake --build "$build" --target nfsu_switch_release -j "$4"
"""
    run(executable, "-lc", script, "ports", source, work, sys.executable, jobs,
        env=dict(os.environ, CHERE_INVOKING="1"))
    return work / "release" / TARGETS["switch"]


def vita(source, work, jobs):
    dest = work / "package"
    run(sys.executable, "-B", source / "vita/package/build.py", "--work", work / "vita",
        "--output", dest, cwd=source,
        env=dict(os.environ, CMAKE_BUILD_PARALLEL_LEVEL=str(jobs)))
    return dest / "NFSU-Vita.vpk"


def save_reports(stage, parent):
    reports = [stage / "manifest.json", *sorted((stage / "pack").glob("*.log"))]
    reports = [p for p in reports if p.is_file() and not p.is_symlink()]
    if not reports:
        return None
    target = Path(tempfile.mkdtemp(prefix="ug50-diagnostics-", dir=parent))
    for report in reports:
        shutil.copyfile(report, target / report.name)
    return target


def new3ds(source, work, sd, addons, args):
    host = work / "host"
    stage = work / "stage"
    env = dict(os.environ, PORT_ROOT=str(host), PYTHONDONTWRITEBYTECODE="1")
    if not args.prepared:
        say("Compiling desktop converters...")
        shutil.copytree(source / "host", host, ignore=shutil.ignore_patterns("build*", "out"))
        run("cmake", "-S", host, "-B", host / "build-release", "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release")
        run("cmake", "--build", host / "build-release", "-j", args.jobs)
    say("Preparing 3DS worlds, garage, audio and tracks...")
    run(sys.executable, "-B", source / "sdtools/prepare.py", "--work", stage,
        "--pc", args.pc, "--addons", addons, "--output", sd,
        *(["--prepared", args.prepared] if args.prepared else []),
        *(["--reuse-grids", args.reuse_grids] if args.reuse_grids else []), cwd=source, env=env)
    runner = [sys.executable, "-B", source / "build_source.py"]
    say("Packing RomFS...")
    run(*runner, "--pack-romfs", stage / "romfs", "--output", sd, cwd=source, env=env)
    for name in ("3ds/UGData/career50.romfs", "3ds/UGCareer31/roads30.bin",
                 "3ds/SquareData/v2/square.bin"):
        file = sd / name
        if not file.is_file() or not file.stat().st_size:
            raise ValueError("3DS staging failed for " + name)
    if args.binary:
        if not (sd / "3ds/UGCareer31/routes30.bin").is_file():
            raise ValueError("A matching road index is required for an external 3DS build.")
        return args.binary
    run(*runner, "--pc", args.pc, "--output", work / "bin", "--jobs", args.jobs,
        cwd=source, env=env)
    return work / "bin/UGCareer50.3dsx"


def validate_nro(data):
    size = struct.unpack_from("<I", data, 24)[0]
    if size < 128 or size + 56 > len(data):
        raise ValueError("Truncated Switch executable.")
    end = 0
    for offset in (32, 40, 48):
        start, length = struct.unpack_from("<II", data, offset)
        if start != end or not length or start + length > size:
            raise ValueError("Invalid Switch segment.")
        end = start + length
    if end != size:
        raise ValueError("Incomplete Switch program.")
    magic, version, *entries = struct.unpack_from("<4sI6Q", data, size)
    if magic != b"ASET" or version != 0:
        raise ValueError("Missing Switch application metadata.")
    last = 56
    for name, start, length in zip(("icon", "NACP", "RomFS"), entries[::2], entries[1::2]):
        if start < last or not length or size + start + length > len(data):
            raise ValueError("Truncated Switch " + name + ".")
        last = start + length


def check_program(target, program):
    if not program.is_file() or program.stat().st_size < 1024 * 1024:
        raise ValueError("Missing or truncated program: " + str(program))
    if target == "vita":
        with zipfile.ZipFile(program) as z:
            if (z.getinfo("eboot.bin").file_size < 1000000 or
                    b"NFSUT0001" not in z.read("sce_sys/param.sfo") or z.testzip()):
                raise ValueError("Incorrect Vita application or damaged VPK.")
    else:
        with program.open("rb") as stream:
            if target == "switch":
                stream.seek(16)
            if stream.read(4) != (b"NRO0" if target == "switch" else b"3DSX"):
                raise ValueError("Wrong executable format.")
            stream.seek(0)
            data = stream.read()
            if target == "switch":
                validate_nro(data)
            else:
                start, length, romfs = struct.unpack_from("<III", data, 32)
                if (romfs or start < 44 or length != 0x36C0 or start + length > len(data)
                        or data[start:start + 4] != b"SMDH"):
                    raise ValueError("Incomplete or incompatible 3DS program.")
            required = ((b"nfsu_switch_race", b"Go Underground") if target == "switch"
                        else (b"career50.romfs", b"routes30.bin", b"ug-launch.log"))
            if not all(marker in data for marker in required) or b"ug-flow.log" in data:
                raise ValueError("Incompatible application. Use the gameplay build for release 50.")


def prepare(args):
    if args.reuse_grids and (args.target != "3ds" or args.prepared):
        raise ValueError("--reuse-grids applies only to a fresh 3DS conversion.")
    if args.target == "3ds" and not args.check:
        for key in ("pc", "prepared", "output"):
            value = getattr(args, key)
            if value and not str(value.resolve()).isascii():
                raise ValueError("3DS converters need an ASCII path for --" + key)
    if args.target != "3ds" and args.prepared:
        raise ValueError("--prepared is a 3DS-only option.")
    for field in ("pc", "mw", "output", "binary", "prepared", "source", "reuse_grids"):
        value = getattr(args, field)
        if value is not None:
            setattr(args, field, value.expanduser().resolve())
    if not args.check and not args.output:
        raise ValueError("Choose an output folder.")
    if not args.pc.is_dir() or not args.mw.exists():
        raise ValueError("Select existing Underground and Most Wanted inputs.")
    if args.output:
        for path in (args.pc, args.mw, args.prepared, args.reuse_grids):
            if path and args.output.is_relative_to(path):
                raise ValueError("Use a destination outside the input trees.")
        if args.output.exists():
            raise ValueError("Destination exists. Choose a new folder to keep existing files intact.")
    say("Checking Underground 1.4 USA...")
    files = pc_files(args.pc)
    if args.binary and not args.check:
        check_program(args.target, args.binary)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ug50-", dir=args.output.parent if args.output else None) as temp:
        work = Path(temp)
        say("Reading Most Wanted PC data...")
        donor.stage_mw(args.mw, work / "mw")
        sd = work / "sd"
        sd.mkdir()
        data = sd / ("ux0/data/nfsu" if args.target == "vita" else "nfsu")
        addons = work / "Addons" if args.target == "3ds" else data / "Addons"
        donor.create_addons(args.pc, work / "mw", addons, ROOT / "tools")
        if args.check:
            say(f"Inputs OK: {len(files)} game files and three BMW packs. No SDK invoked.")
            return
        if args.target == "3ds":
            src = source_tree(args.target, args.source, work)
            try:
                program = new3ds(src, work, sd, addons, args)
            except (OSError, ValueError, subprocess.CalledProcessError):
                try:
                    reports = save_reports(work / "stage", args.output.parent)
                    if reports:
                        say("3DS conversion reports saved in " + str(reports))
                except OSError as exc:
                    say("Could not preserve conversion reports: " + str(exc))
                raise
        else:
            program = args.binary
            if not program:
                src = source_tree(args.target, args.source, work)
                say("Compiling gameplay build...")
                program = switch(src, work / "nx", args.jobs) if args.target == "switch" else vita(src, work, args.jobs)
            say(f"Copying {len(files)} Underground files...")
            for path, name in files:
                out = data / name
                out.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, out)
                if out.stat().st_size != path.stat().st_size:
                    raise IOError("Incomplete copy: " + name)
        dest = sd / TARGETS[args.target]
        dest.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(program, dest)
        check_program(args.target, dest)
        if args.output.exists():
            raise ValueError("Output changed while building. Pick a new destination.")
        sd.rename(args.output)
    say("Ready: " + str(args.output / TARGETS[args.target]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pc", type=Path, required=True)
    parser.add_argument("--mw", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--check", action="store_true", help="Check original data only")
    parser.add_argument("--source", type=Path, help="Explicit local checkout of the selected target")
    parser.add_argument("--binary", type=Path, help="Use a trusted local gameplay binary instead of compiling it")
    parser.add_argument("--prepared", type=Path, help="Import compatible prepared 3DS assets")
    parser.add_argument("--reuse-grids", type=Path, help="Revalidate a completed 3DS grid conversion")
    parser.add_argument("--jobs", type=int, default=min(6, os.cpu_count() or 1))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("Use a positive job count.")
    try:
        prepare(args)
    except ModuleNotFoundError as exc:
        parser.exit(1, f"Missing Python dependency {exc.name}. Install builder/requirements.txt.\n")
    except (ValueError, OSError, subprocess.CalledProcessError, zipfile.BadZipFile, KeyError) as exc:
        parser.exit(1, f"Build failed: {exc}\n")


if __name__ == "__main__":
    main()
