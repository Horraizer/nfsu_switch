"""Console menu resources, independent of console_trial and retail identity checks.

convert(source, name) returns stored bytes. packages() reads a *decoded* bank.
The resulting textures and FNGs do not imply support for PC-only layouts.
"""

import struct
from typing import NamedTuple

if __package__:
    from . import banks, psdata
else:
    import banks
    import psdata


_INGAME = "Global/INGAMEB.BUN"
_POST = "Global/InGameB.lzc"
_FRONT = "FrontEnd/FrontB.lzc"
# US PS2 raw PSMT4 images with a smaller raster than the declared UV grid.
# Name, width, height, log2 dimensions and GS transfer layout.
_REDUCED = {
    0xF8B7D771: (b"BBGTIRES", 96, 32, 7, 5, 1),
    0x91033E69: (b"CENTER_DIAL_SPEED", 40, 40, 6, 6, 0),
}


def _ps2_grid(data):
    """Expand the two known reduced surfaces before the shared PS2 converter.

    Work in indexed colour. Preserve the CLUT and replace the GS transfer
    with a linear PSMT4 raster. Neither font metrics nor glyph pixels scale.
    """
    require = banks._require
    parts = psdata._chunks(data, 8, len(data))
    require(set(parts) == {psdata._TABLES, psdata._DATA}, "expected raw PS2 menu pack")
    tables = psdata._chunks(data, *parts[psdata._TABLES])
    require(set(tables) == {psdata._HEADER, psdata._HASHES, psdata._INFO, psdata._FORMAT},
            "expected raw PS2 menu tables")
    records, stop = tables[psdata._INFO]
    formats, finish = tables[psdata._FORMAT]
    count, extra = divmod(stop - records, 124)
    require(0 < count <= 4096 and not extra and finish - formats == count * 84,
            "inconsistent PS2 menu records")
    start, end = parts[psdata._DATA]
    base = psdata._align(start)
    spans = []
    reduced = []
    for i in range(count):
        rec, fmt = records + i * 124, formats + i * 84
        key = banks._u32(data, rec + 36)
        off, pal, size, colors, top = struct.unpack_from("<5I", data, rec + 48)
        spans.append((off, off + size))
        if colors:
            spans.append((pal, pal + colors))
        if key in _REDUCED:
            name, w, h, a, b, swizzle = _REDUCED[key]
            require(psdata._string(data[rec+12:rec+36]) == name
                    and struct.unpack_from("<HHBBB", data, rec+68) == (w, h, a, b, 4)
                    and data[fmt+16:fmt+20] == data[rec+68:rec+72]
                    and data[fmt+23] == swizzle and data[fmt+4] == 20
                    and size == top == w * h // 2 and colors == 64,
                    "unrecognized reduced PS2 menu image")
            reduced.append((rec, fmt, base + off, size, w, h, 1 << a, 1 << b, swizzle))
    if not reduced:
        return data
    spans.sort()
    require(end == len(data) and spans[-1][1] <= end - base
            and all(x[1] <= y[0] for x, y in zip(spans, spans[1:])),
            "invalid PS2 menu data extent")
    out = bytearray(data)
    for rec, fmt, at, size, w, h, tw, th, swizzle in reduced:
        pixels = psdata._indices(data[at:at+size], w, h, True, swizzle)
        grid = psdata._resize_hud(pixels, w, h, tw, th)
        struct.pack_into("<I", out, rec+48, len(out) - base)
        for field in (56, 64):
            struct.pack_into("<I", out, rec+field, len(grid) // 2)
        for field in (rec+68, fmt+16):
            struct.pack_into("<HH", out, field, tw, th)
        out[fmt+23] = 0
        out.extend(lo | (hi << 4) for lo, hi in zip(grid[::2], grid[1::2]))
    struct.pack_into("<I", out, 4, len(out) - 8)
    struct.pack_into("<I", out, start - 4, len(out) - start)
    return bytes(out)


def _ps2_bank(image):
    # psdata emits absolute JDLZ addresses. The normalized gameplay bank is
    # the reference for every other chunk's offset, including FNTF records.
    out = bytearray(image)
    found = False
    local_fonts = {}
    for kind, body in banks._chunks(image):
        if kind == banks._FONT and body[512:516] == b"FNTS":
            name, normalized = banks._font(body)
            local_fonts[banks._key(name)] = (name, normalized)
    if local_fonts:
        # FrontB carries two additional fonts outside the shared atlas.
        # Verify every glyph fits its exact source texture before translation.
        matches = list(banks._textures(banks._one(image, banks._PACK), local_fonts))
        banks._require(sorted(m[0] for m in matches) == sorted(local_fonts),
                       "missing or repeated PS2 menu font texture")
    for kind, start, end in psdata._walk(image, 0, len(image)):
        if kind == banks._FONT and image[start+512:start+516] == b"FNTS":
            out[start:end] = local_fonts[banks._key(banks._label(image[start:start+256]))][1]
        if kind != banks._PACK:
            continue
        found = True
        at = start - 8
        banks._require(at % 128 == 0, "unaligned PS2 menu pack")
        pack = psdata._pack(_ps2_grid(image[at:end]), at)
        size = banks._u32(pack, 4) + 8
        gap = end - at - size
        banks._require(gap == 0 or gap >= 8, "PS2 menu pack exceeds original slot")
        out[at:end] = pack[:size] + (banks._chunk(0, bytes(gap - 8)) if gap else b"")
    banks._require(found, "missing PS2 menu texture pack")
    return bytes(out)


def convert(source, name):
    """Adapt a mixed menu bank. Use JDLZ on disk for both .lzc paths."""
    key = name.replace("\\", "/").lower()
    if key in ("languages/english.bin", "languages/languagetextures.bin"):
        return banks.convert(source, name)
    post = key == _POST.lower()
    if post:
        stored = source.read(_POST)
        banks._require(stored.startswith(b"JDLZ") and banks._image(stored) == source.read(_INGAME),
                       "InGameB.lzc does not match INGAMEB.BUN")
        key = _INGAME.lower()
    bank = next((n for n in banks._BANKS if n.lower() == key), None)
    if bank is None:
        raise ValueError("unsupported menu bank " + name)
    adapter = banks._texture_converter(source)
    if adapter is psdata.convert_textures:
        image = _ps2_bank(banks.convert(source, bank))
    else:
        image = banks.convert(source, bank, texture_converter=adapter)
        if bank == _INGAME and source.edition == "GameCube USA GNDE69":
            if __package__:
                from . import gscene
            else:
                import gscene
            image = gscene.bank(image)
    return bytes(psdata._encode(image)) if post or bank == _FRONT else image


class Package(NamedTuple):
    """offset points at the JDLZ or FEn header within the decoded bank."""
    name: str
    offset: int
    compressed: bool
    objects: tuple
    language_keys: frozenset


def _tag(code):
    return int.from_bytes(code, "little")


def _package(data, offset, compressed):
    require = banks._require
    require(len(data) >= 8 and data[:4] == b"FEn\xe7" and banks._u32(data, 4) == len(data)-8,
            "invalid FEng package")
    header = banks._one(data[8:], _tag(b"PkHd"))
    require(len(header) >= 24, "short FEng header")
    length = banks._u32(header, 16)
    require(1 < length <= len(header)-24, "invalid FEng name extent")
    name = psdata._string(header[24:24+length]).decode("ascii")
    names, keys = [], set()
    for kind, body in banks._chunks(banks._one(data[8:], _tag(b"Obj\xcc"))):
        if kind != _tag(b"FOb\xea"):
            continue
        fields = banks._one(body, _tag(b"ObjD"))
        pos = 0
        label = None
        while pos < len(fields):
            require(pos+4 <= len(fields), "short FEng field")
            tag, count = struct.unpack_from("<2sH", fields, pos)
            pos += 4
            require(pos+count <= len(fields), "truncated FEng field")
            if tag == b"On":
                require(label is None, "duplicate object name")
                label = fields[pos:pos+count].split(b"\0", 1)[0].decode("ascii")
            elif tag == b"SH":
                require(count == 4, "invalid FEng language key")
                key = banks._u32(fields, pos)
                if key != 0xFFFFFFFF:
                    keys.add(key)
            pos += count
        require(label is not None, "missing FEng object name")
        names.append(label)
    return Package(name, offset, compressed, tuple(names), frozenset(keys))


def packages(image):
    """Enumerate raw, compressed and nested compressed FNG records by chunk."""
    require = banks._require
    for kind, start, end in psdata._walk(image, 0, len(image)):
        if kind == 0x30203:
            if image[start:start+4] == b"FEn\xe7":
                yield _package(image[start:end], start, False)
                continue
            require(end-start >= 8 and banks._u32(image, start) == 0x30210
                    and banks._u32(image, start+4) == end-start-8, "invalid nested FNG")
            start += 8
        elif kind != 0x30210:
            continue
        pos = start + 4
        require(pos+16 <= end and image[pos:pos+4] == b"JDLZ", "missing compressed FNG")
        stop = pos + banks._u32(image, pos+12)
        require(0 <= end-stop <= 3 and not any(image[stop:end]), "invalid compressed FNG extent")
        # Several FNG payloads allow three trailing bytes within JDLZ.
        size = banks._u32(image, pos+8)
        require(0 < size <= 16 << 20, "invalid FNG image length")
        yield _package(psdata._decode(image[pos:stop], size), pos, True)
