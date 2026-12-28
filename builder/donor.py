"""Read only the PC files used by the existing M3 converter."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

REQUIRED = (
    "speed.exe", "GLOBAL/GLOBALB.BUN", "CARS/BMWM3/GEOMETRY.BIN",
    "CARS/SPOILER/GEOMETRY.BIN", "CARS/BMWM3GTRE46/GEOMETRY.BIN",
    "CARS/BMWM3GTRE46/TEXTURES.BIN", "CARS/BMWM3GTRE46/VINYLS.BIN",
    "SOUND/ENGINE/CAR_66_ENG_MB_EE.abk", "SOUND/ENGINE/GIN_TVR_Cerbera.gin",
    "SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin", "SOUND/ENGINE/CAR_WHINE_00.abk",
    "SOUND/ENGINE/SWTN_CAR_66_MB.abk",
)
LIMIT = 96 * 1024 * 1024


def select_members(names):
    paths = {}
    for item in names:
        path = item.replace("\\", "/")
        if path.startswith("/") or ":" in path or set(path.split("/")) & {"", ".", ".."}:
            continue
        paths.setdefault(path.casefold(), []).append(item)
    roots = []
    for name in paths:
        if name.split("/")[-1] == "speed.exe":
            root = name[:-len("speed.exe")]
            if all(root + path.casefold() in paths for path in REQUIRED):
                roots.append(root)
    if not roots:
        if "system.cnf" in paths or "nfs/zdir.bin" in paths:
            raise ValueError("This is a PlayStation 2 disc. Select the Most Wanted PC folder or PC ZIP instead.")
        raise ValueError("Missing Most Wanted PC data. Select an installed PC game or an image "
                         "containing speed.exe, CARS, GLOBAL and SOUND. Installer discs are not supported.")
    if len(roots) != 1 or any(len(paths[roots[0] + p.casefold()]) != 1 for p in REQUIRED):
        raise ValueError("Multiple copies of MW data. Select just one installed game.")
    return {p: paths[roots[0] + p.casefold()][0] for p in REQUIRED}


def store(root, name, data):
    if not data or len(data) > LIMIT:
        raise ValueError("Invalid file size: " + name)
    target = root / name
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("xb") as f:
        f.write(data)


def stage_mw(source, root):
    """Only fixed destination names are written. No archive is installed."""
    if source.is_dir():
        candidates = [source]
        if not (source / "speed.exe").is_file():
            candidates = [p for p in source.iterdir() if p.is_dir() and (p / "speed.exe").is_file()]
        if len(candidates) != 1:
            raise ValueError("Select the Most Wanted PC directory containing speed.exe.")
        for name in REQUIRED:
            path = candidates[0] / name
            if not path.is_file() or path.stat().st_size > LIMIT:
                raise ValueError("Missing or invalid MW file: " + name)
            store(root, name, path.read_bytes())
    elif source.suffix.lower() == ".zip":
        with zipfile.ZipFile(source) as archive:
            for name, item in select_members(archive.namelist()).items():
                if archive.getinfo(item).file_size > LIMIT:
                    raise ValueError("Invalid donor size: " + name)
                with archive.open(item) as stream:
                    store(root, name, stream.read(LIMIT + 1))
    elif source.suffix.lower() in (".iso", ".7z"):
        program = shutil.which("7z") or shutil.which("7zz") or "C:/Program Files/7-Zip/7z.exe"
        if not Path(program).is_file():
            raise ValueError("7-Zip is required for ISO or 7z. A PC folder or ZIP also works.")
        raw = subprocess.check_output([program, "l", "-ba", "-slt", "-sccUTF-8", "--", source],
                                      stdin=subprocess.DEVNULL)
        paths = [s[7:] for s in raw.decode("utf-8-sig").splitlines() if s.startswith("Path = ")]
        for name, item in select_members(paths).items():
            if not item.isascii():
                raise ValueError("Use a folder or ZIP for a non-ASCII archive prefix.")
            with subprocess.Popen([program, "x", "-so", "-spd", "--", source, item],
                                  stdout=subprocess.PIPE, stdin=subprocess.DEVNULL) as process:
                data = process.stdout.read(LIMIT + 1)
                if len(data) > LIMIT:
                    process.kill()
                if process.wait() != 0:
                    raise ValueError("Cannot read MW member: " + name)
                store(root, name, data)
    else:
        raise ValueError("Select a Most Wanted PC folder, ZIP, 7z or ISO.")


def create_addons(pc, donor, dest, tools):
    sys.path.insert(0, str(tools))
    import mw_m3_pack
    import mw_m3_garage
    if hashlib.sha256((donor / "speed.exe").read_bytes()).hexdigest() != mw_m3_pack.EXE:
        raise ValueError("Unsupported MW speed.exe. See builder/README.md for the PC edition.")
    for filename, make, expected in (
        ("M3GTR.bin", lambda: mw_m3_pack.build(donor),
         "e593c05422112341213a4ec95d11453270261516c53a1bdae38400b5a813b79c"),
        ("M3GTR.audio.bin", lambda: mw_m3_pack.build_audio(donor),
         "e5f297a36bb368ddac11fb2a3f3933459e595c64f09aec0dae5e6c659cde861c"),
        ("M3GTR.garage.bin", lambda: mw_m3_garage.library(donor, pc),
         "c524e92068307dbe7008b2c0be5ca0a0012f219ff01b6aebfd8ff87bf50dbce2"),
    ):
        print("Packing BMW: " + filename, flush=True)
        data = make()
        check = data
        if filename.endswith("garage.bin"):
            if len(data) != 7934630:
                raise ValueError("Unsupported garage library size.")
            check = data[:95 * 36]
        if hashlib.sha256(check).hexdigest() != expected:
            raise ValueError("Unsupported MW inputs or converter dependencies: " + filename)
        store(dest, filename, data)
