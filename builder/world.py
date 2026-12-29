"""Xbox and GameCube TRACKB stream directories and section relocation.

normalize_table() is for inspecting the original streams. convert() requires
actual geometry and texture adapters. The caller owns any output files.
"""

import re
import struct
from collections.abc import Callable
from dataclasses import dataclass, replace
from io import BytesIO

TABLE = 0x34107
FILE_SIZES = 0x34108
MESH = 0x80134000
TEXTURE = 0xB3300000
CONSOLE = struct.Struct("<8shBB5I20s")
PC = struct.Struct("<8shBB6I20x")
MAX_TABLE = 16 << 20
MAX_SECTION = 64 << 20
MAX_STREAM = 256 << 20
Converter = Callable[[bytes], bytes]
MeshConverter = Callable[[bytes, int, int], bytes]


@dataclass(frozen=True)
class Section:
    name: str
    number: int
    track_flag: int
    file: int
    offset: int
    size: int
    unknown: int
    resident: int


@dataclass(frozen=True)
class Table:
    image: bytes
    records: tuple[Section, ...]
    sizes: tuple[int, int, int]


def _image(data):
    # The same bounded JDLZ token format as tools/hud254_trace.py. The
    # GameCube FST also exposes uncompressed TRACKB images.
    if len(data) > MAX_TABLE:
        raise ValueError("TRACKB exceeds size limit")
    if data[:4] != b"JDLZ":
        return data
    if len(data) < 16 or data[:8] != b"JDLZ\x02\x10\0\0":
        raise ValueError("invalid TRACKB JDLZ header")
    target, size = struct.unpack_from("<II", data, 8)
    if not target or target > MAX_TABLE or size != len(data):
        raise ValueError("invalid TRACKB JDLZ lengths")
    pos = 16
    first = second = 1
    out = bytearray()

    def byte():
        nonlocal pos
        if pos >= size:
            raise ValueError("truncated TRACKB JDLZ stream")
        pos += 1
        return data[pos - 1]

    while len(out) < target:
        if first == 1:
            first = byte() | 256
        if second == 1:
            second = byte() | 256
        if first & 1:
            a, b = byte(), byte()
            if second & 1:
                length = (b | (a & 240) << 4) + 3
                distance = (a & 15) + 1
            else:
                length = (a & 31) + 3
                distance = (b | (a & 224) << 3) + 17
            second >>= 1
            if distance > len(out) or length > target - len(out):
                raise ValueError("invalid TRACKB JDLZ reference")
            for _ in range(length):
                out.append(out[-distance])
        else:
            out.append(byte())
        first >>= 1
    return bytes(out)


def _chunks(data, at=0, end=None):
    if end is None:
        end = len(data)
    while at < end:
        if end - at < 8:
            raise ValueError(f"short chunk header at {at}")
        kind, size = struct.unpack_from("<II", data, at)
        stop = at + 8 + size
        if stop > end:
            raise ValueError(f"chunk {kind:08x} at {at} exceeds parent")
        yield kind, at, stop
        at = stop


def _one(data, kind, at=0, end=None):
    found = None
    for tag, start, stop in _chunks(data, at, end):
        if tag == kind:
            if found is not None:
                raise ValueError(f"duplicate chunk {kind:08x}")
            found = (start + 8, stop)
    if found is None:
        raise ValueError(f"missing chunk {kind:08x}")
    return found


def read_table(data: bytes) -> Table:
    """Read a console TRACKB. Entries 1 and 2 address main and per-track streams."""
    image = _image(data)
    start, stop = _one(image, TABLE)
    sizes_at, end = _one(image, FILE_SIZES)
    if sizes_at != stop + 8 or end - sizes_at != 12:
        raise ValueError("expected three file sizes immediately after stream table")
    sizes = struct.unpack_from("<3I", image, sizes_at)
    if max(sizes) > MAX_STREAM or not sizes[1]:
        raise ValueError("invalid stream sizes")
    count, tail = divmod(stop - start, CONSOLE.size)
    if tail or not 0 < count <= 4096:
        raise ValueError("invalid 52-byte console stream table")
    records = []
    seen = set()
    for fields in CONSOLE.iter_unpack(image[start:stop]):
        raw, number, flag, request, state, file, offset, size, unknown, runtime = fields
        name, nul, rest = raw.partition(b"\0")
        if not nul or any(rest) or not name or not all(32 <= c < 127 for c in name):
            raise ValueError("invalid section name")
        if request or state or any(runtime) or number in seen:
            raise ValueError(f"nonzero runtime state or duplicate section {number}")
        seen.add(number)
        if file > 2 or not 0 < size <= MAX_SECTION or offset + size > sizes[file]:
            raise ValueError(f"section {number} outside declared stream")
        if file and offset % 128:
            raise ValueError(f"unaligned stream section {number}")
        if not file and (number or name != b"--" or offset):
            raise ValueError(f"unknown non-stream section {number}")
        records.append(
            Section(name.decode("ascii"), number, flag, file, offset, size, unknown, size)
        )
    for file in (1, 2):
        last = 0
        for r in _ordered(records, file):
            if r.offset < last:
                raise ValueError(f"overlapping stream section {r.name}")
            last = r.offset + r.size
        if bool(last) != bool(sizes[file]):
            raise ValueError("file sizes and section counts disagree")
    return Table(image, tuple(records), sizes)


def _ordered(records, file):
    return sorted((r for r in records if r.file == file), key=lambda r: r.offset)


def _padding(delta, alignment=128):
    # The chunk header itself consumes eight bytes.
    size = delta % alignment
    if not size:
        return b""
    if size < 8:
        size += alignment
    return struct.pack("<II", 0, size - 8) + bytes(size - 8)


def _encode(table):
    start, stop = _one(table.image, TABLE)
    end = stop + 8 + 12
    out = bytearray(table.image[: start - 8])
    out.extend(struct.pack("<II", TABLE, PC.size * len(table.records)))
    # Some console tables mark everything, even the file-zero "--"
    # placeholder. PC permanent loading requests roads by this byte, W
    # crowds separately, and X/Y/Z via fixed numbers and section lists.
    # Keep the original directory and every payload for individual access.
    load_all = any(r.file == 0 for r in table.records) and all(
        r.track_flag == 1 for r in table.records
    )
    for r in table.records:
        flag = r.track_flag
        if load_all and (not r.file or re.fullmatch(r"[WXYZ][0-9]{1,2}", r.name)):
            flag = 0
        out.extend(
            PC.pack(
                r.name.encode("ascii"),
                r.number,
                flag,
                0,
                0,
                r.file,
                r.offset,
                r.size,
                r.resident,
                r.unknown,
            )
        )
    out.extend(struct.pack("<5I", FILE_SIZES, 12, *table.sizes))
    # Later record payloads contain padding to absolute addresses.
    out.extend(_padding(end - len(out)))
    out.extend(table.image[end:])
    return bytes(out)


def normalize_table(data: bytes) -> bytes:
    """Widen a TRACKB table for diagnostics against the unchanged console streams.

    Map console load-all flags to PC permanence and use the full section
    length for conservative residency. The image is uncompressed. Mesh
    and texture formats are unchanged.
    """
    return _encode(read_table(data))


def at_zero(converter: Converter) -> MeshConverter:
    """Adapt a converter that takes only a standalone geometry root."""

    def relocate(raw, source, output):
        if output % 128:
            raise ValueError("standalone mesh requires 128-byte output alignment")
        return converter(_standalone_mesh(raw, source))

    return relocate


def _standalone_mesh(raw, offset):
    # All console track solids begin with a padding child. Move the header
    # to zero while preserving the alignment of every nested buffer.
    delta = offset % 128
    if not delta:
        return raw
    if len(raw) < 16:
        raise ValueError("short mesh root")
    kind, pad = struct.unpack_from("<II", raw, 8)
    if kind or pad > len(raw) - 16:
        raise ValueError("missing initial track mesh padding")
    header = struct.pack("<4I", MESH, len(raw) - 8 + delta, 0, pad + delta)
    return header + bytes(delta) + raw[16:]


def _hashes(data, kind):
    directory, key = (0x80134001, 0x134003) if kind == MESH else (0xB3310000, 0x33310002)
    start, stop = _one(data, directory, 8)
    a, b = _one(data, key, start, stop)
    if (b - a) % 8:
        raise ValueError("invalid resource hash table")
    return sorted(row[0] for row in struct.iter_unpack("<II", data[a:b]))


def _texture_references(root):
    # Keep the order of each solid's texture slots. Material indices refer
    # to positions in 00134012, not just to the set of available hashes.
    slots = []
    for kind, start, stop in _chunks(root, 8):
        if kind == 0x80134010:
            entries = []
            for tag, a, b in _chunks(root, start + 8, stop):
                if tag == 0x134012:
                    if (b - a - 8) % 8:
                        raise ValueError("invalid solid texture references")
                    entries.extend(h for h, _ in struct.iter_unpack("<II", root[a + 8 : b]))
            slots.append(tuple(entries))
    return slots


def _adapt(kind, data, converter, *offsets):
    if converter is None:
        raise ValueError(f"missing adapter for {kind:08x}")
    original = _hashes(data, kind)
    converted = converter(data, *offsets)
    if not isinstance(converted, bytes) or not 8 <= len(converted) <= MAX_SECTION:
        raise ValueError("adapter must return a single root as bytes")
    if struct.unpack_from("<II", converted) != (kind, len(converted) - 8):
        raise ValueError(f"adapter did not return a single {kind:08x} root")
    if _hashes(converted, kind) != original:
        raise ValueError(f"adapter changed {kind:08x} resource hashes")
    if kind == MESH and _texture_references(converted) != _texture_references(data):
        raise ValueError("geometry adapter changed texture references")
    return converted


def _place_texture(data, base):
    # Blob addresses in compressed PC packs are relative to the parser's
    # input (a section), not to the entire STREAML1R file.
    start, stop = _one(data, 0xB3310000, 8)
    body, end = _one(data, 0xB3320000, 8)
    low, high = _one(data, 0x33320002, body, end)
    out = bytearray(data)
    for kind, a, b in _chunks(data, start, stop):
        if kind != 0x33310003:
            continue
        if (b - a - 8) % 20:
            raise ValueError("invalid texture blob table")
        for p in range(a + 8, b, 20):
            address, size = struct.unpack_from("<II", data, p + 4)
            if (
                address < low
                or size < 16
                or address + size > high
                or data[address : address + 4] != b"JDLZ"
            ):
                raise ValueError("invalid texture blob address")
            struct.pack_into("<I", out, p + 4, address + base)
    # PC residency excludes only the B3320000 payload, retaining all
    # metadata and any following animation definitions.
    return out, end - body


def convert_section(
    data: bytes,
    *,
    mesh: MeshConverter,
    texture: Converter,
    source_offset: int = 0,
    output_offset: int = 0,
) -> tuple[bytes, int]:
    """Convert a single section, returning its bytes and PC resident size.

    Mesh callbacks receive one root and its absolute input and output
    positions. Texture callbacks work on one root at offset zero.
    """
    if min(source_offset, output_offset) < 0 or source_offset % 128 or output_offset % 128:
        raise ValueError("expected aligned section offsets")
    if not 0 < len(data) <= MAX_SECTION:
        raise ValueError("invalid section length")
    out = bytearray()
    released = 0
    for kind, start, stop in _chunks(data):
        raw = data[start:stop]
        if kind in (MESH, TEXTURE):
            out.extend(_padding(-len(out)))
            if kind == MESH:
                raw = _adapt(kind, raw, mesh, source_offset + start, output_offset + len(out))
            else:
                if start % 128:
                    raise ValueError("unaligned console texture pack")
                raw, amount = _place_texture(_adapt(kind, raw, texture), len(out))
                released += amount
        elif kind in (0x80034100, 0xE34010, 0x34035, 0xB0300100):
            # Preserve the original alignment for scenery records and
            # animation data copied verbatim, including multiple X99 roots.
            out.extend(_padding(start - len(out)))
        elif kind:
            raise ValueError(f"unsupported stream chunk {kind:08x}")
        if len(out) + len(raw) > MAX_SECTION:
            raise ValueError("converted section exceeds size limit")
        out.extend(raw)
    return bytes(out), len(out) - released


def _files(source, number):
    if not isinstance(number, int) or not 1000 <= number <= 9999:
        raise ValueError("expected a four-digit track number")
    pattern = re.compile(rf"TRACKS/STREAML1R([A-Z])_{number}\.BUN")
    letters = [
        m[1] for name in source.names if (m := pattern.fullmatch(name.replace("\\", "/").upper()))
    ]
    if len(letters) != 1:
        raise ValueError(f"expected one per-track stream for {number}")
    prefix = "Tracks/STREAML1R" + letters[0]
    return f"Tracks/TRACKB{number}.lzc", prefix + ".BUN", f"{prefix}_{number}.BUN"


def convert(source, number: int, *, mesh: MeshConverter, texture: Converter) -> dict[str, bytes]:
    """Read an Xbox or GameCube Source and return TRACKB and both streams.

    Use mesh=xmesh.convert_root and texture=xtex.convert for Xbox. Separate
    TEX####TRACK.BIN files can use convert_section with the same callbacks.
    """
    names = _files(source, number)
    if not 0 < source.size(names[0]) <= MAX_TABLE:
        raise ValueError("invalid TRACKB file length")
    table = read_table(source.read(names[0]))
    records = {r.number: r for r in table.records}
    sizes = list(table.sizes)
    result = {}
    for file in (1, 2):
        if source.size(names[file]) != sizes[file]:
            raise ValueError(f"wrong size for {names[file]}")
        out = BytesIO()
        for r in _ordered(table.records, file):
            raw = source.read(names[file], r.offset, r.size)
            if len(raw) != r.size:
                raise ValueError(f"short section read for {r.name}")
            # A gap must itself be a complete padding chunk. For example,
            # four bytes left in a sector cannot hold the eight-byte header.
            padding = _padding(-out.tell(), 2048)
            offset = out.tell() + len(padding)
            try:
                data, kept = convert_section(
                    raw, mesh=mesh, texture=texture, source_offset=r.offset, output_offset=offset
                )
            except ValueError as exc:
                raise ValueError(f"{names[file]} {r.name} at {r.offset}: {exc}") from exc
            if offset + len(data) > MAX_STREAM:
                raise ValueError("converted stream exceeds size limit")
            out.write(padding)
            out.write(data)
            records[r.number] = replace(r, offset=offset, size=len(data), resident=kept)
        sizes[file] = out.tell()
        result[names[file]] = out.getvalue()
    result[names[0]] = _encode(Table(table.image, tuple(records.values()), tuple(sizes)))
    return result
