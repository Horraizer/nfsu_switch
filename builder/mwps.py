"""Encode the optional Black Edition car in the native M3GTR03 format."""
import hashlib
import io
from pathlib import Path
import struct
import sys

CAR = "BMWM3GTRE46"
GEOMETRY = Path("CARS") / CAR / "GEOMETRY.BIN"
VISUAL = (2096108, "58a53e10ee779deb5835b6c359e9f0456a9f063079e67e2ff07cbed30c91755a")
# SUPRA attachment geometry from the selected Underground edition. The
# exported PC and Xbox wings are identical even though the input differs.
_COMMON = (4000196, "db007cb85fe02059d5d9b24422ac59675a95b87d115c194f13579302b36fda3a")
GARAGES = {
    "788d314f0e8f69df58cfe668416eaa0b01fe5266f7c809e21330edaf6110351c": _COMMON,
    "d4a37f7407e0200c2c3f2ba64ad17bec1380fadcdbf4b84b9940705969031d57": _COMMON,
    "f32cd8692b04948a69ddda46c5065202e692abf0e55195084313372754070254":
        (3990476, "98900b0939fce5e48c2ccf9faf612e3d31115a7ad6f7b5f5ff9374d96112ab06"),
    "e2dc95fa75843f236655b9d4b1815f4274285f5b60ae91e21d0af2ff6e4e60b1":
        (3988928, "18d49edc426a07d4b635913c419f8faa650de75f55b5a6df8d09a4e11b1d199b"),
}


def _require(ok, reason):
    if not ok:
        raise ValueError("PS2 M3: " + reason)


def _write_mesh(stream, name, vertices, indices, groups):
    _require(name.startswith(CAR + "_") and name.endswith("_A") and len(name) < 64,
             "unknown mesh")
    nv, nt = len(vertices) // 36, len(indices) // 6
    _require(0 < nv <= 65536 and nv * 36 == len(vertices) and nt > 0 and nt * 6 == len(indices),
             "invalid mesh dimensions")
    _require(max(i for i, in struct.iter_unpack("<H", indices)) < nv, "invalid vertex index")
    offset = 0
    for slot, key, flags, first, count in groups:
        _require(0 <= slot < 14 and first == offset and count > 0 and count % 3 == 0,
                 "invalid mesh group")
        offset += count
    _require(offset == 3 * nt, "incomplete mesh groups")
    stream.write(struct.pack("<64sIII", name.encode("ascii"), nv, nt, len(groups)))
    stream.write(vertices)
    stream.write(indices)
    for group in groups:
        stream.write(struct.pack("<5I", *group))


def visual(donor):
    import mwps_geometry
    import mwps_textures
    textures = mwps_textures.materials(donor)
    geometry = (donor / GEOMETRY).read_bytes()
    # BASE repeats the individual window panes. Retain its anchor table only.
    meshes = [m for m in mwps_geometry.models(geometry) if m[0] != CAR + "_BASE_A"]
    points = list(mwps_geometry.attachment_points(geometry))
    _require(len(textures) == 14 and len(meshes) == len({m[0] for m in meshes}) == 17,
             "incomplete model")
    _require(len(points) == len(set(points)) == 6 and all(len(p) == 68 for p in points),
             "incomplete attachment points")
    data = io.BytesIO()
    data.write(struct.pack("<8sII", b"M3GTR03\0", len(textures), len(meshes)))
    for image in textures:
        _require(image.mode == "RGBA" and 0 < max(image.size) <= 2048, "invalid surface")
        data.write(struct.pack("<II", *image.size))
        data.write(image.tobytes())
    for mesh in meshes:
        _write_mesh(data, *mesh)
    for point in points:
        data.write(point)
    return data.getvalue()


def _key(data):
    return hashlib.sha256(data).hexdigest()


def _checked(name, data, expected):
    _require((len(data), _key(data)) == expected, "unexpected conversion result for " + name)
    return data


def create_addons(pc, donor, dest, tools):
    sys.path.insert(0, str(tools))
    import mwps_audio
    import mwps_garage
    from donor import store
    carrier = _key((pc / "Cars/SUPRA/GEOMETRY.BIN").read_bytes())
    _require(carrier in GARAGES, "unsupported Underground carrier")
    for name, encode, expected in [
        ("M3GTR.bin", lambda: visual(donor), VISUAL),
        ("M3GTR.audio.bin", lambda: mwps_audio.build_audio(donor),
         (mwps_audio.AUDIO_BYTES, mwps_audio.AUDIO_SHA256)),
        ("M3GTR.garage.bin", lambda: mwps_garage.library(donor, pc), GARAGES[carrier]),
    ]:
        print("Packing BMW (PS2): " + name, flush=True)
        store(dest, name, _checked(name, encode(), expected))
