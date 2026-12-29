"""Adapt PS2 USA standalone textures and the FrontB event/texture tables.

Use convert(console_source.open_source(path), logical_name) for ISO input.
No PC files, game binaries or external programs are required.
"""
import re
import struct

_ROOT = 0xB3300000
_TABLES = 0xB3310000
_HEADER, _HASHES, _BLOBS, _INFO, _FORMAT = range(0x33310001, 0x33310006)
_DATA = 0x33320001
_JDLZ = b"JDLZ\x02\x10\0\0"
# No pattern follows the run, so backtracking cannot change its endpoint.
# Possessive repetition avoids keeping a retry position per repeated texel.
_RUN = re.compile(rb"(.)\1{3,}+", re.DOTALL)
_LOW = bytes(i & 15 for i in range(256))
_HIGH = bytes(i >> 4 for i in range(256))


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _align(n):
    return (n + 127) & ~127


def _walk(data, start, end):
    count = 0
    while start < end:
        count += 1
        _require(count <= 4096, "Excessive PS2 chunk count")
        _require(end - start >= 8, "Truncated PS2 chunk header")
        kind, size = struct.unpack_from("<II", data, start)
        start += 8
        _require(size <= end - start, "PS2 chunk exceeds its parent")
        yield kind, start, start + size
        start += size


def _chunks(data, start, end):
    """Return non-padding ids and their payload spans. No nested search."""
    items = {}
    for kind, start, stop in _walk(data, start, end):
        if kind:
            _require(kind not in items, f"Repeated chunk {kind:08X}")
            items[kind] = start, stop
    return items


def _chunk(kind, payload):
    return struct.pack("<II", kind, len(payload)) + payload


def _string(field):
    value, sep, tail = field.partition(b"\0")
    _require(value and sep and not any(tail) and all(32 <= c <= 126 for c in value),
             "Invalid PS2 texture name or path")
    return value


def _pack_header(header):
    _require(len(header) == 124 and struct.unpack_from("<I", header)[0] == 3,
             "Expected a PS2 version 3 texture header")
    name = _string(header[4:36])
    path = _string(header[36:100])
    _require(len(name) < 28, "Pack name too long for native header")
    key = 0xFFFFFFFF
    for c in path:
        key = (key * 33 + c) & 0xFFFFFFFF
    return struct.pack("<I28s64sI24x", 4, name, path, key), key


def _decode(blob, expected):
    # As in src/texture.cpp, the second flag register advances only on matches.
    _require(len(blob) >= 16 and blob[:8] == _JDLZ and
             struct.unpack_from("<II", blob, 8) == (expected, len(blob)),
             "Invalid PS2 JDLZ header or size")
    out = bytearray()
    pos, flags, modes = 16, 1, 1
    try:
        while len(out) < expected:
            if flags == 1:
                flags = blob[pos] | 256
                pos += 1
            if modes == 1:
                modes = blob[pos] | 256
                pos += 1
            if flags & 1:
                a, b = blob[pos], blob[pos + 1]
                pos += 2
                if modes & 1:
                    length = ((a & 240) << 4 | b) + 3
                    distance = (a & 15) + 1
                else:
                    length = (a & 31) + 3
                    distance = ((a & 224) << 3 | b) + 17
                modes >>= 1
                _require(distance <= len(out) and length <= expected - len(out),
                         "Invalid PS2 JDLZ match")
                start = len(out) - distance
                if distance >= length:
                    out.extend(out[start:start + length])
                else:
                    out.extend((out[start:] * ((length + distance - 1) // distance))[:length])
            else:
                out.append(blob[pos])
                pos += 1
            flags >>= 1
    except IndexError as error:
        raise ValueError("Truncated PS2 JDLZ stream") from error
    _require(len(blob) - pos <= 3, "Excess PS2 JDLZ trailing bytes")
    return bytes(out)


def _tokens(data):
    # A literal is a byte. Larger integers represent a distance-1 run.
    pos = 0
    for match in _RUN.finditer(data):
        yield from data[pos:match.start() + 1]
        pos = match.start() + 1
        while match.end() - pos >= 3:
            length = min(4098, match.end() - pos)
            yield 256 + length - 3
            pos += length
    yield from data[pos:]


def _encode(data):
    """JDLZ with literals and short-distance matches for solid areas."""
    out = bytearray(_JDLZ + struct.pack("<II", len(data), 0))
    modes_left = 0
    for n, token in enumerate(_tokens(data)):
        if not n % 8:
            flag = len(out)
            out.append(0)
        if not modes_left:
            out.append(255)
            modes_left = 8
        if token < 256:
            out.append(token)
        else:
            modes_left -= 1
            out[flag] |= 1 << (n % 8)
            value = token - 256
            out.extend(((value >> 8) << 4, value & 255))
    struct.pack_into("<I", out, 12, len(out))
    return out


def _indices(pixels, width, height, p4, swizzled):
    if p4:
        expanded = bytearray(len(pixels) * 2)
        expanded[::2] = pixels.translate(_LOW)
        expanded[1::2] = pixels.translate(_HIGH)
        pixels = expanded
    if not swizzled:
        return pixels
    # Four logical rows share two transfer rows. PSMT4 interleaves
    # low/high nibbles for the row pairs. After expansion each 32-pixel
    # PSMT4 block is two 16-pixel groups with the same lanes as PSMT8.
    # Choosing eight lanes per group interlaces the two halves of glyphs.
    lanes = 4
    block = lanes * 4
    _require(width % (32 if p4 else 16) == 0 and height % 4 == 0,
             "Invalid GS transfer dimensions")
    out = bytearray(width * height)
    if len(pixels) < len(out):
        # Pack readers validate the extent before this call. Keep the original
        # byte-slice behavior for partial buffers, which cannot be cast to words.
        for y in range(height):
            row = y * width
            base = ((y & ~3) + 2 * (y & 1)) * width
            swap = ((y + 2) & 4)
            for x in range(block):
                lane = (x // 8) * 2 + ((y >> 1) & 1)
                start = base + ((x & 7) ^ swap) * lanes + lane
                out[row + x:row + width:block] = pixels[start:base + 2 * width:2 * block]
        return out
    # Gathering one lane gives eight adjacent indices per block. Copy the
    # two groups of four as opaque words. No numeric byte order conversion.
    # Byte slices are contiguous even if the caller supplied a strided view.
    pixels = bytes(pixels)
    words = memoryview(out).cast("I")
    stride = width // 4
    for y in range(height):
        row = words[y * stride:(y + 1) * stride]
        base = ((y & ~3) + 2 * (y & 1)) * width
        swap = ((y + 2) & 4) >> 2
        for pair in range(0, lanes, 2):
            lane = pair + ((y >> 1) & 1)
            groups = memoryview(pixels[base + lane:base + 2 * width:lanes]).cast("I")
            row[pair::lanes] = groups[swap::2]
            row[pair + 1::lanes] = groups[1 - swap::2]
    return out


def _palette(clut):
    # CSM1 swaps address bits 3 and 4 for the 256-colour CLUT.
    out = bytearray(1024)
    for i, (r, g, b, a) in enumerate(struct.iter_unpack("4B", clut)):
        slot = i if len(clut) == 64 else (i & ~24) | ((i & 8) << 1) | ((i & 16) >> 1)
        struct.pack_into("4B", out, slot * 4, b, g, r, min(255, a * 2))
    return out


def _resize_hud(indices, w, h, target_w, target_h):
    # The US PS2 HUD stores reduced gauges over the full normalized UV range.
    # Sample pixel centers. Interpolation of palette indices would mix colours.
    xs = [(2 * x + 1) * w // (2 * target_w) for x in range(target_w)]
    return bytes(indices[((2 * y + 1) * h // (2 * target_h)) * w + x]
                 for y in range(target_h) for x in xs)


def _texture(data, bounds, info, fmt, blob, key, spans, hud=False):
    width, height = struct.unpack_from("<HH", info, 68)
    code = info[74]
    p4 = code == 4
    _require(code in (4, 8, 32, 128, 129) and fmt[4] == {4: 20, 32: 0}.get(code, 19)
             and fmt[23] in (0, 1) and fmt[16:20] == info[68:72],
             "Unrecognized PS2 GS format")
    target_w, target_h = 1 << info[72], 1 << info[73]
    reduced = (width, height) != (target_w, target_h)
    gauge = (hud and code == 8 and blob and width % 8 == height % 8 == 0
             and target_w in (128, 256) and target_h == 64
             and target_w // 2 < width <= target_w and target_h // 2 < height <= target_h)
    _require(8 <= width <= 512 and 8 <= height <= 512 and info[78] == 1 and
             (not reduced or gauge),
             f"Unsupported dimensions {width}x{height} or mip count {info[78]}")
    offset, palette, size, colors, top = struct.unpack_from("<5I", info, 48)
    count = width * height
    start, end = bounds
    if code == 32:
        # The FrontB environment map uses a linear GS PSMCT32 surface.
        _require(not blob and not fmt[23] and not colors and palette == 0xFFFFFFFF
                 and size == top == count * 4 and offset + size <= end - start,
                 "Unsupported PS2 direct-colour image")
        spans.append((offset, offset + size))
        pixels = bytearray(data[start + offset:start + offset + size])
        pixels[::4], pixels[2::4] = pixels[2::4], pixels[::4]
        pixels[3::4] = bytes(min(255, a * 2) for a in pixels[3::4])
        return _encode(pixels)
    _require(size == top == count // (2 if p4 else 1) and colors == (64 if p4 else 1024),
             "Wrong PS2 image or palette size")
    if blob:
        claimed, addr, length, flags, reserved = struct.unpack("<5I", blob)
        gap = size if reduced else _align(size)
        _require((claimed, flags, reserved) == (key, 256, 0) and
                 start <= addr <= end - length and palette - offset == gap,
                 "Invalid PS2 blob record")
        spans.append((addr, addr + length))
        body = _decode(data[addr:addr + length], gap + colors)
        pixels, clut = body[:size], body[-colors:]
    else:
        _require(max(offset + size, palette + colors) <= end - start,
                 "PS2 raw image or palette outside data")
        spans.extend(((offset, offset + size), (palette, palette + colors)))
        pixels = data[start + offset:start + offset + size]
        clut = data[start + palette:start + palette + colors]
    indices = _indices(pixels, width, height, p4, fmt[23])
    if reduced:
        indices = _resize_hud(indices, width, height, target_w, target_h)
        count = target_w * target_h
    return _encode(indices + bytes(_align(count) - count) + _palette(clut))


def convert_textures(data: bytes) -> bytes:
    """Require one complete nonempty texture pack. Reject mixed resources."""
    return _pack(data, 0)


def _pack(data, origin):
    _require(len(data) <= 64 << 20, "PS2 texture input exceeds 64 MiB")
    top = _chunks(data, 0, len(data))
    _require(set(top) == {_ROOT}, "Expected a standalone PS2 texture pack")
    root = _chunks(data, *top[_ROOT])
    _require(set(root) == {_TABLES, _DATA}, "Unexpected PS2 texture sections")
    start, end = root[_DATA]
    _require(_align(start) <= end and data[start:_align(start)] == b"\x11" * (_align(start) - start),
             "Invalid PS2 data prefix")
    tables = _chunks(data, *root[_TABLES])
    ids = {_HEADER, _HASHES, _INFO, _FORMAT}
    _require(set(tables) in (ids, ids | {_BLOBS}), "Unexpected PS2 texture tables")

    def table(kind):
        a, b = tables[kind]
        return data[a:b]

    header, key = _pack_header(table(_HEADER))
    hud = _string(header[4:32]) == b"HUD" and _string(header[32:96]) == b"Global\\HudTextures.tpk"
    hashes = table(_HASHES)
    records = bytearray(table(_INFO))
    formats = table(_FORMAT)
    blobs = table(_BLOBS) if _BLOBS in tables else None
    n, remainder = divmod(len(hashes), 8)
    _require(0 < n <= 4096 and not remainder and len(records) == 124 * n and
             len(formats) == 84 * n and (blobs is None or len(blobs) == 20 * n),
             "Empty, excessive or inconsistent PS2 texture tables")

    # Reserve space for the native tables and 128-byte aligned data section.
    # Blob offsets in table 3 address the entire output file.
    meta_size = 5 * 8 + len(header) + n * (8 + 20 + 124 + 32)
    section = _align(24 + meta_size + 8)
    out = bytearray(section + 256)
    out[section + 136:] = b"\x11" * 120
    entries = bytearray()
    native_formats = bytearray()
    spans = []
    seen = set()
    virtual = 0
    for i, (texture, reserved) in enumerate(struct.iter_unpack("<II", hashes)):
        rec = records[i * 124:(i + 1) * 124]
        fmt = formats[i * 84:(i + 1) * 84]
        blob = blobs[i * 20:(i + 1) * 20] if blobs is not None else None
        _string(rec[12:36])
        _require(texture not in seen and not reserved and
                 texture == struct.unpack_from("<I", rec, 36)[0],
                 f"Duplicate or inconsistent PS2 hash at record {i}")
        seen.add(texture)
        try:
            encoded = _texture(data, (_align(start), end), rec, fmt, blob, texture, spans, hud)
        except ValueError as error:
            raise ValueError(f"PS2 texture {i} ({texture:08X}): {error}") from error
        entries.extend(struct.pack("<5I", texture, origin + len(out), len(encoded), 256, 0))
        _require(len(out) + len(encoded) + 4104 <= 256 << 20, "Native pack exceeds 256 MiB")
        out.extend(encoded)
        direct = rec[74] == 32
        w, h = 1 << rec[72], 1 << rec[73]
        struct.pack_into("<HH", records, i * 124 + 68, w, h)
        size = w * h * (4 if direct else 1)
        colors = 0 if direct else 1024
        native_formats.extend(struct.pack("<8I", 0, 0, 0, 1, 2, 21 if direct else 41, 0, 0))
        struct.pack_into("<5I", records, i * 124 + 48, virtual, virtual + _align(size),
                         size, colors, size)
        virtual += _align(size) + colors
        if rec[74] == 4:
            records[i * 124 + 74] = 8
        records[i * 124 + 75:i * 124 + 78] = b"\0\0\0"
    spans.sort()
    _require(all(prev[1] <= nxt[0] for prev, nxt in zip(spans, spans[1:])),
             "Overlapping PS2 texture payloads")

    meta = (_chunk(_HEADER, header) + _chunk(_HASHES, hashes) + _chunk(_BLOBS, entries)
            + _chunk(_INFO, records) + _chunk(_FORMAT, native_formats))
    struct.pack_into("<II", out, 0, _ROOT, len(out) - 8)
    out[16:24 + len(meta)] = _chunk(_TABLES, meta)
    struct.pack_into("<II", out, 24 + len(meta), 0, section - 32 - len(meta))
    struct.pack_into("<II", out, section, 0xB3320000, len(out) - section - 8)
    out[section + 8:section + 40] = _chunk(_DATA, struct.pack("<6I", 0, 0, 1, key, 0, 0))
    struct.pack_into("<II", out, section + 40, 0, 80)
    struct.pack_into("<II", out, section + 128, 0x33320002, len(out) - section - 136)
    out.extend(_chunk(0, bytes(4096)))
    return bytes(out)


_EVENT_CONTAINER = 0x80034A00
_EVENT_TABLE = 0x34A02


def _events(table):
    """Widen three rival names from 8 to 12 bytes, leaving their data intact."""
    _require(0 < len(table) <= 256 * 320 and not len(table) % 320,
             "Expected complete PS2 320-byte event records")
    out = bytearray()
    numbers = set()
    for pos in range(0, len(table), 320):
        row = table[pos:pos + 320]
        number = struct.unpack_from("<I", row)[0]
        races = struct.unpack_from("<I", row, 0x98)[0]
        rivals = struct.unpack_from("<I", row, 0x11C)[0]
        _require(number <= 255 and number not in numbers and 1 <= races <= 8 and rivals <= 3,
                 f"Invalid PS2 event number or counts at {pos}")
        numbers.add(number)
        for slot in range(races):
            track, laps, direction = struct.unpack_from("<hbb", row, 0x78 + slot * 4)
            _require(track > 0 and laps > 0 and direction in (0, 1),
                     f"Invalid race in PS2 event {number}")
        out.extend(row[:0xD4])
        for slot in range(3):
            base = 0xD4 + 24 * slot
            name = row[base:base + 8]
            if slot < rivals:
                _require(all(32 <= c <= 126 for c in name.split(b"\0")[0]),
                         f"Invalid rival name in PS2 event {number}")
            out.extend(name + bytes(4) + row[base + 8:base + 24])
        out.extend(row[0x11C:])
    return bytes(out)


def _bundle(image, frontend):
    # The PS2 front end and GLOBALA have one raw top-level texture pack.
    # Preserve unrelated chunks and keep subsequent offsets congruent mod 128.
    out = bytearray()
    converted = set()
    wanted = {_ROOT, _EVENT_CONTAINER} if frontend else {_ROOT}
    for kind, start, end in _walk(image, 0, len(image)):
        record = image[start - 8:end]
        if kind not in wanted:
            out.extend(record)
            continue
        _require(kind not in converted, f"Repeated PS2 bundle section {kind:08X}")
        converted.add(kind)
        if kind == _ROOT:
            _require(len(out) % 128 == 0, "Unaligned PS2 bundle texture pack")
            part = _pack(record, len(out))
        else:
            children = _chunks(image, start, end)
            _require(_EVENT_TABLE in children, "Missing PS2 event table")
            a, b = children[_EVENT_TABLE]
            body = image[start:a - 8] + _chunk(_EVENT_TABLE, _events(image[a:b])) + image[b:end]
            part = _chunk(kind, body)
        out.extend(part)
        out.extend(_chunk(0, bytes((len(record) - len(part) - 8) % 128)))
    _require(converted == wanted, "Missing PS2 bundle sections")
    return bytes(out)


def convert_events(data: bytes) -> bytes:
    """Adapt FrontB.lzc events and its embedded texture pack. Keep JDLZ storage."""
    _require(16 <= len(data) <= 64 << 20, "Invalid PS2 FrontB input size")
    size = struct.unpack_from("<I", data, 8)[0]
    _require(0 < size <= 64 << 20, "Invalid PS2 FrontB image size")
    return bytes(_encode(_bundle(_decode(data, size), True)))


def convert(source, name: str) -> bytes:
    """Read one logical PS2 resource via console_source.Source."""
    _require(source.edition == "PlayStation 2 USA SLUS_208.11", "Expected PS2 USA SLUS_208.11")
    data = source.read(name)
    path = name.replace("\\", "/").upper()
    if path == "FRONTEND/FRONTB.LZC":
        return convert_events(data)
    if path == "GLOBAL/GLOBALA.BUN":
        return _bundle(data, False)
    return convert_textures(data)
