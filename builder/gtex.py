"""GameCube Underground v3 TPK to the port's standalone or embedded TPK.

convert() accepts one root at offset zero. JDLZ directories stay standalone.
Raw roots stay relocatable at offsets divisible by 128. See gtex.md.
"""

from array import array
import re
from struct import Struct, pack, pack_into, unpack_from

_ROOT, _INFO, _DATA = 0xB3300000, 0xB3310000, 0xB3320000
_HEADER, _HASHES, _BLOBS, _RECORDS, _FORMATS = range(0x33310001, 0x33310006)
_GC_DATA = 0x33320001
_JDLZ = b"JDLZ\x02\x10\0\0"
_LIMIT = 64 << 20
_MAX_CHAINS = 256 << 20
_CI8, _CMPR, _RGBA8 = 9, 14, 6
# GC info byte +74 -> GX format, runtime format. Preserve all three P8 roles.
_FORMAT = {8: (_CI8, 41), 0x80: (_CI8, 41), 0x81: (_CI8, 41),
           0x22: (_CMPR, 0x31545844), 0x20: (_RGBA8, 21)}
_WORDS = Struct(">H")
# One literal and at most one maximum match. Bounding the regex also
# bounds its internal repeat stack on large flat-color images.
_RUN = re.compile(rb"(.)\1{3,4098}", re.DOTALL)


def _unpack(blob, expected):
    """Read both JDLZ match forms, including copies that overlap themselves."""
    if (len(blob) < 16 or blob[:8] != _JDLZ or
            unpack_from("<II", blob, 8) != (expected, len(blob))):
        raise ValueError("invalid JDLZ header or size")
    out = bytearray()
    at, first, second = 16, 1, 1
    try:
        while len(out) < expected:
            if first == 1:
                first = blob[at] | 256
                at += 1
            if second == 1:
                second = blob[at] | 256
                at += 1
            if first & 1:
                a, b = blob[at], blob[at+1]
                at += 2
                if second & 1:
                    count = (b | (a & 240) << 4) + 3
                    distance = (a & 15) + 1
                else:
                    count = (a & 31) + 3
                    distance = (b | (a & 224) << 3) + 17
                second >>= 1
                start = len(out) - distance
                if start < 0 or count > expected - len(out):
                    raise ValueError("JDLZ match out of bounds")
                if count <= distance:
                    out.extend(out[start:start+count])
                else:
                    out.extend((out[start:] * ((count+distance-1)//distance))[:count])
            else:
                out.append(blob[at])
                at += 1
            first >>= 1
    except IndexError:
        raise ValueError("truncated JDLZ stream") from None
    return bytes(out)


def _compress(data):
    """Emit literals and distance-one JDLZ matches for flat areas in vinyls."""
    out = bytearray(16)
    pos = bit = slot = 0
    matches = 8

    # The second flag register reloads before the next token, even a literal.
    # Its bits are all ones because we only emit the short-distance form.
    def flags():
        nonlocal bit, slot, matches
        if bit == 0:
            slot = len(out)
            out.append(0)
        if matches == 8:
            out.append(255)
            matches = 0

    for run in _RUN.finditer(data):
        stop = run.start() + 1
        while pos < stop:
            flags()
            n = min(stop-pos, 8-bit)
            out.extend(data[pos:pos+n])
            pos += n
            bit = (bit+n) & 7
        flags()
        length_code = run.end()-pos-3
        out[slot] |= 1 << bit
        out.extend(((length_code >> 8) << 4, length_code & 255))
        matches += 1
        pos = run.end()
        bit = (bit+1) & 7
    while pos < len(data):
        flags()
        out.extend(data[pos:pos+8-bit])
        pos += 8-bit
        bit = 0
    out[:16] = _JDLZ + pack("<II", len(data), len(out))
    return out


def _palette(raw):
    """GX RGB5A3, big-endian, to little-endian A8R8G8B8 (BGRA bytes)."""
    result = bytearray()
    for (value,) in _WORDS.iter_unpack(raw):
        if value & 0x8000:
            b, g, r = value & 31, (value >> 5) & 31, (value >> 10) & 31
            result.extend((b << 3 | b >> 2, g << 3 | g >> 2, r << 3 | r >> 2, 255))
        else:
            a = value >> 12
            result.extend(((value & 15)*17, ((value >> 4) & 15)*17,
                           ((value >> 8) & 15)*17, a << 5 | a << 2 | a >> 1))
    return result


def _ci8(data, w, h):
    # One Q is an opaque eight-byte row. No integer value is interpreted.
    blocks = array("Q", data)
    stride = (w+7)//8
    rows = array("Q")
    for y in range(0, len(blocks), 4*stride):
        for row in range(4):
            rows.extend(blocks[y+row:y+4*stride:4])
    raw = rows.tobytes()
    if w < 8:
        return b"".join(raw[y*8:y*8+w] for y in range(h))
    return raw[:w*h]


def _rgba8(data, w, h):
    # A GX 4x4 tile stores sixteen AR pairs followed by sixteen GB pairs.
    out = bytearray(w*h*4)
    at = 0
    for y in range(0, h, 4):
        for x in range(0, w, 4):
            n = min(4, w-x)
            for row in range(min(4, h-y)):
                start = ((y+row)*w+x)*4
                stop = start+n*4
                for channel, plane in enumerate((33, 32, 1, 0)):
                    i = at+row*8+plane
                    out[start+channel:stop:4] = data[i:i+2*n:2]
            at += 64
    return out


# GX lists the leftmost pixel in the high two bits. DXT1 uses the low two.
_SELECTORS = bytes(((v & 3) << 6) | ((v & 12) << 2) | ((v & 48) >> 2) | (v >> 6)
                   for v in range(256))


def _cmpr(data, w, h):
    # Keep endpoint order (including the transparent three-color case).
    # The four 4x4 blocks in each 8x8 tile become separate DXT1 blocks.
    width, height = (w+3)//4, (h+3)//4
    out = bytearray(width*height*8)
    at = 0
    for y in range(0, height, 2):
        for x in range(0, width, 2):
            for j in range(min(2, height-y)):
                for i in range(min(2, width-x)):
                    src = at+(2*j+i)*8
                    dst = ((y+j)*width+x+i)*8
                    out[dst:dst+2] = data[src:src+2][::-1]
                    out[dst+2:dst+4] = data[src+2:src+4][::-1]
                    out[dst+4:dst+8] = data[src+4:src+8].translate(_SELECTORS)
            at += 32
    return out


def _levels(gx, width, height, count):
    # Physical tiles at the edges are always complete, even on small mips.
    tw, th, size = {_CI8: (8, 4, 32), _CMPR: (8, 8, 32), _RGBA8: (4, 4, 64)}[gx]
    levels = []
    for _ in range(count):
        length = ((width+tw-1)//tw)*((height+th-1)//th)*size
        levels.append((width, height, length))
        width, height = max(1, width//2), max(1, height//2)
    return levels


def _chunks(data, start, end):
    """Yield only direct children. Check the complete range before slicing."""
    count = 0
    while start < end:
        count += 1
        if count > 4096:
            raise ValueError("too many GC chunks")
        if end-start < 8:
            raise ValueError("truncated GC chunk header")
        kind, length = unpack_from("<II", data, start)
        payload = start+8
        start = payload+length
        if start > end:
            raise ValueError("GC chunk extends past parent")
        yield kind, payload, start


def _name(data):
    name, end, _ = data.partition(b"\0")
    if not end or any(c < 32 or c > 126 for c in name):
        raise ValueError("invalid GC texture name or path")


def _directory(data):
    if not 8 <= len(data) <= _LIMIT:
        raise ValueError("GC root size out of bounds")
    kind, length = unpack_from("<II", data)
    end = length+8
    if kind != _ROOT or end != len(data) or end % 4:
        raise ValueError("invalid GC texture root")
    sections = {}
    for key, start, stop in _chunks(data, 8, end):
        if key == 0:
            if stop-start > 128 or any(data[start:stop]):
                raise ValueError("invalid GC alignment chunk")
            continue
        if key not in (_INFO, _GC_DATA) or key in sections:
            raise ValueError("unexpected or duplicate GC root section")
        sections[key] = start, stop
    if len(sections) != 2:
        raise ValueError("missing GC texture section")
    tables = {}
    for key, start, stop in _chunks(data, *sections[_INFO]):
        if key not in (_HEADER, _HASHES, _BLOBS, _RECORDS, _FORMATS) or key in tables:
            raise ValueError("unexpected or duplicate GC texture table")
        tables[key] = start, stop
    if not {_HEADER, _HASHES, _RECORDS, _FORMATS} <= tables.keys():
        raise ValueError("missing GC texture table")
    start, stop = tables[_HASHES]
    count, remainder = divmod(stop-start, 8)
    if remainder or count > 4096:
        raise ValueError("invalid GC texture count")
    sizes = {_HEADER: 124, _HASHES: 8*count, _BLOBS: 20*count,
             _RECORDS: 124*count, _FORMATS: 60*count}
    for key, (start, stop) in tables.items():
        if stop-start != sizes[key]:
            raise ValueError("invalid GC table size for %08X" % key)
    tables = {key: data[start:stop] for key, (start, stop) in tables.items()}
    header = tables[_HEADER]
    if header[:4] != pack("<I", 3):
        raise ValueError("unsupported GC texture pack version")
    _name(header[4:32])
    # GC v3 uses a 32-byte name and a path at +36. Build the runtime v4
    # path hash from that string, never from the truncated texture names.
    _name(header[36:100])
    path = header[36:100].partition(b"\0")[0]
    pack_hash = 0xFFFFFFFF
    for c in path:
        pack_hash = (pack_hash*33+c) & 0xFFFFFFFF
    tables[_HEADER] = (pack("<I", 4) + header[4:32] + header[36:100] +
                       pack("<I", pack_hash) + header[100:])
    start, stop = sections[_GC_DATA]
    base = (start+127) & ~127
    if (stop != end or base-start != 120 or base > stop or
            data[start:base] != b"\x11"*120):
        raise ValueError("invalid GC texture data alignment")
    return tables, count, base, stop


def _records(data, tables, count, base, stop):
    """Check the entire directory and all ranges before expanding any blob."""
    records = []
    spans = []
    hashes = set()
    expanded = 0
    blobs = tables.get(_BLOBS)
    cursor = base
    for i in range(count):
        info = tables[_RECORDS][124*i:124*(i+1)]
        fmt = tables[_FORMATS][60*i:60*(i+1)]
        _name(info[12:36])
        key, reserved = unpack_from("<II", tables[_HASHES], 8*i)
        if reserved or key in hashes or key != unpack_from("<I", info, 36)[0]:
            raise ValueError(f"invalid or duplicate GC texture hash at {i}")
        hashes.add(key)
        offset, palette, size, pal_size, top, w, h = unpack_from("<5IHH", info, 48)
        code, mips = info[74], info[78]
        gx = unpack_from(">I", fmt, 56)[0]
        if (code not in _FORMAT or _FORMAT[code][0] != gx or any(fmt[:56]) or
                info[77] != int(gx == _CI8)):
            raise ValueError(f"unsupported GC texture {i}: code {code:#x}, GX {gx}")
        if (w > 4096 or h > 4096 or (w, h) != (1 << info[72], 1 << info[73]) or
                not 1 <= mips <= max(info[72], info[73])+1):
            raise ValueError(f"invalid dimensions or mip count at {i}")
        levels = _levels(gx, w, h, mips)
        if top != levels[0][2] or size != sum(n for _, _, n in levels):
            raise ValueError(f"invalid tiled texture size at {i}")
        if gx == _CI8:
            if pal_size != 512 or palette % 32 or (blobs is not None and palette != offset+size):
                raise ValueError(f"invalid GC palette at {i}")
            spans.append((palette, palette+pal_size))
        elif pal_size or palette != 0xFFFFFFFF:
            raise ValueError(f"unexpected palette at {i}")
        if offset % 128:
            raise ValueError(f"unaligned texture at {i}")
        spans.append((offset, offset+size))
        expanded += size + pal_size*2
        if size+pal_size*2 > _LIMIT or expanded > _MAX_CHAINS:
            raise ValueError("GC texture payload budget exceeded")
        if blobs is not None:
            claim, begin, length, flags, unused = unpack_from("<5I", blobs, 20*i)
            if (claim != key or begin != cursor or length < 16 or
                    length > stop-begin or (flags, unused) != (256, 0)):
                raise ValueError(f"invalid GC blob entry at {i}")
            cursor = begin+length
            source = (begin, cursor)
        else:
            source = (base+offset, base+palette)
        records.append((info, gx, levels, size, pal_size, source))

    previous = 0
    for start, end in sorted(spans):
        if start < previous or end > _MAX_CHAINS:
            raise ValueError("overlapping or oversized GC texture range")
        previous = end
    if blobs is not None:
        if stop-cursor > 3 or any(data[cursor:stop]):
            raise ValueError("invalid GC blob trailer")
    elif previous != stop-base:
        raise ValueError("invalid raw GC texture extent")
    return records


def _chunk(key, payload):
    return pack("<II", key, len(payload)) + payload


def _align(buffer, alignment, fill=b"\0"):
    buffer.extend(fill * (-len(buffer) % alignment))


def convert(data: bytes) -> bytes:
    """Convert one GC TPK root. Raise ValueError for unsupported input."""
    tables, count, base, stop = _directory(data)
    records = _records(data, tables, count, base, stop)
    compressed = _BLOBS in tables
    header = tables[_HEADER]
    # Build the native directory before the payload so every blob entry can
    # point at its final absolute offset. Keep the car_stream table order.
    out = bytearray(pack("<6I", _ROOT, 0, 0, 0, _INFO, 0))
    out.extend(_chunk(_HEADER, header))
    out.extend(_chunk(_HASHES, tables[_HASHES]))
    if compressed:
        directory = len(out)+8
        out.extend(_chunk(_BLOBS, tables[_BLOBS]))
    info_at = len(out)+8
    out.extend(_chunk(_RECORDS, tables[_RECORDS]))
    format_at = len(out)+8
    out.extend(_chunk(_FORMATS, bytes(32*count)))
    pack_into("<I", out, 20, len(out)-24)
    container = len(out)
    out.extend(pack("<II", _DATA, 0))
    out.extend(_chunk(0x33320001, pack("<3I", 0, 0, 1)+header[96:100]+bytes(8)))
    payload = len(out)
    out.extend(pack("<II", 0x33320002, 0))
    _align(out, 128, b"\x11")
    start = len(out)
    # Raw v4 packs put the independent 1024-byte palettes first. JDLZ
    # packs carry each palette after its own mip chain in the same blob.
    palette_cursor = 0
    if not compressed:
        out.extend(bytes(sum(2*rec[4] for rec in records)))
    virtual = 0
    decoders = {_CI8: _ci8, _RGBA8: _rgba8, _CMPR: _cmpr}
    for i, (info, gx, levels, size, pal_size, source) in enumerate(records):
        begin, end = source
        if compressed:
            raw = _unpack(data[begin:end], size+pal_size)
        else:
            raw = data[begin:begin+size]
            if pal_size:
                raw += data[end:end+pal_size]
        decode = decoders[gx]
        chain = bytearray()
        at = 0
        for w, h, n in levels:
            level = decode(raw[at:at+n], w, h)
            if not at:
                top = len(level)
            chain.extend(level)
            at += n
        length = len(chain)
        virtual = (virtual+127) & ~127
        if not compressed:
            _align(out, 128)
            virtual = len(out)-start
        pal_at = ((virtual+length+127) & ~127) if compressed else palette_cursor
        if pal_size:
            colors = _palette(raw[size:])
            if compressed:
                pal_at = virtual+length
                chain.extend(colors)
            else:
                begin = start+palette_cursor
                out[begin:begin+len(colors)] = colors
                palette_cursor += len(colors)
        pack_into("<5I", out, info_at+124*i+48, virtual, pal_at, length, 2*pal_size, top)
        pack_into("<I", out, format_at+32*i+8, info[77])
        pack_into("<I", out, format_at+32*i+20, _FORMAT[info[74]][1])
        virtual += len(chain)
        if compressed:
            blob = _compress(chain)
            pack_into("<II", out, directory+20*i+4, len(out), len(blob))
            out.extend(blob)
        else:
            out.extend(chain)
        if len(out) > _MAX_CHAINS:
            raise ValueError("runtime texture pack exceeds 256 MiB")
    _align(out, 4)
    for chunk in (0, container, payload):
        pack_into("<I", out, chunk+4, len(out)-chunk-8)
    return bytes(out)
