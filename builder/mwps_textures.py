"""Decode the PS2 SLUS_213.51 M3 GTR materials from a staged MW donor.

The version 5 texture packs store their GS records after each compressed
surface. GLOBALB instead uses separate tables and an aligned data section.
Only the three original PS2 data files below are read.
"""

import hashlib
from pathlib import Path
import struct

from PIL import Image

if __package__:
    from . import psdata
else:
    import psdata


_CAR = "BMWM3GTRE46"
_TEXTURES = f"CARS/{_CAR}/TEXTURES.BIN"
_VINYLS = f"CARS/{_CAR}/VINYLS.BIN"
_GLOBAL = "GLOBAL/GLOBALB.BUN"
_INPUTS = {
    _TEXTURES: (143616, "7190c03a7ddf8fcf87f97cfd2fe6053c3552eb5d8f70eb79c9366bc9e3e0932a"),
    _VINYLS: (2845440, "154b6719cce01381bcf960b2e7cfad2582858ce45582a993a6b5d86182fdca3a"),
    _GLOBAL: (871900, "1c6b43ab0eccb5dbaec12dbc4ca6e8f986ded46089af815aa66bf3337d96df86"),
}
_MAX_BLOB = 512*512 + 1024 + 124 + 84


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _huff(blob, expected):
    """EA 30FB, canonical MSB-first codes with an escape for runs."""
    _require(0 < expected <= _MAX_BLOB and len(blob) >= 23 and blob[:8] == b"HUFF\x01\x10\0\0"
             and struct.unpack_from("<II", blob, 8) == (expected, len(blob)-16)
             and blob[16:18] == b"\x30\xfb"
             and int.from_bytes(blob[18:21], "big") == expected,
             "Invalid PS2 HUFF header")
    escape = blob[21]
    pos = 22*8

    def bit():
        nonlocal pos
        if pos >= len(blob)*8:
            raise ValueError("Truncated PS2 HUFF bits")
        value = (blob[pos // 8] >> (7 - pos % 8)) & 1
        pos += 1
        return value

    def number():
        # Each leading zero adds a payload bit to the initial two.
        width = 2
        while not bit():
            width += 1
            _require(width <= 20, "Excessive PS2 HUFF integer")
        value = 1
        for _ in range(width):
            value = value*2 + bit()
        return value-4

    widths = []
    slots = 1
    for width in range(1, 17):
        count = number()
        slots = 2*slots - count
        _require(slots >= 0 and len(widths)+count <= 256, "Invalid PS2 HUFF code lengths")
        widths.extend([width]*count)
        if slots == 0:
            break
    _require(slots == 0, "Incomplete PS2 HUFF tree")

    # Canonical codes. Each delta counts unused bytes, starting after
    # the previous symbol in circular order.
    alphabet = list(range(256))
    cursor = 0
    code = 0
    previous = 0
    table = {}
    for width in widths:
        delta = number()
        _require(delta < len(alphabet), "PS2 HUFF symbol outside alphabet")
        cursor = (cursor + delta) % len(alphabet)
        symbol = alphabet.pop(cursor)
        code <<= width-previous
        table[(1 << width) | code] = symbol
        code += 1
        previous = width

    output = bytearray()
    while True:
        node = 1
        while node not in table:
            node = node*2 + bit()
        symbol = table[node]
        if symbol == escape:
            count = number()
            if count:
                _require(output and count <= expected-len(output), "Invalid PS2 HUFF repeat")
                output.extend(bytes([output[-1]]) * count)
                continue
            if bit():
                break
            symbol = 0
            for _ in range(8):
                symbol = symbol*2 + bit()
        _require(len(output) < expected, "Excess PS2 HUFF data")
        output.append(symbol)
    _require(len(output) == expected, "Short PS2 HUFF output")
    remaining = len(blob)*8 - pos
    _require(remaining <= 8 and not (blob[-1] & ((1 << remaining)-1)),
             "Invalid PS2 HUFF padding")
    return bytes(output)


def _key(name):
    value = 0xffffffff
    for byte in name.encode("ascii"):
        value = (value*33 + byte) & 0xffffffff
    return value


def _read(root, name):
    size, digest = _INPUTS[name]
    path = root / name
    _require(path.is_file() and path.resolve().is_relative_to(root)
             and path.stat().st_size == size, f"Missing or invalid PS2 MW file {name}")
    with path.open("rb") as stream:
        data = stream.read(size+1)
    _require(len(data) == size and hashlib.sha256(data).hexdigest() == digest,
             f"Unexpected PS2 MW file identity for {name}")
    return data


def _pack(data, start, end, compressed):
    root = psdata._chunks(data, start, end)
    _require(set(root) == {0xb3310000, 0xb3320000}, "Invalid PS2 MW texture pack")
    meta = psdata._chunks(data, *root[0xb3310000])
    payload = psdata._chunks(data, *root[0xb3320000])
    kinds = {0x33310003} if compressed else {0x33310004, 0x33310005}
    _require(set(meta) == {0x33310001, 0x33310002} | kinds and 0x33320002 in payload,
             "Invalid PS2 MW texture sections")
    header = data[slice(*meta[0x33310001])]
    _require(len(header) == 124 and header[:4] == b"\x05\0\0\0", "Expected PS2 MW TPK v5")
    hashes = data[slice(*meta[0x33310002])]
    _require(0 < len(hashes) <= 4096*8 and len(hashes) % 8 == 0, "Invalid PS2 MW key table")
    keys = {}
    for i, (key, reserved) in enumerate(struct.iter_unpack("<II", hashes)):
        _require(not reserved and key not in keys, "Invalid PS2 MW key")
        keys[key] = i
    first, last = payload[0x33320002]
    first = psdata._align(first)
    _require(first < last, "Invalid PS2 MW texture data")
    return keys, meta, first, last


def _image(key, info, fmt, data, compressed):
    _require(len(info) == 124 and len(fmt) == 84 and struct.unpack_from("<I", info, 36)[0] == key,
             "PS2 MW texture ID mismatch")
    pixels, palette, size, colors, top, w, h = struct.unpack_from("<5IHH", info, 48)
    # Format 128 is an 8-bit indexed vinyl. Its alpha is independent of
    # the separate coverage mask. The lights and underbody use PSMT4.
    p4 = info[74] == 4
    _require(info[74] in (4, 8, 128) and fmt[4] == (20 if p4 else 19)
             and info[78] == 1 and fmt[23] == 1 and fmt[16:20] == info[68:72]
             and 16 <= w <= 512 and 16 <= h <= 512
             and (w, h) == (1 << info[72], 1 << info[73])
             and size == top == w*h // (2 if p4 else 1) and colors == (64 if p4 else 1024),
             "Unsupported PS2 MW GS format")
    if compressed:
        # Compressed descriptors use virtual pack offsets.
        _require(palette == pixels + size and size + colors == len(data),
                 "Invalid PS2 MW surface length")
        pixels, palette = 0, size
    _require(max(pixels+size, palette+colors) <= len(data)
             and (pixels+size <= palette or palette+colors <= pixels),
             "Invalid PS2 MW image or palette range")
    indices = psdata._indices(data[pixels:pixels+size], w, h, p4, True)
    bgra = psdata._palette(data[palette:palette+colors])
    image = Image.frombytes("P", (w, h), bytes(indices))
    image.putpalette(bytes(bgra), "BGRA")
    return image.convert("RGBA")


def _surfaces(data, names):
    top = psdata._chunks(data, 0, len(data))
    _require(set(top) == {0xb3300000}, "Expected a PS2 MW texture pack")
    keys, meta, first, last = _pack(data, *top[0xb3300000], True)
    table = data[slice(*meta[0x33310003])]
    _require(len(table) == len(keys)*24, "Invalid PS2 MW blob table size")
    result = {}
    for name in names:
        key = _key(_CAR + "_" + name)
        _require(key in keys, f"Missing PS2 MW texture {name}")
        record = struct.unpack_from("<6I", table, keys[key]*24)
        claimed, pos, size, expected, flags, reserved = record
        _require((claimed, flags, reserved) == (key, 256, 0) and 208 < expected <= _MAX_BLOB
                 and 16 <= size and first <= pos <= last-size, "Invalid PS2 MW blob record")
        blob = data[pos:pos+size]
        decode = _huff if blob.startswith(b"HUFF") else psdata._decode
        raw = decode(blob, expected)
        result[name] = _image(key, raw[-208:-84], raw[-84:], raw[:-208], True)
    return result


def _bottom(data):
    preset = data.find(b"M3GTRCAREERSTART\0")
    _require(32 <= preset <= len(data)-368 and data[preset-32:preset-20] == _CAR.encode()+b"\0"
             and struct.unpack_from("<I", data, preset+364)[0] == _key("PSRTEST"),
             "Unexpected PS2 MW career preset")
    key = _key("CARBOTTOM")
    for tag, start, end in psdata._walk(data, 0, len(data)):
        if tag != 0xb3300000:
            continue
        keys, meta, first, last = _pack(data, start, end, False)
        if key in keys:
            records = data[slice(*meta[0x33310004])]
            formats = data[slice(*meta[0x33310005])]
            _require(len(records) == len(keys)*124 and len(formats) == len(keys)*84,
                     "Invalid PS2 MW global texture tables")
            i = keys[key]
            return _image(key, records[i*124:(i+1)*124], formats[i*84:(i+1)*84],
                          data[first:last], False)
    raise ValueError("Missing PS2 MW CARBOTTOM")


def materials(root: Path) -> list[Image.Image]:
    """Return RGBA images in tools/mw_m3_pack.build serialization order."""
    root = Path(root).resolve()
    data = {name: _read(root, name) for name in _INPUTS}
    bottom = _bottom(data[_GLOBAL])
    vinyl = _surfaces(data[_VINYLS], ("PSRTEST", "PSRTEST_MASK"))
    art, mask = vinyl["PSRTEST"], vinyl["PSRTEST_MASK"].getchannel("R")
    _require(art.size == mask.size, "PS2 MW vinyl mask size mismatch")
    body = Image.composite(art, Image.new("RGBA", art.size, (186, 192, 198, 255)), mask)
    body.putalpha(255)
    names = ("MISC", "INTERIOR", "TIRE", "BADGING", "KIT00_HEADLIGHT_ON",
             "KIT00_BRAKELIGHT_OFF", "KIT00_BRAKELIGHT_ON")
    car = _surfaces(data[_TEXTURES], names)
    # Fixed paint, trim, tinted glass and metal slots in the M3GTR03 format.
    colors = ((170, 177, 187, 255), (24, 27, 30, 255), (44, 68, 86, 118),
              (142, 167, 193, 45), (86, 89, 94, 255))
    return [body, *(car[name] for name in names[:-1]),
            *(Image.new("RGBA", (4, 4), color) for color in colors),
            bottom, car["KIT00_BRAKELIGHT_ON"]]
