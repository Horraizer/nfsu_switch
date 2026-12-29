"""Convert local Underground console banks for the engine's existing readers.

The input is a console_source.Source. No filesystem writes or PC donor data.
Conversion does not satisfy hard-coded PC retail identity checks.
"""

import struct

_TEXT = 0x39000
_FONT = 0x30201
_CAREER = 0x80034A00
_EVENTS = 0x34A02
_PACK = 0xB3300000
_INDEX = 0xB3310000
_PIXELS = 0x33320001
_LIMIT = 32 << 20
_ENGLISH = "Languages/LANGUAGE_ENGLISH.BIN"
_BANKS = {
    "Global/GLOBALA.BUN": ("conduitmditc_tt21i",),
    "Global/GLOBALB.BUN": ("font_arial", "conduitmditc_tt14i", "lcd_let48"),
    "FrontEnd/FrontB.lzc": ("font_arial12", "font_impact36"),
    "Global/INGAMEB.BUN": ("font_conduitmditctt38bi",),
}
# FrontB has two local fonts, one with a scaled GameCube texture. Keep
# these with their authored presentation objects, outside the HUD atlas.
_LANG_BANKS = ("Global/GLOBALA.BUN", "Global/GLOBALB.BUN", "Global/INGAMEB.BUN")


def _u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def _require(valid, message):
    if not valid:
        raise ValueError(message)


def _chunk(kind, body):
    return struct.pack("<II", kind, len(body)) + body


def _chunks(data):
    at = 0
    while at < len(data):
        _require(len(data) - at >= 8, "truncated bank header")
        kind, size = struct.unpack_from("<II", data, at)
        end = at + 8 + size
        _require(end <= len(data), "truncated bank chunk")
        yield kind, data[at + 8:end]
        at = end


def _one(data, kind):
    parts = [v for k, v in _chunks(data) if k == kind]
    _require(len(parts) == 1, "expected one chunk %08X" % kind)
    return parts[0]


def _image(data):
    """Expand FrontB.lzc. Back-references overlap within a token."""
    _require(0 < len(data) <= _LIMIT, "invalid stored bank size")
    if not data.startswith(b"JDLZ"):
        return data
    _require(len(data) >= 16 and data[4:8] == b"\x02\x10\0\0", "bad JDLZ header")
    size, stored = struct.unpack_from("<II", data, 8)
    _require(stored == len(data) and 0 < size <= _LIMIT, "bad JDLZ size")
    result = bytearray()
    pos, flags, modes = 16, 1, 1

    def byte():
        nonlocal pos
        if pos >= len(data):
            raise ValueError("truncated JDLZ stream")
        pos += 1
        return data[pos - 1]

    while len(result) < size:
        if flags == 1:
            flags = byte() | 256
        if modes == 1:
            modes = byte() | 256
        if flags & 1:
            a, b = byte(), byte()
            if modes & 1:
                length, distance = ((a & 240) << 4 | b) + 3, (a & 15) + 1
            else:
                length, distance = (a & 31) + 3, ((a & 224) << 3 | b) + 17
            modes >>= 1
            _require(distance <= len(result) and length <= size - len(result),
                     "invalid JDLZ back-reference")
            pos0 = len(result) - distance
            run = result[pos0:pos0 + length]
            result.extend((run * ((length + len(run) - 1) // len(run)))[:length])
        else:
            result.append(byte())
        flags >>= 1
    # FrontB can retain one or two unused bytes at the end.
    _require(len(data) - pos <= 2, "trailing JDLZ data")
    return bytes(result)


def normalize_text(data):
    """Preserve every key and original single-byte character of the English bank."""
    _require(12 <= len(data) <= _LIMIT and _u32(data, 0) == _TEXT
             and _u32(data, 4) == len(data) - 8, "bad language chunk")
    count = _u32(data, 8)
    start = 12 + count * 8
    _require(0 < count <= 65536 and start < len(data) and not len(data) % 2,
             "bad language directory")
    # Here the English data contains widened bytes, including sign-extended
    # CP1252 bytes. No replacement, transliteration or invented missing labels.
    chars = data[start::2]
    high = data[start + 1::2]
    _require(chars.endswith(b"\0") and all(h == 0 or (h == 255 and c >= 128)
                                         for c, h in zip(chars, high)),
             "unsupported wide language code unit or missing terminator")
    _require(chars.startswith(b"ENGLISH\0"), "expected original English bank")
    index = bytearray()
    previous = -1
    for key, offset in struct.iter_unpack("<II", data[12:start]):
        _require(key > previous and not offset % 2 and offset // 2 < len(chars)
                 and (not offset or chars[offset // 2 - 1] == 0),
                 "invalid language key order or string offset")
        previous = key
        index.extend(struct.pack("<II", key, offset // 2))
    header = struct.pack("<IIII", 0, count, 16, 16 + len(index))
    return _chunk(_TEXT, header + index + chars + bytes(-len(chars) % 4))


def _label(raw):
    name, end, _ = raw.partition(b"\0")
    _require(name and end and name.isascii(), "invalid font label")
    return name.decode("ascii")


def _font(body):
    """Translate the font directory, glyphs and kerning read by decode_lap_hud_fntf."""
    _require(len(body) >= 640, "short font")
    name = _label(body[:256])
    _require(name == _label(body[256:512]), "unexpected font texture name")
    buf = bytearray(body[512:])
    magic = bytes(buf[:4])
    _require(magic in (b"FNTG", b"FNTX", b"FNTS"), "unknown console font")
    buf[:4] = b"FNTF"
    gamecube = magic == b"FNTG"
    if gamecube:
        # The top-level bank and the pair count are little-endian even here.
        for pos in (4, 12, *range(20, 128, 4)):
            buf[pos:pos+4] = buf[pos:pos+4][::-1]
        for pos in (8, 10):
            buf[pos:pos+2] = buf[pos:pos+2][::-1]
    count = struct.unpack_from("<H", buf, 10)[0]
    glyph, kern = struct.unpack_from("<II", buf, 20)
    end = glyph + 16 * count
    _require(count and 128 <= glyph and end <= len(buf) and _u32(buf, 12) & 0x40000
             and buf[18] + buf[19], "invalid font glyph directory")
    pairs = 0
    if kern:
        _require(end <= kern <= len(buf) - 4, "invalid kerning offset")
        pairs = _u32(buf, kern)
        _require(pairs <= (len(buf) - kern - 4) // 4, "invalid kerning count")
        if gamecube:
            for pos in range(kern + 4, kern + 4 + pairs * 4, 4):
                buf[pos:pos+2] = buf[pos:pos+2][::-1]
    codes = set()
    for pos in range(glyph, end, 16):
        if gamecube:
            for relative in (0, 4, 6, 12, 14):
                at = pos + relative
                buf[at:at+2] = buf[at:at+2][::-1]
        code = struct.unpack_from("<H", buf, pos)[0]
        _require(code not in codes, "duplicate font glyph")
        codes.add(code)
        length = buf[pos + 11]
        if length:
            first = struct.unpack_from("<H", buf, pos + 12)[0]
            _require(first + length <= pairs, "invalid glyph kerning range")
    return name, body[:512] + bytes(buf)


def _bank(source, name):
    data = _image(source.read(name))
    items = list(_chunks(data))
    fonts = [_font(v) for k, v in items if k == _FONT]
    _require(tuple(key for key, _ in fonts) == _BANKS[name], "unexpected fonts in " + name)
    return items, fonts


def language(source):
    """Build Languages/English.bin with text and shared UI and race fonts."""
    text = normalize_text(source.read(_ENGLISH))
    return text + b"".join(_chunk(_FONT, font) for name in _LANG_BANKS
                           for _, font in _bank(source, name)[1])


def _events(data):
    # 116 records in the USA builds. Each rival has an 8-byte name followed
    # by the preset hash and 12 bytes of tuning. The engine expects 12+4+12.
    _require(len(data) == 116 * 320, "unexpected console race table")
    result = bytearray()
    seen = set()
    for at in range(0, len(data), 320):
        row = data[at:at+320]
        number = _u32(row, 0)
        _require(number not in seen and _u32(row, 284) <= 3, "invalid console race row")
        seen.add(number)
        result.extend(row[:212])
        for pos in (212, 236, 260):
            result.extend(row[pos:pos+8])
            result.extend(bytes(4))
            result.extend(row[pos+8:pos+24])
        result.extend(row[284:])
    return bytes(result)


def _aligned(chunk, original_size):
    """Maintain the file offsets of following chunks modulo 128."""
    gap = (original_size - len(chunk)) % 128
    if not gap:
        return chunk
    if gap < 8:
        gap += 128
    return chunk + _chunk(0, bytes(gap - 8))


def _career(body):
    entries = list(_chunks(body))
    _require(sum(k == _EVENTS for k, _ in entries) == 1, "missing or duplicate event table")
    return b"".join(_chunk(k, _events(v) if k == _EVENTS else v) for k, v in entries)


def normalize_bank(source, name, *, texture_converter=None):
    """Return a raw bank. Embedded TPKs stay native unless a converter is supplied."""
    items, fonts = _bank(source, name)
    if name == "FrontEnd/FrontB.lzc":
        _require(sum(k == _CAREER for k, _ in items) == 1, "missing or duplicate career bank")
    if name == "Global/GLOBALB.BUN":
        for key, size in ((0x34201, 7812), (0x34600, 112568), (0x80034602, 303992)):
            _require([len(v) for k, v in items if k == key] == [size], "bad GLOBALB gameplay table")
    out = bytearray()
    records = iter(fonts)
    for key, body in items:
        if key == _FONT and name in _LANG_BANKS:
            body = next(records)[1]
        if key == _CAREER:
            out.extend(_aligned(_chunk(key, _career(body)), len(body) + 8))
        elif key == _PACK and texture_converter is not None:
            _require(len(out) % 128 == 0, "unaligned embedded texture pack")
            converted = texture_converter(_chunk(key, body))
            _validate_pack(converted)
            out.extend(_aligned(converted, len(body) + 8))
        else:
            out.extend(_chunk(key, body))
    return bytes(out)


def _bin_hash(name):
    h = 0xFFFFFFFF
    for c in name.encode("ascii"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


def _key(name):
    return _bin_hash(name.upper())


def _textures(body, fonts):
    """Select only matching records from a console raw pack, keeping original pixels."""
    directory = _one(body, _INDEX)
    header = _one(directory, 0x33310001)
    hashes = _one(directory, 0x33310002)
    info = _one(directory, 0x33310004)
    formats = _one(directory, 0x33310005)
    pixels = _one(body, _PIXELS)
    _require(len(header) == 124 and _u32(header, 0) == 3
             and pixels.startswith(b"\x11" * 120), "bad raw font texture pack")
    _require(not any(k == 0x33310003 for k, _ in _chunks(directory)),
             "compressed console font pack unsupported")
    count = len(hashes) // 8
    _require(0 < count <= 4096 and len(hashes) == count * 8 and len(info) == count * 124
             and len(formats) in (count * 60, count * 84), "bad font texture directory")
    stride = len(formats) // count
    pixels = pixels[120:]
    for j in range(count):
        key, reserved = struct.unpack_from("<II", hashes, 8 * j)
        if key not in fonts:
            continue
        rec = info[124 * j:124 * (j + 1)]
        name, font = fonts[key]
        _require(not reserved and key == _u32(rec, 36)
                 and _label(rec[12:36]).lower() == name, "wrong font texture binding")
        offset, palette, size, pal_size, top, width, height = struct.unpack_from("<5IHH", rec, 48)
        _require(0 < top <= size and offset + size <= len(pixels)
                 and (not pal_size or palette + pal_size <= len(pixels)),
                 "font texture outside data")
        start = 512 + _u32(font, 532)
        glyphs = struct.unpack_from("<H", font, 522)[0]
        for at in range(start, start + 16 * glyphs, 16):
            w, h, x, y = struct.unpack_from("<BBHH", font, at + 2)
            _require(x + w <= width and y + h <= height, "font glyph outside atlas")
        yield (key, header, rec, formats[stride * j:stride * (j + 1)],
               pixels[offset:offset+size], pixels[palette:palette+pal_size])


def font_pack(source):
    """Collect the actual console language atlases into a single raw TPK root.

    This intermediate root still needs the platform's texture converter.
    Keeping palettes and mip chains in the console format avoids a second
    implementation of the image codecs.
    """
    records = {}
    for name in _LANG_BANKS:
        items, fonts = _bank(source, name)
        wanted = {_key(n): (n, body) for n, body in fonts}
        seen = set()
        for kind, body in items:
            if kind != _PACK:
                continue
            for key, header, rec, fmt, raw, palette in _textures(body, wanted):
                _require(key not in records, "duplicate font texture")
                records[key] = (header, rec, fmt, raw, palette)
                seen.add(key)
        _require(seen == wanted.keys(), "missing font texture in " + name)
    _require(len({len(row[2]) for row in records.values()}) == 1, "mixed texture platforms")
    hashes, info, formats, data = bytearray(), bytearray(), bytearray(), bytearray()
    # Preserve an actual source header. No synthetic image or name binding.
    header = records[_key("conduitmditc_tt14i")][0]
    for key in sorted(records):
        _, rec, fmt, raw, palette = records[key]
        hashes.extend(struct.pack("<II", key, 0))
        formats.extend(fmt)
        data.extend(bytes(-len(data) % 128))
        offset = len(data)
        data.extend(raw)
        pal_at = 0xFFFFFFFF
        if palette:
            data.extend(bytes(-len(data) % 128))
            pal_at = len(data)
            data.extend(palette)
        info.extend(rec[:48] + struct.pack("<II", offset, pal_at) + rec[56:])
    tables = (_chunk(0x33310001, header) + _chunk(0x33310002, hashes)
              + _chunk(0x33310004, info) + _chunk(0x33310005, formats))
    root = _chunk(0, b"") + _chunk(_INDEX, tables)
    root += _chunk(0, bytes(-(len(root) + 16) % 128))
    return _chunk(_PACK, root + _chunk(_PIXELS, b"\x11" * 120 + data))


def _validate_pack(data, *, standalone=False):
    _require(8 <= len(data) <= _LIMIT and _u32(data, 0) == _PACK and _u32(data, 4) == len(data) - 8,
             "expected one engine texture pack")
    index = _one(data[8:], _INDEX)
    _one(data[8:], 0xB3320000)
    count, remainder = divmod(len(_one(index, 0x33310002)), 8)
    _require(count and not remainder and len(_one(index, 0x33310005)) == count * 32
             and len(_one(index, 0x33310004)) == count * 124, "wrong engine texture table size")
    if standalone:
        keys = [_key(n) for bank in _LANG_BANKS for n in _BANKS[bank]]
        found = [k for k, _ in struct.iter_unpack("<II", _one(index, 0x33310002))]
        _require(sorted(found) == sorted(keys), "converted font texture keys changed")
    else:
        _require(not any(k == 0x33310003 for k, _ in _chunks(index)),
                 "standalone compressed texture offsets cannot be embedded")


def _literals(data):
    """One valid literal-only JDLZ stream. Payload bytes are unmodified."""
    tokens = bytearray(len(data) + (len(data) + 7) // 8)
    for i in range(8):
        tokens[i + 1::9] = data[i::8]
    tokens.insert(1, 0)  # first back-reference mode mask
    return b"JDLZ\x02\x10\0\0" + struct.pack("<II", len(data), len(tokens) + 16) + tokens


def _standalone_atlas(data):
    """Make a standalone engine pack, including the JDLZ directory.

    HUD copies call decode_level without a palette, so P8 textures need
    actual BGRA pixels. The platform adapter has already linearized the
    indices and translated its console palette into engine order.
    """
    _require(8 <= len(data) <= _LIMIT, "invalid converted font pack length")
    end = 8 + _u32(data, 4)
    _require(data[end:] in (b"", _chunk(0, bytes(4096))), "unexpected font pack trailer")
    data = data[:end]
    _validate_pack(data, standalone=True)
    root = data[8:]
    index = _one(root, _INDEX)
    header = _one(index, 0x33310001)
    hashes = _one(index, 0x33310002)
    info = bytearray(_one(index, 0x33310004))
    formats = bytearray(_one(index, 0x33310005))
    count = len(hashes) // 8
    _require(len(header) == 124 and _u32(header, 0) in (3, 4), "invalid font pack header")
    # Preserve the source pack name and path. Version 3 lacks a path hash.
    path_hash = _bin_hash(_label(header[32:96]))
    header = struct.pack("<I28s64sI24x", 4, header[4:32], header[32:96], path_hash)
    packed = any(k == 0x33310003 for k, _ in _chunks(index))
    if packed:
        blobs = _one(index, 0x33310003)
        _require(len(blobs) == 20 * count, "bad font blob directory")
    else:
        section = _one(root, 0xB3320000)
        raw = _one(section, 0x33320002)
        # The converted data chunk is the last child of the last container.
        _require(root.endswith(section) and section.endswith(raw), "unexpected raw atlas layout")
        start = len(data) - len(raw)
        base = (start + 127) & ~127
        _require(data[start:base] == b"\x11" * (base - start), "invalid raw atlas padding")

    # The metadata size determines the absolute addresses of all five blobs.
    meta_size = 5 * 8 + len(header) + count * (8 + 20 + 124 + 32)
    section_at = (24 + meta_size + 8 + 127) & ~127
    body, entries = bytearray(), bytearray()
    virtual = 0
    for i, (key, reserved) in enumerate(struct.iter_unpack("<II", hashes)):
        rec, fmt = 124 * i, 32 * i
        _require(not reserved and key == _u32(info, rec + 36), "bad font texture key")
        offset, pal, size, colors, top, w, h = struct.unpack_from("<5IHH", info, rec + 48)
        _require(0 < w <= 512 and 0 < h <= 512 and 0 < top <= size <= 2 << 20,
                 "invalid font texture extent")
        if packed:
            claim, pos, length, flags, unused = struct.unpack_from("<5I", blobs, 20 * i)
            _require((claim, flags, unused) == (key, 256, 0) and pos + length <= len(data)
                     and data[pos:pos+4] == b"JDLZ", "invalid font blob")
            decoded = _image(data[pos:pos+length])
            pixels = decoded[:size]
            palette = decoded[pal-offset:pal-offset+colors] if colors and pal >= offset else b""
        else:
            pixels = data[base+offset:base+offset+size]
            palette = data[base+pal:base+pal+colors] if colors else b""
        _require(len(pixels) == size and len(palette) == colors, "truncated font pixels")
        if colors:
            _require(colors == 1024 and _u32(formats, fmt + 20) == 41 and w * h == top == size
                     and info[rec + 78] == 1, "unsupported indexed font")
            colors_bgra = [palette[j:j+4] for j in range(0, 1024, 4)]
            pixels = b"".join(map(colors_bgra.__getitem__, pixels))
            top = len(pixels)
            info[rec + 74:rec + 78] = b"\x20\0\0\0"
            struct.pack_into("<I", formats, fmt + 20, 21)
        else:
            _require(_u32(formats, fmt + 20) == 0x33545844 and info[rec + 74] == 0x24,
                     "expected Xbox DXT3 font")
        struct.pack_into("<5I", info, rec + 48, virtual, 0xFFFFFFFF, len(pixels), 0, top)
        virtual += (len(pixels) + 127) & ~127
        blob = _literals(pixels)
        entries.extend(struct.pack("<5I", key, section_at + 256 + len(body), len(blob), 256, 0))
        body.extend(blob)
    body.extend(bytes(-len(body) % 4))
    tables = (_chunk(0x33310001, header) + _chunk(0x33310002, hashes)
              + _chunk(0x33310003, entries) + _chunk(0x33310004, info) + _chunk(0x33310005, formats))
    prefix = _chunk(0, b"") + _chunk(_INDEX, tables) + _chunk(0, bytes(section_at - 32 - len(tables)))
    container = (_chunk(_PIXELS, struct.pack("<6I", 0, 0, 1, _u32(header, 96), 0, 0))
                 + _chunk(0, bytes(80)) + _chunk(0x33320002, b"\x11" * 120 + body))
    return _chunk(_PACK, prefix + _chunk(0xB3320000, container))


def _texture_converter(source):
    import importlib
    adapters = {
        "Original Xbox 45410047": ("xtex", "convert"),
        "GameCube USA GNDE69": ("gtex", "convert"),
        "PlayStation 2 USA SLUS_208.11": ("psdata", "convert_textures"),
    }
    choice = adapters.get(getattr(source, "edition", None))
    if not choice:
        raise ValueError("LanguageTextures.bin requires a console texture converter")
    name, entry = choice
    try:
        path = "." + name if __package__ else name
        module = importlib.import_module(path, __package__)
    except ImportError as exc:
        raise ValueError("Cannot load font texture converter " + name + ": " + str(exc)) from exc
    return getattr(module, entry)


def convert(source, name, *, texture_converter=None):
    """Return bytes for one supported engine path. Caller controls placement.

    Supply xtex.convert, gtex.convert or psdata.convert_textures to convert a
    font pack. For mixed art banks only a raw-to-raw converter can be embedded.
    """
    path = name.replace("\\", "/").lower()
    if path == "languages/english.bin":
        return language(source)
    if path == _ENGLISH.lower():
        data = source.read(_ENGLISH)
        normalize_text(data)
        return data
    if path == "languages/languagetextures.bin":
        if texture_converter is None:
            texture_converter = _texture_converter(source)
        return _standalone_atlas(texture_converter(font_pack(source)))
    for bank in _BANKS:
        if path == bank.lower():
            return normalize_bank(source, bank, texture_converter=texture_converter)
    raise ValueError("unsupported console bank: " + name)
