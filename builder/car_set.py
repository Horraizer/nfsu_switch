"""Stream the console vehicle inventory to a host asset writer.

The caller owns staging and rollback if a later conversion or emit fails.
Like console_trial, this module runs with builder on the import path.
"""

from pathlib import Path
import re
import struct

import console_trial


_SHARED = "Cars/TEXTURES.BIN"
_TRAFFIC = frozenset("""
    4DR_SEDAN 4DR_SEDAN02 AMBULANCE BUS COUPE FIRETRUCK HATCHBACK
    HATCHBACK02 MINIVAN PANELVAN PARCELVAN PICKUP SUV TAXI TAXI02
""".split())
_NO_VINYLS = _TRAFFIC | {"BRAKES", "EXHAUST", "PLATES", "WHEELS"}
_NO_TEXTURES = _NO_VINYLS - {"AMBULANCE", "WHEELS"}


def _inventory():
    lines = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
    names = [name for name in lines if name.startswith("Cars/")]
    families = set()
    for name in names:
        if name == _SHARED:
            continue
        match = re.fullmatch(r"Cars/([A-Z0-9_]+)/(GEOMETRY|TEXTURES|VINYLS)\.BIN", name)
        if not match:
            raise ValueError("Invalid vehicle asset name " + name)
        families.add(match[1])
    if (len(names) != 118 or len(set(names)) != len(names)
            or len(families) != 39 or _SHARED not in names):
        raise ValueError("Incomplete or duplicate vehicle inventory")
    return names


def _ps2_empty(data):
    # psdata.convert_textures requires positive record counts. The original
    # zero-entry packs have a fixed directory and no pixel or palette data.
    # Require the complete empty layout, then use psdata's version 4 header
    # and data envelope while retaining all four empty tables and the tail.
    import psdata
    chunk = psdata._chunk
    header = data[32:156]
    empty = b"".join(chunk(kind, b"") for kind in range(0x33310002, 0x33310006))
    tables = chunk(0xB3310000, chunk(0x33310001, header) + empty)
    prefix = chunk(0, b"") + tables + chunk(0, bytes(60))
    payload = chunk(0x33320001, b"\x11" * 120)
    tail = chunk(0, bytes(4096))
    if data != chunk(0xB3300000, prefix + payload) + tail:
        raise ValueError("Invalid empty PS2 texture pack")
    native, key = psdata._pack_header(header)
    data_info = chunk(0x33320001, struct.pack("<6I", 0, 0, 1, key, 0, 0))
    section = chunk(0xB3320000, data_info + chunk(0, bytes(80))
                    + chunk(0x33320002, data[264:384]))
    return chunk(0xB3300000, data[8:32] + native + data[156:256] + section) + data[384:]


def _converters(edition):
    if edition == "PlayStation 2 USA SLUS_208.11":
        import pmesh
        import psdata
        return "PSX2", pmesh.convert, psdata.convert_textures
    if edition == "Original Xbox 45410047":
        import xmesh
        import xtex
        return "XBOX", xmesh.convert, console_trial._single(xtex.convert)
    if edition == "GameCube USA GNDE69":
        import gmesh
        import gtex
        return "GAMECUBE", gmesh.convert, console_trial._single(gtex.convert)
    raise ValueError("Unsupported vehicle source edition")


def _one(name, data, platform, mesh, texture):
    # The on-disc file name alone cannot distinguish a swapped member.
    if name.endswith("/GEOMETRY.BIN"):
        path = ("..\\" + platform + "\\CD\\" + name.replace("/", "\\")).upper()
        if data[48:104].split(b"\0", 1)[0].upper() != path.encode("ascii"):
            raise ValueError("Mismatched geometry path")
        return mesh(data)

    path = r"Global\CarTextures.tpk"
    empty = False
    label = b"CARTEXTURES"
    if name != _SHARED:
        _, family, leaf = name.split("/")
        group = "Traffic" if family in _TRAFFIC else "Cars"
        vinyl = leaf == "VINYLS.BIN"
        kind = "Vinyls" if vinyl else "Textures"
        path = f"Global\\Art\\{group}\\{family}\\{family}_{kind}.tpk"
        empty = family in (_NO_VINYLS if vinyl else _NO_TEXTURES)
        if family == "WHEELS":
            label = b"WHEELTEXTURES"
        elif vinyl and not empty:
            label = b"VINYL"
    # All three editions carry the same version 3 TPK identity fields.
    # Validate the entire header, including the padding of zero-entry packs.
    if len(path) >= 64 or data[32:156] != struct.pack("<I32s64s24x", 3, label, path.encode("ascii")):
        raise ValueError("Mismatched texture pack name or path")
    if len(data) < 164 or (data[160:164] == bytes(4)) != empty:
        raise ValueError("Unexpected empty or populated texture table")
    if empty and platform == "PSX2":
        return _ps2_empty(data)
    return texture(data)


def convert(source, emit):
    """Call emit(name, bytes) once per Cars entry in assets.txt order."""
    converters = _converters(source.edition)
    sizes = {}
    for name in _inventory():
        try:
            size = source.size(name)
        except KeyError as exc:
            raise ValueError("Missing vehicle file " + name) from exc
        if not 0 < size <= 64 << 20:
            raise ValueError("Invalid vehicle file size for " + name)
        sizes[name] = size
    for name, size in sizes.items():
        try:
            data = source.read(name)
            if len(data) != size:
                raise ValueError("Short or changed vehicle file")
            converted = _one(name, data, *converters)
        except (KeyError, ValueError) as exc:
            raise ValueError(f"{name}: {exc}") from exc
        del data
        emit(name, converted)
        del converted
