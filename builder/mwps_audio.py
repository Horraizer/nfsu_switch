"""Pack the PS2 Most Wanted Black Edition (SLUS_213.51) M3 engine donor."""

import hashlib
from pathlib import Path
import struct

if __package__:
    from . import vehicle_audio
else:
    import vehicle_audio


# Same logical names and order as mw_m3_pack.build_audio. All five files are
# read from the staged PS2 donor, including the two platform-independent GINs.
_FILES = (
    ("CAR_66_ENG_MB_EE.abk", 112984, "c67080b7bc8b0111516fb256a2f2ecf1d1a3d10322cd8f8380ace38af31b72a4"),
    ("GIN_TVR_Cerbera.gin", 97472, "8d1745b576737d878aaa27ce025c88c1008eef6aa159b08a42126ecf56cb365c"),
    ("GIN_TVR_Cerbera_DCL.gin", 40045, "f2ba70674d291d94041e2b660dd0e428070a78c0bcf1d0e695cc217204ba8ae6"),
    ("CAR_WHINE_00.abk", 16756, "ada9882024e231451c189ee499adbedb39c06c3f9798765b25eaa47064a3050f"),
    ("SWTN_CAR_66_MB.abk", 34912, "ccbc048a955e8dd7e17f65ede65b6e11c1995ae899e7a47179067559a502628a"),
)
AUDIO_BYTES = 414553
AUDIO_SHA256 = "7ee6868adac986d20fca6b7e8541dc4ac7d79d29269ee4cadc9e88e915a36e4b"


def _read(root, name, size, digest):
    path = root / "SOUND" / "ENGINE" / name
    if not path.is_file() or not path.resolve().is_relative_to(root):
        raise ValueError("Missing or invalid PS2 MW audio file: " + name)
    with path.open("rb") as stream:
        data = stream.read(size + 1)
    if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("Unsupported PS2 MW audio file: " + name)
    return data


def _expand_spu(bank):
    """Replace only the embedded SPU BNK and relocate the ABKC trailer."""
    base = struct.unpack_from("<I", bank, 32)[0]
    callbacks, pointers, names = struct.unpack_from("<III", bank, 48)
    pcm = vehicle_audio._pcm_bank(bank, base, callbacks)
    result = bytearray(bank[:base]) + pcm + bank[callbacks:]
    delta = len(result) - len(bank)
    struct.pack_into("<I", result, 20, len(result))
    struct.pack_into("<I", result, 36, len(pcm))
    struct.pack_into("<III", result, 48, callbacks + delta, pointers + delta, names + delta)
    # Controller and player pointers all address the unchanged prefix. Only
    # name pointers target the moved trailer. CAR_SputOutput has its own name
    # record, so the SWTN bank has three names despite having two modules.
    count = struct.unpack_from("<I", bank, names)[0]
    for i in range(count):
        field = names + 8 + 12 * i
        offset = struct.unpack_from("<I", bank, field)[0]
        struct.pack_into("<I", result, field + delta, offset + delta)
    return result


def build_audio(root: Path) -> bytes:
    """Return the complete M3GTR.audio.bin after authenticating all inputs."""
    root = root.resolve()
    engine, power, coast, whine, sweeteners = [_read(root, *entry) for entry in _FILES]
    # The EE bank already uses native EA-XA v2. Preserve its eight loops
    # and the two Ginsu RPM sweeps without decoding or resampling them.
    result = b"".join((engine, power, coast, _expand_spu(whine), _expand_spu(sweeteners)))
    if len(result) != AUDIO_BYTES or hashlib.sha256(result).hexdigest() != AUDIO_SHA256:
        raise ValueError("Unexpected PS2 MW engine audio conversion result.")
    return result
