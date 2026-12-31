"""Build-time release data for Underground console inputs."""

import hashlib
import re


EDITIONS = {
    "PlayStation 2 USA SLUS_208.11": "ps",
    "GameCube USA GNDE69": "gc",
    "Original Xbox 45410047": "xb",
}

# The release coordinator supplies both entries after testing a specific
# source edition with the complete NRO, VPK or 3DSX. No runtime settings.
PROGRAM_SHA256 = {
    ('gc', '3ds'): "5f0f4e11c1aaf9723dd819341efcfd9f3bc0e5b0efa5d63a5d6bc3a5c0d6330b",
    ('gc', 'switch'): "f3269213748aaad476e0f7f9a60095bc8e1839d7f7cdd18957f7766ce262be12",
    ('gc', 'vita'): "e5a223e746e780a7f64e96788f02faad1652c2a53dd144446d9f1ddbe48b69cf",
    ('ps', '3ds'): "e77c591b1ab4da24227e8a0a64435c641d5215e79037bbb31085c0c02af59e6b",
    ('ps', 'switch'): "f3269213748aaad476e0f7f9a60095bc8e1839d7f7cdd18957f7766ce262be12",
    ('ps', 'vita'): "e5a223e746e780a7f64e96788f02faad1652c2a53dd144446d9f1ddbe48b69cf",
    ('xb', '3ds'): "b57b6a1f68efc6a32c1578f8216ab7859b207e86a695c4ca1bb9d444162c7c3f",
    ('xb', 'switch'): "f3269213748aaad476e0f7f9a60095bc8e1839d7f7cdd18957f7766ce262be12",
    ('xb', 'vita'): "e5a223e746e780a7f64e96788f02faad1652c2a53dd144446d9f1ddbe48b69cf",
}
PC_3DS_SHA256 = "0b132381352495966256e97b17f296db0b9d867c2fe4f424d52c987c0f36d081"
VERIFIED_PAIRS = frozenset(PROGRAM_SHA256)


def enabled(pair):
    digest = PROGRAM_SHA256.get(pair)
    return (pair in VERIFIED_PAIRS and isinstance(digest, str)
            and re.fullmatch("[0-9a-f]{64}", digest) is not None)


def require(pair):
    if not enabled(pair):
        raise ValueError(f"No verified gameplay build for {pair[0]} to {pair[1]} in this kit. "
                         "Inspect, Catalog only and Prepare data are separate diagnostics.")


def verify_program(pair, path):
    require(pair)
    if not path.is_file():
        raise ValueError(f"Missing local {pair[1]} gameplay program. Choose Local build or --binary.")
    with path.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()
    if actual != PROGRAM_SHA256[pair]:
        raise ValueError(f"Wrong gameplay program for {pair[0]} to {pair[1]}. "
                         "Use the matching program from this kit.")
