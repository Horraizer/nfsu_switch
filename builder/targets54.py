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
    ('gc', '3ds'): "051820af810761008286ab0dc5c9a755d83c31b304171bd59b98a5afd27dc09f",
    ('gc', 'switch'): "f93eb5cbd9c039f00aab1724dbf3ce0fa71eee12bba55034b705d0fed63bc50e",
    ('gc', 'vita'): "d6c2ed8d62e1db92e98d6a4fd1d3cdda5a25552eb27cde4312d909eb12317c31",
    ('ps', '3ds'): "be1aa1d9458a24a95a478363cbf77a79c1a870e9469bb6718f5ec415872ee91a",
    ('ps', 'switch'): "f93eb5cbd9c039f00aab1724dbf3ce0fa71eee12bba55034b705d0fed63bc50e",
    ('ps', 'vita'): "d6c2ed8d62e1db92e98d6a4fd1d3cdda5a25552eb27cde4312d909eb12317c31",
    ('xb', '3ds'): "c8bb92a0a77982168bde40d85d5ee1e219e72601eae549e60b736b7d7a2cecc6",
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
