"""Prepare a private SD folder from an original Underground source. Python 3.12."""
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
import zlib

import game_archive

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
RELEASE = "58"
TAG = "ports-" + RELEASE
WORK_PREFIX = "ug" + RELEASE + "-"
REPORT_PREFIX = WORK_PREFIX + "diagnostics-"
# Exclude retired console-only programs from PC builds even after the
# active target pins change. These hashes never authorize a console build.
LEGACY_CONSOLE_3DS_SHA256 = frozenset({
    "cf233d953b3e115de0cc2b8f8d624cd1fe2392272af738f11681d5730e62b222",  # 54 GC
    "bfb3daf68128472680aa4e17e52b6987c8ad9b4597dfa4e6ff3f4d27f2129a53",  # 54 PS2
    "13f681a1592f4599b8c233e6b56d26f4334760fb5970eda15d58a65e703a3bbb",  # 54 Xbox
    "92cf4ace34b7feedf640bfda43298fea09a28d755c1de22aab628dde82d263fd",  # 55 GC
    "d4957339b20c480ed1bce4c72174589448394aa55842dfa5b6c55e558344d282",  # 55 PS2
    "b815c39d5e3f4e48403edd47470bc37dbd4f4491e6d460572aa2abdfa93d1643",  # 55 Xbox
    "44499e3b31e8baf3fdaf364e0b6cc38e1a93221ebe858be33db064c7ec9634da",  # 56 GC
    "dd8e7640b59ffd9044a1e4f3db9e6b4ad9c1aaa0bbd29aaa7dacaf89a9ac01dc",  # 56 PS2
    "9e061bb5af54e4921b458e7b4aac560d5a37178fd4e4f6790ce7db08c95f0ca5",  # 56 Xbox
    "051820af810761008286ab0dc5c9a755d83c31b304171bd59b98a5afd27dc09f",  # 57 GC
    "be1aa1d9458a24a95a478363cbf77a79c1a870e9469bb6718f5ec415872ee91a",  # 57 PS2
    "c8bb92a0a77982168bde40d85d5ee1e219e72601eae549e60b736b7d7a2cecc6",  # 57 Xbox
})
# Empty placeholders in the supported Underground PC installation.
EMPTY_OK = {
    "FrontEnd/FRONTA.BUN", "Global/CHARACTERSA.BIN", "Global/INGAMEA.BUN",
    *(f"Tracks/STREAML1RA_{n}.BUN" for n in range(1001, 1009)),
    *(f"Tracks/STREAML1RA_{n}.BUN" for n in range(1102, 1110)),
}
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


def manifest():
    return (HERE / "assets.txt").read_text("ascii").splitlines()


def pc_root(source, stage):
    if source.is_file():
        say("Reading Underground archive...")
        game_archive.stage(source, stage, manifest(), "Underground", 192 * 1024**2)
        return stage
    # An extra folder is common after unzipping an installed tree.
    if not (source / "Global").is_dir():
        candidates = [p for p in source.iterdir() if (p / "Global/GLOBALA.BUN").is_file()]
        if len(candidates) > 1:
            raise ValueError("Multiple Underground installations. Select one folder.")
        if candidates:
            if not candidates[0].resolve().is_relative_to(source):
                raise ValueError("Unexpected link in Underground folder.")
            return candidates[0].resolve()
    return source


def pc_files(pc):
    missing = []
    files = []
    for name in manifest():
        path = pc / name
        if not path.is_file():
            missing.append(name)
        elif not path.resolve().is_relative_to(pc):
            raise ValueError("Unexpected link in source: " + name)
        elif not path.stat().st_size and name not in EMPTY_OK:
            raise ValueError("Unexpected empty Underground file: " + name)
        else:
            files.append((path, name))
    if missing:
        raise ValueError(f"Missing {len(missing)} Underground files. Check PC 1.4 USA. "
                         + ", ".join(missing[:5]))
    for name, expected in BANKS.items():
        if hashlib.sha256((pc / name).read_bytes()).hexdigest() != expected:
            raise ValueError("Expected the original PC 1.4 USA file " + name)
    return files


def output_name(target):
    return f"UG-{target}-{RELEASE}"


def kit_root(root):
    # All checkouts use the same Programs directory, including launchers
    # inside LocalSources/vita and LocalSources/3ds in the portable ZIP.
    if root.parent.name.casefold() == "localsources":
        return root.parent.parent
    return root.parent


def local_source(root, target):
    kit = kit_root(root)
    nested = kit / "LocalSources" / target
    if not nested.exists() and root.parent.name.casefold() == "localsources":
        marker = kit / "Builder/builder/platform.txt"
        if marker.is_file() and marker.read_text("ascii").strip() == target:
            return kit / "Builder"
    return nested


def local_program(root, target, edition=None):
    programs = kit_root(root) / "Programs"
    folder = programs / edition if target == "3ds" and edition else programs
    path = folder / Path(TARGETS[target]).name
    try:
        if any(p.is_symlink() or p.is_junction() for p in (programs, folder, path)):
            return None
        if path.is_file() and str(path.resolve()) == str(path):
            return path
    except OSError:
        pass
    return None


def offline_kit():
    return (os.environ.get("UG_BUILDER_OFFLINE") == "1" or ROOT.name.casefold() == "builder" or
            any((kit_root(ROOT) / folder).exists() for folder in ("Programs", "LocalSources")))


def fetch_current(target, work):
    source = work / "source"
    say(f"Getting current {target} source from GitHub (main)...")
    run("git", "clone", "--depth", "1", "--branch", "main", "--single-branch",
        f"https://github.com/Horraizer/nfsu_{target}.git", source)
    revision = subprocess.check_output(["git", "-C", source, "rev-parse", "HEAD"], text=True)
    say("Building source revision " + revision.strip())
    return source


def source_tree(target, path, work, *, local_only=False, compile_kit=False):
    source = path or ROOT
    offline = os.environ.get("UG_BUILDER_OFFLINE") == "1"
    if (compile_kit and not path and not local_only and not offline
            and (kit_root(ROOT) / "Programs").is_dir() and not (ROOT / ".git").exists()):
        source = fetch_current(target, work)
    elif not path and (ROOT / "builder/platform.txt").read_text("ascii").strip() != target:
        source = local_source(ROOT, target)
        if source.exists():
            say("Using local source: " + str(source))
        elif local_only:
            raise ValueError("Select the matching local 3DS converter checkout with --source.")
        elif offline_kit():
            raise ValueError(f"Select the local {target} source checkout with --source.")
        else:
            source = fetch_current(target, work)
    marker = source / "builder/platform.txt"
    if not marker.is_file() or marker.read_text("ascii").strip() != target:
        raise ValueError("Wrong platform in source folder: " + str(source))
    return source


def switch(source, work, jobs):
    # Keep all toolchain paths in the MSYS2 namespace for devkitPro.
    executable = Path(os.getenv("NFSU_MSYS", "C:/msys64")) / "usr/bin/bash.exe"
    if not executable.is_file():
        raise ValueError("Set NFSU_MSYS to your devkitPro MSYS2 directory.")
    script = f"""
set -eu
src=$(cygpath -au "$1")
build=$(cygpath -au "$2")
py=$(cygpath -au "$3")
cd "$src"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$src/cmake/switch-toolchain.cmake" \
    -DPython3_EXECUTABLE="$py" -DNFSU_RACE_BUILD_TAG=ports{RELEASE}
cmake --build "$build" --target nfsu_switch_release -j "$4"
"""
    run(executable, "-lc", script, "ports", source, work, sys.executable, jobs,
        env=dict(os.environ, CHERE_INVOKING="1"))
    return work / "release" / TARGETS["switch"]


def vita(source, work, jobs):
    if offline_kit() and not os.environ.get("DRIVE_VITA2D_SOURCE"):
        raise ValueError("Set DRIVE_VITA2D_SOURCE for an offline Vita build or select a local VPK.")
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
    target = Path(tempfile.mkdtemp(prefix=REPORT_PREFIX, dir=parent))
    for report in reports:
        shutil.copyfile(report, target / report.name)
    return target


def new3ds(source, work, sd, addons, args):
    edition = ["--edition", args.edition] if getattr(args, "edition", None) else []
    if addons is None and not (source / "sdtools/m3_files.py").is_file():
        raise ValueError("This 3DS source still requires Most Wanted. Update the 3DS checkout "
                         "to a version with sdtools/m3_files.py, or use --source to select "
                         "the updated 3DS source from your local kit.")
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
        "--pc", args.pc, *edition, *(["--addons", addons] if addons else []), "--output", sd,
        *(["--prepared", args.prepared] if args.prepared else []),
        *(["--reuse-grids", args.reuse_grids] if args.reuse_grids else []), cwd=source, env=env)
    runner = [sys.executable, "-B", source / "build_source.py"]
    say("Packing RomFS...")
    run(*runner, "--pack-romfs", stage / "romfs", *edition, "--output", sd, cwd=source, env=env)
    for name in ("3ds/UGData/career50.romfs", "3ds/UGCareer31/roads30.bin",
                 "3ds/SquareData/v2/square.bin"):
        file = sd / name
        if not file.is_file() or not file.stat().st_size:
            raise ValueError("3DS staging failed for " + name)
    if args.binary:
        routes = sd / "3ds/UGCareer31/routes30.bin"
        if not routes.is_file() or not routes.stat().st_size:
            raise ValueError("A matching road index is required for an external 3DS build.")
        return args.binary
    run(*runner, "--pc", args.pc, *edition, "--output", work / "bin", "--jobs", args.jobs,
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


def check_program(target, program, *, pc_input=False):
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
                if pc_input:
                    # PC builds can be custom. Exclude known console-specific
                    # programs by content even when copied or renamed.
                    import targets54
                    digest = hashlib.sha256(data).hexdigest()
                    if digest in LEGACY_CONSOLE_3DS_SHA256 or any(
                            digest == targets54.PROGRAM_SHA256.get((code, "3ds"))
                            for code in targets54.EDITIONS.values()):
                        raise ValueError("This 3DS program requires console data. "
                                         "For PC Underground choose the PC program or the kit's Programs folder.")
            required = ((b"nfsu_switch_race", b"Go Underground") if target == "switch"
                        else (b"career50.romfs", b"routes30.bin", b"ug-launch.log"))
            if not all(marker in data for marker in required) or b"ug-flow.log" in data:
                raise ValueError("Incompatible application. Use the matching gameplay build.")


def console_info(path):
    """Return edition and diagnostic text. Never infer an edition from prose."""
    if not (HERE / "console_source.py").is_file():
        return None, None
    import console_source
    if not hasattr(console_source, "open_source"):
        # Older, inspection-only kits cannot safely identify build inputs.
        report = console_source.inspect(path)
        if report and report.startswith("Cannot index console source."):
            raise ValueError(report)
        return None, report
    try:
        source = console_source.open_source(path)
    except (OSError, ValueError) as exc:
        raise ValueError("Cannot index console source. " + str(exc)) from exc
    if source is None:
        return None, None
    return source.edition, f"Need for Speed Underground - {source.edition}. {source.summary}."


def destination_exists(path):
    return path.exists() or path.is_symlink() or path.is_junction()


def guard_output(path):
    session = os.environ.get("UG_UPDATE_ROOT")
    if session and Path(path).expanduser().resolve().is_relative_to(Path(session).resolve()):
        raise ValueError("Choose an output folder outside the temporary update directory.")


def new_destination(path):
    guard_output(path)
    path = path.expanduser().absolute()
    if destination_exists(path):
        raise ValueError("Destination exists. Choose a new folder to keep existing files intact.")
    for component in (path, *path.parents):
        if component.exists():
            break
        if not component.name.isascii() or component.is_symlink() or component.is_junction():
            raise ValueError("Choose new ASCII folder names outside broken links.")
    return path.resolve()


def prepare(args):
    args = argparse.Namespace(**{"mw": None, **vars(args)})
    args.pc = args.pc.expanduser().absolute()
    if not args.pc.exists():
        raise ValueError("Underground input does not exist: " + str(args.pc))
    edition, report = console_info(args.pc)
    args.pc = args.pc.resolve()
    args.edition = None
    if edition is not None:
        import targets54
        args.edition = targets54.EDITIONS.get(edition)
        available = [name for name in TARGETS if targets54.enabled((args.edition, name))]
        report += (" Verified for " + ", ".join(available) + "." if available
                   else " No verified targets for this edition in this kit.")
    if getattr(args, "inspect", False):
        if report is not None:
            say(report)
        else:
            with tempfile.TemporaryDirectory(prefix=WORK_PREFIX + "inspect-") as temp:
                files = pc_files(pc_root(args.pc, Path(temp) / "pc"))
                say(f"Underground PC 1.4 USA: {len(files)} game files and reference banks OK.")
        return
    if report is not None and not args.edition:
        raise ValueError(report + "\nThis console source cannot be converted with this kit.")
    if args.edition:
        if args.prepared or args.reuse_grids:
            raise ValueError("--prepared and --reuse-grids are for Underground PC only.")
        pair = (args.edition, args.target)
        targets54.require(pair)
    if args.reuse_grids and (args.target != "3ds" or args.prepared):
        raise ValueError("--reuse-grids applies only to a fresh 3DS conversion.")
    if args.target == "3ds" and not args.check:
        for key in ("pc", "prepared", "output"):
            value = getattr(args, key)
            if value and not str(value.resolve()).isascii():
                raise ValueError("3DS converters need an ASCII path for --" + key)
    if args.target != "3ds" and args.prepared:
        raise ValueError("--prepared is a 3DS-only option.")
    if args.output:
        args.output = new_destination(args.output)
    for field in ("mw", "binary", "prepared", "source", "reuse_grids"):
        value = getattr(args, field)
        if value is not None:
            setattr(args, field, value.expanduser().resolve())
    if not args.check and not args.output:
        raise ValueError("Choose an output folder.")
    if args.mw is not None and not args.mw.exists():
        raise ValueError("Most Wanted input does not exist: " + str(args.mw))
    if args.output:
        for path in (args.pc, args.mw, args.prepared, args.reuse_grids):
            if path and args.output.is_relative_to(path):
                raise ValueError("Use a destination outside the input trees.")
    # A kit directory in the GUI is resolved on every build after identifying
    # the source. Never reuse the previous edition's 3DS application.
    if args.target == "3ds" and args.binary == kit_root(ROOT) / "Programs":
        args.binary = None if args.edition else local_program(ROOT, args.target)
        if not args.check and not args.edition and not args.binary:
            raise ValueError("Missing the PC program in Programs. Restore UGCareer50.3dsx "
                             "or select a local PC build.")
    if args.edition:
        say(report)
        if not args.check:
            args.binary = args.binary or local_program(ROOT, args.target, args.edition)
            if not args.binary:
                raise ValueError("Choose a verified local gameplay program with Local build or --binary.")
            targets54.verify_program(pair, args.binary)
            say("Using verified program " + str(args.binary))
    else:
        say("Checking Underground 1.4 USA...")
    kit_pin = None
    if args.binary and not args.check:
        check_program(args.target, args.binary, pc_input=not args.edition)
        if not args.edition and args.binary == local_program(ROOT, args.target):
            import targets54
            kit_pin = (targets54.PC_3DS_SHA256 if args.target == "3ds" else
                        targets54.PROGRAM_SHA256[("gc", args.target)])
            if hashlib.sha256(args.binary.read_bytes()).hexdigest() != kit_pin:
                raise ValueError("Wrong gameplay program. Restore Programs from this kit.")
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=WORK_PREFIX, dir=args.output.parent if args.output else None) as temp:
        work = Path(temp)
        sd = work / "sd"
        sd.mkdir()
        data = sd / ("ux0/data/nfsu" if args.target == "vita" else "nfsu")
        # Only the 3DS converters need the normalized tree outside the SD.
        stage = work / "pc" if args.target == "3ds" else data
        if args.mw is not None:
            import donor
            say("Reading Most Wanted data...")
            mw_edition = donor.stage_mw(args.mw, work / "mw")
            say("Most Wanted donor: " + mw_edition.upper())
        local_3ds = None
        if args.edition:
            import prepare_console
            if args.target == "3ds" and not args.check:
                local_3ds = source_tree(args.target, args.source, work, local_only=True)
            say("Converting " + edition + " for " + args.target + "...")
            files = prepare_console.convert_game(args.pc, stage, work, edition)
            args.pc = stage
        else:
            args.pc = pc_root(args.pc, stage)
            files = pc_files(args.pc)
        addons = None
        if args.mw is not None:
            addons = work / "Addons" if args.target == "3ds" else data / "Addons"
            donor.pack_addons(mw_edition, args.pc, work / "mw", addons, ROOT / "tools",
                              ug_edition=args.edition)
        if args.check:
            extra = " and three BMW packs" if addons else ""
            say(f"Inputs OK: {len(files)} game files{extra}. No SDK invoked.")
            return
        if args.target == "3ds":
            src = local_3ds or source_tree(args.target, args.source, work, compile_kit=not args.binary)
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
                src = source_tree(args.target, args.source, work, compile_kit=True)
                say("Compiling gameplay build...")
                program = switch(src, work / "nx", args.jobs) if args.target == "switch" else vita(src, work, args.jobs)
            if args.pc != data:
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
        if args.edition:
            targets54.verify_program(pair, dest)
        check_program(args.target, dest, pc_input=not args.edition)
        if kit_pin and hashlib.sha256(dest.read_bytes()).hexdigest() != kit_pin:
            raise ValueError("The selected gameplay program changed during conversion.")
        if destination_exists(args.output):
            raise ValueError("Output changed while building. Pick a new destination.")
        sd.rename(args.output)
    say("Ready: " + str(args.output / TARGETS[args.target]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pc", type=Path, help="Underground PC installation/archive or PS2, GC or Xbox source")
    parser.add_argument("--mw", type=lambda value: Path(value) if value.strip() else None,
                        help="Optional BMW from Most Wanted PC (folder, ZIP, 7z or ISO) "
                        "or PS2 USA Black Edition ISO (SLUS_213.51)")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--target", choices=TARGETS)
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--check", action="store_true", help="Check selected game data only")
    action.add_argument("--inspect", nargs="?", const=True, type=Path, metavar="PATH",
                        help="Identify an Underground source without building (or use --pc PATH)")
    parser.add_argument("--source", type=Path, help="Explicit local checkout of the selected target")
    parser.add_argument("--binary", type=Path, help="Local gameplay program (console inputs need a verified build)")
    parser.add_argument("--prepared", type=Path, help="Import prepared 3DS assets for a PC source")
    parser.add_argument("--reuse-grids", type=Path, help="Revalidate 3DS grids for a PC source")
    parser.add_argument("--jobs", type=int, default=min(6, os.cpu_count() or 1))
    parser.add_argument("--offline", action="store_true", help="Use local platform sources only")
    args = parser.parse_args()
    if args.offline:
        os.environ["UG_BUILDER_OFFLINE"] = "1"
    if isinstance(args.inspect, Path):
        if args.pc:
            parser.error("Give one Underground path, with --inspect or --pc.")
        args.pc = args.inspect
    if not args.pc:
        parser.error("Select an Underground source with --pc PATH or --inspect PATH.")
    if args.inspect and args.mw:
        parser.error("Inspect Underground alone. Use --check to validate Most Wanted too.")
    if not args.inspect and not args.target:
        parser.error("Choose a --target to check or build.")
    if args.jobs < 1:
        parser.error("Use a positive job count.")
    try:
        prepare(args)
    except ModuleNotFoundError as exc:
        parser.exit(1, f"Missing Python dependency {exc.name}. Install builder/requirements.txt.\n")
    except (ValueError, OSError, RuntimeError, ImportError, subprocess.CalledProcessError, zipfile.BadZipFile,
            KeyError, NotImplementedError, EOFError, zlib.error) as exc:
        parser.exit(1, f"Build failed: {exc}\n")


if __name__ == "__main__":
    main()
