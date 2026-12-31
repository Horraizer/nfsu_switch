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
    ('gc', '3ds'): "dae1abbce5690c1c0276030125596f2b7f2e70686190b1c676a31ab1ad21bf9b",
    ('gc', 'switch'): "f93eb5cbd9c039f00aab1724dbf3ce0fa71eee12bba55034b705d0fed63bc50e",
    ('gc', 'vita'): "d6c2ed8d62e1db92e98d6a4fd1d3cdda5a25552eb27cde4312d909eb12317c31",
    ('ps', '3ds'): "8a740d87343979ae66ea741f8bb222729802c2f58c06ce3ee3150e968a0ba6b3",
    ('ps', 'switch'): "f93eb5cbd9c039f00aab1724dbf3ce0fa71eee12bba55034b705d0fed63bc50e",
    ('ps', 'vita'): "d6c2ed8d62e1db92e98d6a4fd1d3cdda5a25552eb27cde4312d909eb12317c31",
    ('xb', '3ds'): "80e202dc0d36d31a9e6e3eae4dc052555470c396137bbcfc4eb1d729ee3f7d02",
    ('xb', 'switch'): "f93eb5cbd9c039f00aab1724dbf3ce0fa71eee12bba55034b705d0fed63bc50e",
    ('xb', 'vita'): "d6c2ed8d62e1db92e98d6a4fd1d3cdda5a25552eb27cde4312d909eb12317c31",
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
