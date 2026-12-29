"""Stage one optional Most Wanted donor and build its three M3 packs."""
import hashlib
from pathlib import Path
import sys

import game_archive

REQUIRED = (
    "speed.exe", "GLOBAL/GLOBALB.BUN", "CARS/BMWM3/GEOMETRY.BIN",
    "CARS/SPOILER/GEOMETRY.BIN", "CARS/BMWM3GTRE46/GEOMETRY.BIN",
    "CARS/BMWM3GTRE46/TEXTURES.BIN", "CARS/BMWM3GTRE46/VINYLS.BIN",
    "SOUND/ENGINE/CAR_66_ENG_MB_EE.abk", "SOUND/ENGINE/GIN_TVR_Cerbera.gin",
    "SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin", "SOUND/ENGINE/CAR_WHINE_00.abk",
    "SOUND/ENGINE/SWTN_CAR_66_MB.abk",
)
LIMIT = 96 * 1024 * 1024
PACKS = ("M3GTR.bin", "M3GTR.audio.bin", "M3GTR.garage.bin")
_SUPRA = {
    None: "788d314f0e8f69df58cfe668416eaa0b01fe5266f7c809e21330edaf6110351c",
    "xb": "d4a37f7407e0200c2c3f2ba64ad17bec1380fadcdbf4b84b9940705969031d57",
    "ps": "f32cd8692b04948a69ddda46c5065202e692abf0e55195084313372754070254",
    "gc": "e2dc95fa75843f236655b9d4b1815f4274285f5b60ae91e21d0af2ff6e4e60b1",
}

# Key the PC donor's garage by the selected Underground Supra geometry.
# Xbox has its own geometry file but the same 20 spoiler meshes as PC.
_PC_GARAGE = (7934630, "c524e92068307dbe7008b2c0be5ca0a0012f219ff01b6aebfd8ff87bf50dbce2")
_GARAGES = {
    _SUPRA[None]: _PC_GARAGE,
    _SUPRA["xb"]: _PC_GARAGE,
    _SUPRA["ps"]: (7924910, "fbd6b252eecf8bc44deed144197c0312560eb66a17359c5e29ec50715bd82e27"),
    _SUPRA["gc"]: (7923362, "8786a200cbb75ffedf2541a70c3a8fdff6c883f2551846aa9e9bf4a7d2604fbe"),
}


def select_members(names):
    return game_archive.select_members(names, REQUIRED, "Most Wanted")


def store(root, name, data):
    if not data or len(data) > LIMIT:
        raise ValueError("Invalid file size: " + name)
    target = root / name
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("xb") as f:
        f.write(data)


def stage_mw(source, root):
    """Stage only fixed names. Return the edition for converter selection."""
    if source.is_dir():
        candidates = [source]
        if not (source / "speed.exe").is_file():
            candidates = [p for p in source.iterdir() if p.is_dir() and (p / "speed.exe").is_file()]
        if len(candidates) != 1:
            raise ValueError("Select the Most Wanted PC directory containing speed.exe.")
        for name in REQUIRED:
            path = candidates[0] / name
            if (not path.is_file() or path.stat().st_size > LIMIT
                    or not path.resolve().is_relative_to(source.resolve())):
                raise ValueError("Missing or invalid MW file: " + name)
            store(root, name, path.read_bytes())
    else:
        # Recognize PlayStation images by content, including renamed discs.
        # A bad disc must not fall through to the PC archive extractor.
        with source.open("rb") as stream:
            stream.seek(16 * 2048)
            pvd = stream.read(40)
        if pvd[:7] == b"\x01CD001\x01" and pvd[8:].rstrip(b"\0 ") == b"PLAYSTATION":
            import mwps_source
            if not mwps_source.identify(source):
                raise ValueError("Expected a complete Most Wanted PS2 USA Black Edition ISO (SLUS_213.51).")
            mwps_source.stage(source, root)
            return "ps2"
        game_archive.stage(source, root, REQUIRED, "Most Wanted", LIMIT, min_size=1)
    return "pc"


def _supra_sha(ug):
    with (ug / "Cars/SUPRA/GEOMETRY.BIN").open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def pack_addons(edition, ug, staged, dest, tools, *, ug_edition):
    # An otherwise valid geometry from a different release produces a garage
    # that the runtime rejects for the selected Underground global banks.
    if _supra_sha(ug) != _SUPRA.get(ug_edition):
        raise ValueError("Supra geometry does not match the selected Underground edition.")
    if edition == "ps2":
        import mwps
        mwps.create_addons(ug, staged, dest, tools)
    elif edition == "pc":
        create_addons(ug, staged, dest, tools)
    else:
        raise ValueError("Unsupported Most Wanted edition.")
    if (not dest.is_dir() or dest.is_symlink() or dest.is_junction()
            or {p.name for p in dest.iterdir()} != set(PACKS)
            or any(p.is_symlink() or not p.is_file() or not p.stat().st_size
                   for p in dest.iterdir())):
        raise ValueError("Expected three complete BMW packs.")


def create_addons(pc, donor, dest, tools):
    """Build from the supported PC donor and the selected Underground tree."""
    sys.path.insert(0, str(tools))
    import mw_m3_pack
    import mw_m3_garage
    if hashlib.sha256((donor / "speed.exe").read_bytes()).hexdigest() != mw_m3_pack.EXE:
        raise ValueError("Unsupported MW speed.exe. See builder/README.md for the PC edition.")
    supra = _supra_sha(pc)
    if supra not in _GARAGES:
        raise ValueError("Unsupported Underground Supra geometry.")
    size, index = _GARAGES[supra]
    for filename, make, expected in (
        ("M3GTR.bin", lambda: mw_m3_pack.build(donor),
         "e593c05422112341213a4ec95d11453270261516c53a1bdae38400b5a813b79c"),
        ("M3GTR.audio.bin", lambda: mw_m3_pack.build_audio(donor),
         "e5f297a36bb368ddac11fb2a3f3933459e595c64f09aec0dae5e6c659cde861c"),
        ("M3GTR.garage.bin", lambda: mw_m3_garage.library(donor, pc), index),
    ):
        print("Packing BMW: " + filename, flush=True)
        data = make()
        check = data
        if filename.endswith("garage.bin"):
            if len(data) != size:
                raise ValueError("Unsupported garage library size.")
            check = data[:95 * 36]
        if hashlib.sha256(check).hexdigest() != expected:
            raise ValueError("Unsupported MW inputs or converter dependencies: " + filename)
        store(dest, filename, data)
