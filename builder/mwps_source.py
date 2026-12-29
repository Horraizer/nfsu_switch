"""Read the eleven raw M3 resources from the US MW Black Edition PS2 disc."""
import hashlib
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

import console_source as disc


# SLUS_213.51. Pin the index and selected payloads, not unrelated media.
_IMAGE_SIZE = 3702915072
_BANK_SIZES = (838860800, 802387968, 742420480, 1011206144)
_INDEX_SIZE = 34728
_INDEX_SHA = "1c7c92943ad833f9a55b7c0d75b21d3ad54c1526532336d30a5171de39380eb0"
_BOOT = b"BOOT2 = cdrom0:\\SLUS_213.51;1\r\nVER = 1.01\r\nVMODE = NTSC\r\n"

# Only these fixed names are used for output. Sizes are unpadded bytes.
_FILES = {
    "GLOBAL/GLOBALB.BUN": (871900,
        "1c6b43ab0eccb5dbaec12dbc4ca6e8f986ded46089af815aa66bf3337d96df86"),
    "CARS/BMWM3/GEOMETRY.BIN": (1504064,
        "bd466f757fa1fd42ee34db8bc0adbc7cd58b3a5cfa360b2c48ebafa0f4de9e3f"),
    "CARS/SPOILER/GEOMETRY.BIN": (2366528,
        "ec8946a9d1f3a216ef8b0129573df823b80f15178fe74829ff26990e913247a9"),
    "CARS/BMWM3GTRE46/GEOMETRY.BIN": (626816,
        "1b115480efb94ca790642192dc3f49cc1f505d0d327411c561e6b0d8f180ef71"),
    "CARS/BMWM3GTRE46/TEXTURES.BIN": (143616,
        "7190c03a7ddf8fcf87f97cfd2fe6053c3552eb5d8f70eb79c9366bc9e3e0932a"),
    "CARS/BMWM3GTRE46/VINYLS.BIN": (2845440,
        "154b6719cce01381bcf960b2e7cfad2582858ce45582a993a6b5d86182fdca3a"),
    "SOUND/ENGINE/CAR_66_ENG_MB_EE.abk": (112984,
        "c67080b7bc8b0111516fb256a2f2ecf1d1a3d10322cd8f8380ace38af31b72a4"),
    "SOUND/ENGINE/GIN_TVR_Cerbera.gin": (97472,
        "8d1745b576737d878aaa27ce025c88c1008eef6aa159b08a42126ecf56cb365c"),
    "SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin": (40045,
        "f2ba70674d291d94041e2b660dd0e428070a78c0bcf1d0e695cc217204ba8ae6"),
    "SOUND/ENGINE/CAR_WHINE_00.abk": (16756,
        "ada9882024e231451c189ee499adbedb39c06c3f9798765b25eaa47064a3050f"),
    "SOUND/ENGINE/SWTN_CAR_66_MB.abk": (34912,
        "ccbc048a955e8dd7e17f65ede65b6e11c1995ae899e7a47179067559a502628a"),
}


def _read(source):
    image = disc._Image(Path(source))
    if image.size != _IMAGE_SIZE:
        raise ValueError("Expected the US Most Wanted Black Edition PS2 ISO.")
    catalog = disc.Source("SLUS_213.51", image)
    with image.reader() as read:
        pvd = read(16 * disc._SECTOR, disc._SECTOR)
        if (pvd[:7] != b"\x01CD001\x01" or pvd[8:40].rstrip(b"\0 ") != b"PLAYSTATION"
                or disc._dual(pvd, 80, 4) * disc._SECTOR != image.size):
            raise ValueError("Invalid PS2 volume descriptor.")
        disc._iso_files(catalog, read, pvd)
        try:
            boot = catalog._find("SYSTEM.CNF")
            title = catalog._find("SLUS_213.51")
            index = catalog._find("NFS/ZDIR.BIN")
            banks = [catalog._find(f"NFS/ZZDATA{i}.BIN") for i in range(4)]
        except KeyError as exc:
            raise ValueError("Missing MW PS2 disc member: " + exc.args[0]) from exc
        if not title.size or boot.size != len(_BOOT) or read(boot.offset, boot.size) != _BOOT:
            raise ValueError("Unexpected MW PS2 boot metadata.")
        if index.size != _INDEX_SIZE or tuple(b.size for b in banks) != _BANK_SIZES:
            raise ValueError("Unexpected MW PS2 bank layout.")
        table = read(index.offset, index.size)
        if hashlib.sha256(table).hexdigest() != _INDEX_SHA:
            raise ValueError("Unsupported MW PS2 ZDIR.")

        # Unlike Underground, MW splits unrelated files across differently
        # sized records sharing a key. Require one record per requested key.
        wanted = {disc._key(path): path for path in _FILES}
        result = {}
        for key, bank, sector, absolute, size, _ in struct.iter_unpack("<6I", table):
            if key not in wanted:
                continue
            name = wanted[key]
            length, digest = _FILES[name]
            if name in result or bank >= len(banks) or size != length:
                raise ValueError("Invalid MW PS2 resource record: " + name)
            offset = sector * disc._SECTOR
            disc._range(offset, size, banks[bank].size)
            if absolute * disc._SECTOR != sum(_BANK_SIZES[:bank]) + offset:
                raise ValueError("Inconsistent MW PS2 sector: " + name)
            data = read(banks[bank].offset + offset, size)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError("MW PS2 resource mismatch: " + name)
            result[name] = data
        if result.keys() != _FILES.keys():
            raise ValueError("Incomplete MW PS2 M3 resources.")
        return result


def identify(source: Path) -> bool:
    """Recognize the supported ISO by contents, including all required resources."""
    try:
        _read(source)
    except (OSError, ValueError):
        return False
    return True


def stage(source: Path, root: Path) -> None:
    """Validate before writing. Publish only a complete new donor directory."""
    root = Path(root)
    if root.exists() or root.is_symlink():
        raise FileExistsError(root)
    files = _read(source)
    root.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=root.parent) as work:
        staging = Path(work) / "mw"
        for name, data in files.items():
            path = staging / name
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("xb") as output:
                output.write(data)
        staging.rename(root)
