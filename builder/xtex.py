"""Convert one Xbox Underground texture root to the host texture reader layout."""

import struct

import numpy as np


_ROOT = 0xB3300000
_INFO = 0xB3310000
_HEAD = 0x33310001
_HASHES = 0x33310002
_BLOBS = 0x33310003
_RECORDS = 0x33310004
_FORMATS = 0x33310005
_DATA = 0x33320001
_JDLZ = b"JDLZ\x02\x10\0\0"
_MAX_PACK = 256 << 20

# (TextureInfo code, Xbox D3D format) -> host D3D format
_FORMAT = {
    (0x22, 12): int.from_bytes(b"DXT1", "little"),
    (0x24, 14): int.from_bytes(b"DXT3", "little"),
    (0x20, 6): 21,
    (8, 11): 41,
    (128, 11): 41,
    (129, 11): 41,
}


def _u32(data, pos):
    return struct.unpack_from("<I", data, pos)[0]


def _chunk(kind, payload):
    return struct.pack("<II", kind, len(payload)) + payload


def _children(data, start, end, allowed):
    """Check exact containment. Return offsets into the input, excluding headers."""
    found = {}
    while start < end:
        if start + 8 > end:
            raise ValueError(f"truncated chunk header at {start:#x}")
        kind, size = struct.unpack_from("<II", data, start)
        start += 8
        if start + size > end:
            raise ValueError(f"chunk {kind:#x} exceeds its parent")
        if kind == 0:
            if any(data[start:start + size]):
                raise ValueError("nonzero padding chunk")
        elif kind not in allowed or kind in found:
            raise ValueError(f"unexpected or duplicate chunk {kind:#x}")
        else:
            found[kind] = (start, start + size)
        start += size
    return found


def _text(field):
    value, sep, _ = field.partition(b"\0")
    if not sep or not all(32 <= c <= 126 for c in value):
        raise ValueError("invalid fixed-length texture string")
    return value


def _unpack(blob, expected):
    if (len(blob) < 16 or blob[:8] != _JDLZ or expected > 64 << 20
            or struct.unpack_from("<II", blob, 8) != (expected, len(blob))):
        raise ValueError("invalid JDLZ header or sizes")
    out = bytearray()
    first = second = 1
    p = 16
    try:
        while len(out) < expected:
            if first == 1:
                first = blob[p] | 256
                p += 1
            if second == 1:
                second = blob[p] | 256
                p += 1
            if first & 1:
                a, b = blob[p], blob[p + 1]
                p += 2
                if second & 1:
                    length = (b | ((a & 240) << 4)) + 3
                    distance = (a & 15) + 1
                else:
                    length = (a & 31) + 3
                    distance = (b | ((a & 224) << 3)) + 17
                second >>= 1
                if distance > len(out) or length > expected - len(out):
                    raise ValueError("invalid JDLZ back-reference")
                start = len(out) - distance
                if length <= distance:
                    out.extend(out[start:start + length])
                else:
                    out.extend((out[start:] * ((length + distance - 1) // distance))[:length])
            else:
                out.append(blob[p])
                p += 1
            first >>= 1
    except IndexError as exc:
        raise ValueError("truncated JDLZ stream") from exc
    # Retail streams may leave unused flag bytes after reaching the target.
    return out


def _pack(payload):
    """Encode rows of flat color economically with JDLZ distance-one matches."""
    data = np.frombuffer(payload, dtype=np.uint8)
    edges = np.r_[0, np.flatnonzero(data[1:] != data[:-1]) + 1, len(data)]
    # Emit the first byte literally, then split runs at the 12-bit length limit.
    lengths = np.diff(edges) - 1
    runs = np.flatnonzero(lengths >= 3)
    pieces = (lengths[runs] + 4097) // 4098
    offset = 4098 * (np.arange(pieces.sum()) - np.repeat(pieces.cumsum() - pieces, pieces))
    runs = np.repeat(runs, pieces)
    lengths = np.minimum(4098, lengths[runs] - offset)
    starts = edges[runs] + 1 + offset
    starts, lengths = starts[lengths >= 3], lengths[lengths >= 3]

    # Each match replaces 'length' input bytes with one token.
    removed = lengths - 1
    matches = starts - (removed.cumsum() - removed)
    count = len(data) - removed.sum()
    steps = np.ones(count, dtype=np.int32)
    steps[matches] = lengths
    tokens = np.zeros((count, 4), dtype=np.uint8)
    used = np.zeros_like(tokens, dtype=bool)
    tokens[:, 2] = data[steps.cumsum(dtype=np.int32) - steps]
    used[:, 2] = True
    tokens[matches, 2] = ((lengths - 3) >> 8) << 4
    tokens[matches, 3] = (lengths - 3) & 255
    used[matches, 3] = True

    # The two flags precede the next token after eight tokens or eight
    # matches respectively, even if the next token is a literal.
    used[::8, 0] = True
    tokens[::8, 0] = np.packbits(used[:, 3], bitorder="little")
    used[0, 1] = True
    reloads = matches[7::8] + 1
    used[reloads[reloads < count], 1] = True
    tokens[:, 1] = 255
    stream = tokens[used].tobytes()
    return _JDLZ + struct.pack("<II", len(data), 16 + len(stream)) + stream


def _linear(chain, width, height, mips, stride):
    """Undo compact Morton order. Interleave only the axes still in range."""
    out = bytearray()
    for _ in range(mips):
        # Each axis of this view represents an address bit, most significant
        # first. Transpose to all row bits then all column bits, independently
        # at each level. One element holds a whole pixel, including its alpha.
        x, y = [], []
        for bit in range(max(width, height).bit_length() - 1):
            if (1 << bit) < width:
                x.append(len(x) + len(y))
            if (1 << bit) < height:
                y.append(len(x) + len(y))
        bits = len(x) + len(y)
        axes = [bits - 1 - i for i in y[::-1] + x[::-1]]
        pixels = np.frombuffer(chain, dtype=f"V{stride}", count=width * height,
                               offset=len(out))
        out.extend(pixels.reshape((2,) * bits).transpose(axes).tobytes())
        width, height = max(1, width // 2), max(1, height // 2)
    return out


def _describe(record, fmt):
    _text(record[12:36])
    code = record[74]
    enable, src, dst, kind = struct.unpack_from("<4I", fmt)
    d3d = _FORMAT.get((code, kind))
    if d3d is None:
        raise ValueError(f"unsupported texture code {code:#x} with Xbox format {kind:#x}")
    if enable > 1 or src != 0x302 or dst not in (1, 0x303):
        raise ValueError(f"unsupported Xbox blend fields {enable}/{src:#x}/{dst:#x}")
    if any(fmt[16:]):
        raise ValueError("unsupported Xbox format extension")
    # D3DBLEND_SRCALPHA and either ONE or INVSRCALPHA.
    pc_format = struct.pack("<8I", 0, 0, enable, 5, 2 if dst == 1 else 6, d3d, 0, 0)

    size, palette, top, w, h = struct.unpack_from("<3IHH", record, 56)
    mips = record[78]
    if (max(w, h) > 4096 or (w, h) != (1 << record[72], 1 << record[73])
            or not 1 <= mips <= max(w, h).bit_length()):
        raise ValueError(f"invalid dimensions or mip count {w}x{h}/{mips}")
    if palette != (1024 if kind == 11 else 0):
        raise ValueError(f"invalid palette size {palette}")
    total = 0
    for level in range(mips):
        width, height = max(1, w >> level), max(1, h >> level)
        if kind in (12, 14):
            length = max(1, width // 4) * max(1, height // 4) * (8 if kind == 12 else 16)
        else:
            length = width * height * (4 if kind == 6 else 1)
        if not level and length != top:
            raise ValueError("invalid top-level size")
        total += length
    if size != total:
        raise ValueError(f"invalid mip chain size {size}, expected {total}")
    # DXT blocks are already linear. For other formats the pixel stride
    # travels with the per-mip dimensions used by _linear.
    swizzle = (w, h, mips, 4 if kind == 6 else 1) if kind in (6, 11) else None
    return pc_format, swizzle


def _validate_ranges(ranges, start, end):
    for pos, size, index in sorted(ranges):
        if pos < start or pos + size > end:
            raise ValueError(f"texture {index} overlapping or out-of-bounds storage")
        start = pos + size


def _tables(data):
    if (len(data) < 8 or len(data) > _MAX_PACK or _u32(data, 0) != _ROOT
            or _u32(data, 4) != len(data) - 8):
        raise ValueError("expected exactly one B3300000 root of at most 256 MiB")
    parts = _children(data, 8, len(data), (_INFO, _DATA))
    if _INFO not in parts or _DATA not in parts:
        raise ValueError("missing Xbox B3310000 or 33320001")
    start, end = parts[_DATA]
    if start % 128 != 8 or end - start < 120 or data[start:start + 120] != b"\x11" * 120:
        raise ValueError("invalid Xbox texture data alignment or prefix")
    sizes = {_HASHES: 8, _BLOBS: 20, _RECORDS: 124, _FORMATS: 60}
    found = _children(data, *parts[_INFO], (*sizes, _HEAD))
    if not {_HEAD, _HASHES, _RECORDS, _FORMATS} <= found.keys():
        raise ValueError("incomplete Xbox texture tables")
    tables = {k: data[a:b] for k, (a, b) in found.items()}
    head = tables[_HEAD]
    if len(head) != 124 or _u32(head, 0) != 3:
        raise ValueError("expected a 124-byte Xbox version 3 texture header")
    # Xbox version 3 has a 32-byte name followed by a 64-byte path.
    # Host version 4 shortens the name to make room for the path hash.
    name = _text(head[4:36])
    path = _text(head[36:100])
    if len(name) >= 28 or any(head[100:]):
        raise ValueError("unsupported Xbox texture name length or header extension")
    path_hash = 0xFFFFFFFF
    for c in path:
        path_hash = (path_hash * 33 + c) & 0xFFFFFFFF
    tables[_HEAD] = struct.pack("<I28s64sI24x", 4, name, path, path_hash)
    count = len(tables[_HASHES]) // 8
    if count > 4096:
        raise ValueError("texture count exceeds 4096")
    for key, stride in sizes.items():
        if key in tables and len(tables[key]) != count * stride:
            raise ValueError(f"invalid table {key:#x} length for {count} records")
    return tables, count, start + 120, end


def convert(data: bytes) -> bytes:
    """Convert an isolated Xbox root. See xtex.md for embedding rules."""
    tables, count, base, end = _tables(data)
    compressed = _BLOBS in tables
    formats = bytearray()
    ranges = []
    entries = []
    hashes = set()
    for i in range(count):
        record = tables[_RECORDS][i * 124:(i + 1) * 124]
        fmt = tables[_FORMATS][i * 60:(i + 1) * 60]
        key = _u32(record, 36)
        if key in hashes or struct.unpack_from("<II", tables[_HASHES], i * 8) != (key, 0):
            raise ValueError(f"texture {i} duplicate or inconsistent hash {key:#x}")
        hashes.add(key)
        try:
            formatted, swizzle = _describe(record, fmt)
        except ValueError as exc:
            raise ValueError(f"texture {i} ({key:#x}) {exc}") from exc
        formats.extend(formatted)
        pos, pal, size, palette = struct.unpack_from("<4I", record, 48)
        if compressed:
            blob_key, at, length = struct.unpack_from("<3I", tables[_BLOBS], i * 20)
            if key != blob_key:
                raise ValueError(f"texture {i} JDLZ hash mismatch")
            if palette and pal - pos not in (size, (size + 127) & ~127):
                raise ValueError(f"texture {i} invalid JDLZ palette offset")
            expected = pal - pos + palette if palette else size
        else:
            if pos % 128:
                raise ValueError(f"texture {i} unaligned raw data")
            at, length, expected = base + pos, size, size
            if palette:
                ranges.append((base + pal, palette, i))
        ranges.append((at, length, i))
        entries.append((at, length, expected, swizzle, size, palette))
    _validate_ranges(ranges, base, end)

    # Match host layout, with the B3320000 and 33320002 headers at aligned
    # offsets and absolute blob addresses.
    head = tables[_HEAD]
    blobs = bytearray(tables.get(_BLOBS, b""))

    def info():
        return _chunk(_INFO, _chunk(_HEAD, head) + _chunk(_HASHES, tables[_HASHES])
                      + (_chunk(_BLOBS, blobs) if compressed else b"")
                      + _chunk(_RECORDS, tables[_RECORDS]) + _chunk(_FORMATS, formats))

    info_size = len(info())
    padding = _chunk(0, bytes(-(16 + info_size + 8) % 128))
    output_base = 16 + info_size + len(padding) + 256
    body = bytearray() if compressed else bytearray(data[base:end])
    for i, (at, length, expected, swizzle, size, palette) in enumerate(entries):
        blob = data[at:at + length]
        if compressed:
            try:
                chain = _unpack(blob, expected)
            except ValueError as exc:
                raise ValueError(f"texture {i} {exc}") from exc
            if palette and any(chain[size:expected - palette]):
                raise ValueError(f"texture {i} nonzero JDLZ palette padding")
        else:
            chain = blob
        if swizzle:
            linear = _linear(chain, *swizzle)
            if compressed:
                blob = _pack(linear + chain[size:])
            else:
                body[at - base:at - base + size] = linear
        if compressed:
            struct.pack_into("<II", blobs, 20 * i + 4, output_base + len(body), len(blob))
            body.extend(blob)
            if output_base + len(body) > _MAX_PACK:
                raise ValueError("converted pack exceeds host limit of 256 MiB")

    body.extend(bytes(-len(body) % 4))
    if output_base + len(body) > _MAX_PACK:
        raise ValueError("converted pack exceeds host limit of 256 MiB")
    data_header = _chunk(_DATA, struct.pack("<6I", 0, 0, 1, _u32(head, 96), 0, 0))
    container = _chunk(0xB3320000, data_header + _chunk(0, bytes(80))
                       + _chunk(0x33320002, b"\x11" * 120 + body))
    return _chunk(_ROOT, _chunk(0, b"") + info() + padding + container)
