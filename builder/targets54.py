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
    ('gc', '3ds'): "44499e3b31e8baf3fdaf364e0b6cc38e1a93221ebe858be33db064c7ec9634da",
    ('gc', 'switch'): "ebee9d9f60bcdb7bb17312f7d8dee8851e170abcb589bbf2f65091694579f592",
    ('gc', 'vita'): "f812546eacd72a090ced2c15853684bbc10dea94cd00a3a52d73e2fdc9a2c4bc",
    ('ps', '3ds'): "dd8e7640b59ffd9044a1e4f3db9e6b4ad9c1aaa0bbd29aaa7dacaf89a9ac01dc",
    ('ps', 'switch'): "ebee9d9f60bcdb7bb17312f7d8dee8851e170abcb589bbf2f65091694579f592",
    ('ps', 'vita'): "f812546eacd72a090ced2c15853684bbc10dea94cd00a3a52d73e2fdc9a2c4bc",
    ('xb', '3ds'): "9e061bb5af54e4921b458e7b4aac560d5a37178fd4e4f6790ce7db08c95f0ca5",
    ('xb', 'switch'): "ebee9d9f60bcdb7bb17312f7d8dee8851e170abcb589bbf2f65091694579f592",
    ('xb', 'vita'): "f812546eacd72a090ced2c15853684bbc10dea94cd00a3a52d73e2fdc9a2c4bc",
}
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
