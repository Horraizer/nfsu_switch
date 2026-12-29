"""Opt-in drive-split item parity for a verified console GLOBALB image."""

import hashlib
import struct


_TABLE = 0x34600
_ROWS = 35
_STRIDE = 0xC90
_PAD = 8
_SIZE = _PAD + _ROWS * _STRIDE
_ITEM = 0x934

# SHA-256 of the complete chunk body, including its eight alignment bytes.
# Surrounding texture packs may have been repacked by the console builder.
_CONSOLE = "b6d9a36e70679695597d65ef7c15bcc592cd9f2c964ae26ec9cfcbc33f5eca27"
_PARITY = "b7760a9c1831a394d40134b55c922d0f74456add20c50957382abc390f535551"

# Compare the actual little-endian binary32 words, without float tolerances.
_SPLITS = {
    struct.pack("<f", 0.2): struct.pack("<f", 0.199),
    struct.pack("<f", 0.8): struct.pack("<f", 0.801),
}


def _table_offset(data):
    if data.startswith(b"JDLZ"):
        raise ValueError("Expected an uncompressed GLOBALB bank")
    at = 0
    table = None
    while at < len(data):
        if len(data) - at < 8:
            raise ValueError("Truncated GLOBALB chunk header")
        kind, size = struct.unpack_from("<II", data, at)
        start = at + 8
        at = start + size
        if at > len(data):
            raise ValueError("Truncated GLOBALB chunk body")
        if kind == _TABLE:
            if table is not None:
                raise ValueError("Duplicate GLOBALB vehicle table")
            if size != _SIZE or (start + _PAD) % 16:
                raise ValueError("Unexpected GLOBALB vehicle table layout")
            table = start
    if table is None:
        raise ValueError("Missing GLOBALB vehicle table")
    return table


def normalize(data: bytes) -> bytes:
    """Return a new uncompressed bank or raise ValueError for an unknown table.

    Accept only the exact vehicle table shared by the verified Xbox, GameCube
    and PS2 editions. PC and previously normalized tables are not inputs.
    """
    if not isinstance(data, (bytes, bytearray)):
        raise TypeError("Expected GLOBALB bytes")
    data = bytes(data)
    start = _table_offset(data)
    end = start + _SIZE
    table = data[start:end]
    if hashlib.sha256(table).hexdigest() != _CONSOLE:
        raise ValueError("Unrecognized console GLOBALB vehicle table")

    result = bytearray(table)
    for pos in range(_PAD + _ITEM, _SIZE, _STRIDE):
        replacement = _SPLITS.get(table[pos:pos + 4])
        if replacement is not None:
            result[pos:pos + 4] = replacement
    if hashlib.sha256(result).hexdigest() != _PARITY:
        raise ValueError("Drive-split conversion failed vehicle table verification")
    return data[:start] + result + data[end:]
