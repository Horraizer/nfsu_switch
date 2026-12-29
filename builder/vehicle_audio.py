"""Convert local console vehicle sound banks for the port's data readers."""

import argparse
from array import array
import hashlib
from pathlib import Path
import struct
import sys
import tempfile


class AudioError(ValueError):
    """Missing, unsupported or inconsistent vehicle bank data."""


def require(ok, message):
    if not ok:
        raise AudioError(message)


def bank_names():
    folders = ("Sound/CAR_", "Sound/IG_GLOBAL/", "Sound/TURBO/", "Sound/SKIDS/", "Sound/NOS/")
    lines = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
    names = tuple(n for n in lines if n.startswith(folders) and n.endswith(".abk"))
    require(hashlib.sha256("\n".join(names).encode("ascii")).hexdigest() ==
            "95b87d2c55cd60f5c26f5f47df6f2776427dcdcc0d44de0dff6037e46036cc42",
            "unexpected vehicle sound path list")
    return names


def _ima_steps():
    steps = (7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34,
             37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
             157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494,
             544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552,
             1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
             4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
             12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086,
             29794, 32767)
    table = []
    for index, step in enumerate(steps):
        row = []
        for code in range(16):
            change = (-1, -1, -1, -1, 2, 4, 6, 8)[code & 7]
            delta = step >> 3
            if code & 1:
                delta += step >> 2
            if code & 2:
                delta += step >> 1
            if code & 4:
                delta += step
            row.append((max(0, min(88, index + change)), -delta if code & 8 else delta))
        table.append(row)
    return table


_IMA = _ima_steps()


def _xbox(data, frames):
    require(len(data) == (frames + 63) // 64 * 36, "bad Xbox IMA length")
    out = array("h")
    for start in range(0, len(data), 36):
        sample, index, reserved = struct.unpack_from("<hBB", data, start)
        require(index <= 88 and not reserved, "bad Xbox IMA header")
        out.append(sample)
        # Header predictor is frame 0. The last high nibble is padding.
        for pos in range(min(63, frames - len(out))):
            packed = data[start + 4 + pos // 2]
            code = packed >> 4 if pos & 1 else packed & 15
            index, delta = _IMA[index][code]
            sample += delta
            sample = -32768 if sample < -32768 else 32767 if sample > 32767 else sample
            out.append(sample)
    if sys.byteorder == "big":
        out.byteswap()
    return out.tobytes()


def _ps2(data, frames):
    require(frames % 28 == 0 and len(data) == frames // 28 * 16, "bad PS2 length")
    coefficients = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
    out = array("h")
    last = older = 0
    for start in range(0, len(data), 16):
        index, shift = divmod(data[start], 16)
        require(index < 5 and shift <= 12 and data[start+1] in (0, 1, 2, 3, 6),
                "unsupported PS2 block")
        a, b = coefficients[index]
        for packed in data[start+2:start+16]:
            for nibble in (packed & 15, packed >> 4):
                value = ((nibble ^ 8) - 8) << (12 - shift)
                older, last = last, value + ((a * last + b * older) >> 6)
                out.append(-32768 if last < -32768 else 32767 if last > 32767 else last)
    if sys.byteorder == "big":
        out.byteswap()
    return out.tobytes()


def _gamecube(data, frames, coefficients):
    if coefficients is None:
        require(len(data) == frames * 2, "bad GC PCM length")
        out = array("h", data.tobytes())
        if sys.byteorder == "little":
            out.byteswap()
    else:
        require(len(coefficients) == 33 and len(data) == (frames + 13) // 14 * 8,
                "bad GC DSP length")
        coefs = struct.unpack_from(">16h", coefficients)
        out = array("h")
        last = older = 0
        for start in range(0, len(data), 8):
            index, shift = divmod(data[start], 16)
            require(index < 8, "bad GC DSP predictor")
            a, b = coefs[2 * index:2 * index + 2]
            for packed in data[start+1:start+8]:
                for nibble in (packed >> 4, packed & 15):
                    value = (((nibble ^ 8) - 8) << shift) + ((1024 + a * last + b * older) >> 11)
                    older, last = last, -32768 if value < -32768 else 32767 if value > 32767 else value
                    out.append(last)
        del out[frames:]
    if sys.byteorder == "big":
        out.byteswap()
    return out.tobytes()


def _patches(b, start, end, platform):
    require(b[start:start+4] == b"PT" + bytes((platform, 0)), "bad patch header")
    tags = {}
    p = start + 4
    end = min(end, start + 512)
    while p < end:
        tag = b[p]
        p += 1
        if tag == 255:
            return tags
        if tag in (252, 253):
            continue
        require(p < end and tag not in tags, "truncated or repeated patch")
        size = b[p]
        p += 1
        require((size <= 4 or (tag, size) in ((0x8f, 33), (0x8d, 5))) and p + size <= end,
                "invalid patch length")
        tags[tag] = b[p:p+size] if tag == 0x8f else int.from_bytes(b[p:p+size], "big")
        p += size
    raise AudioError("missing patch terminator")


def _read(b, p, width=4, big=False):
    require(0 <= p <= len(b) - width, "bank offset out of bounds")
    return int.from_bytes(b[p:p+width], "big" if big else "little")


def _write(b, p, value):
    struct.pack_into("<I", b, p, value)


def _pcm_bank(raw, base, limit):
    b = memoryview(raw)[base:limit]
    platform = raw[8]
    big = platform == 4
    require(b[:6] == (b"BNKb" if big else b"BNKl") + b"\x05\x00", "unsupported BNK")
    count = _read(b, 6, 2, big)
    size = _read(b, 8, big=big)
    payload = _read(b, 12, big=big)
    end = size + payload
    if big and not payload:
        # GC resident PCM banks include the samples in the first region.
        size = _patches(b, 24 + _read(b, 24, big=True), end, 6).get(0x88, 0)
    require(1 < count <= 1024 and 20 + count * 4 < size < end <= len(b),
            "bad bank dimensions")
    header = bytearray(struct.pack("<4sHHIII", b"BNKl", 5, count, 0, 0, 0))
    header.extend(bytes(count * 4))
    samples = []
    previous = size
    for i in range(count):
        slot = 20 + 4 * i
        rel = _read(b, slot, big=big)
        if not rel:
            continue
        head = slot + rel
        require(20 + count * 4 <= head < size, "bad sample header offset")
        tags = _patches(b, head, size, {2: 5, 3: 7, 4: 6}[platform])
        frames = tags.get(0x85, 0)
        rate = tags.get(0x84, 22050 if platform == 2 else 24000)
        start = tags.get(0x88, 0)
        codec = tags.get(0xa0)
        require(tags.get(0x82, 1) == 1, "expected mono sample")
        if platform == 3:
            require(codec == 20, "expected Xbox IMA")
            stop = start + (frames + 63) // 64 * 36
        elif platform == 2:
            require(codec is None, "expected PS2 ADPCM")
            stop = start + frames // 28 * 16
        else:
            require((codec is None and 0x8f not in tags) or (codec == 18 and 0x8f in tags),
                    "expected GC DSP or PCM")
            stop = start + ((frames + 13) // 14 * 8 if codec else frames * 2)
        require(8000 <= rate <= 192000 and previous <= start < stop <= end, "bad sample range")
        previous = stop
        if 0x86 in tags or 0x87 in tags:
            require(0 <= tags.get(0x86, -1) <= tags.get(0x87, -1) < frames, "bad sample loop")
        _write(header, slot, len(header) - slot)
        header.extend(b"PT\0\0\x80\x01\x02\xa0\x01\x08")
        for tag, value in ((0x85, frames), (0x84, rate), (0x86, tags.get(0x86)),
                           (0x87, tags.get(0x87))):
            if value is not None:
                header.extend(struct.pack(">BBI", tag, 4, value))
        header.extend(b"\x88\x04")
        samples.append((len(header), b[start:stop], frames, tags.get(0x8f)))
        header.extend(b"\0\0\0\0\xff")
        header.extend(bytes(-len(header) % 4))
    header.extend(bytes(-len(header) % 16))
    size = len(header)
    _write(header, 8, size)
    for field, data, frames, coefs in samples:
        struct.pack_into(">I", header, field, len(header))
        if platform == 3:
            header.extend(_xbox(data, frames))
        elif platform == 2:
            header.extend(_ps2(data, frames))
        else:
            header.extend(_gamecube(data, frames, coefs))
    _write(header, 12, len(header) - size)
    header.extend(bytes(-len(header) % 128))
    return header


# These records are data for EngineAudioGraph::compile. It accepts a small
# straight-line language with a callback table. Nothing here is executed.
_PS2_OPS = {
    (0x8e020000, 0xae000000): 3,
    (0x8e020000, 0x8e030004, 0x00431018): 24,
    (0x8e020000, 0x8e050004, 0x0045182a, 0x00a3100a): 33,
    (0x8e020000, 0x8e050004, 0x00a2182a, 0x00a3100a): 34,
    (0x8e020000, 0x8e030004, 0x00431021): 36,
}


def _descriptors(raw, start, end):
    """Xbox operation, fanout pairs (result is -1), node size."""
    p = start
    while p < end:
        code = _read(raw, p)
        p += 4
        if code == 255:
            require(p == end, "trailing graph data")
            return
        length = 8 * (code >> 8)
        require(p + length + 4 <= end, "bad graph fanout")
        moves = list(struct.iter_unpack("<ii", raw[p:p+length]))
        p += length
        yield code & 255, moves, _read(raw, p)
        p += 4
    raise AudioError("unterminated Xbox graph")


def _records(raw, start, end, big, locations):
    """Recognize only the exact authored GC or PS2 graph record forms."""
    if big:
        prefix = (0x9421ffd0, 0x90010000, 0x90610004, 0x7c0802a6,
                  0x90010008, 0x93c1000c, 0x93e10010, 0x7c7f1b78)
        suffix = (0x83e10010, 0x83c1000c, 0x80010008, 0x7c0803a6,
                  0x80610004, 0x80010000, 0x38210030, 0x4e800020)
        load, store, advance = 0x807f, 0x907f, 0x3bff
    else:
        prefix = (0x27bdffe0, 0x7fb00000, 0x7fbf0010, 0x0080802d)
        suffix = (0x7bbf0010, 0x7bb00000, 0x03e00008, 0x27bd0020)
        load, store, advance = 0x8e02, 0xae02, 0x2610
    require((end - start) % 4 == 0, "unaligned graph")
    words = struct.unpack((">" if big else "<") + str((end - start) // 4) + "I", raw[start:end])
    require(words[:len(prefix)] == prefix and words[-len(suffix):] == suffix,
            "unsupported graph boundaries")
    p, stop = len(prefix), len(words) - len(suffix)
    while p < stop:
        if words[p] == advance << 16:
            # Unused trigger has zero width in these banks.
            p += 1
            continue
        if big:
            require(words[p:p+2] == (0x7fe3fb78, 0x3d800000) and words[p+2] >> 16 == 0x618c
                    and words[p+3:p+5] == (0x7d8903a6, 0x4e800421), "unsupported GC graph")
            locations.append(start + 4 * p + 6)
            op = words[p+2] & 65535
            p += 5
        elif words[p] >> 8 == 0x0c0000 and words[p+1] == 0x0200202d:
            locations.append(start + 4 * p)
            op = words[p] & 255
            p += 2
        else:
            for pattern, op in _PS2_OPS.items():
                if words[p:p+len(pattern)] == pattern:
                    p += len(pattern)
                    break
            else:
                raise AudioError("unsupported PS2 graph")
        moves = []
        source = -1
        while p < stop and words[p] >> 16 in (load, store):
            if words[p] >> 16 == load:
                source = words[p] & 65535
            else:
                moves.append((source, ((words[p] & 65535) ^ 32768) - 32768))
            p += 1
        require(p < stop and words[p] >> 16 == advance, "missing node stride")
        yield op, moves, words[p] & 65535
        p += 1


def _operand(code, offset):
    if offset == 0:
        return bytes((code, 6))
    if 0 < offset < 128:
        return bytes((code, 0x46, offset))
    return struct.pack("<BBi", code, 0x86, offset)


_INLINE = {
    3: b"\x8b\x06\xc6\x06\x00",  # read and clear a one-shot trigger
    24: b"\x8b\x06\x0f\xaf\x46\x04",  # product
    33: b"\x8b\x06\x8b\x4e\x04\x3b\xc1\x7c\x02\x8b\xc1",  # min
    34: b"\x8b\x06\x8b\x4e\x04\x3b\xc1\x7f\x02\x8b\xc1",  # max
    36: b"\x8b\x06\x03\x46\x04",  # sum
}
_CALLBACKS = (0, 1, 4, 6, 7, 8, 10, 11, 12, 13, 15, 16, 17, 21, 22, 25, 27, 28, 29, 30, 31, 35)


def _program(nodes, start, data, length, players, locations):
    code = bytearray(b"\x56\x8b\x74\x24\x08")
    cursor = data + 24
    limit = data + length
    voices = []
    for op, moves, step in nodes:
        require(0 < step <= 127 and step % 4 == 0 and cursor + step <= limit, "bad graph node")
        if op == 27:
            voices.append(cursor - data)
        if op in _INLINE:
            if op != 3 or moves:
                code.extend(_INLINE[op])
        else:
            require(op in _CALLBACKS, "unknown graph callback")
            locations.append(start + len(code) + 2)
            code.extend(struct.pack("<BBI", 0x56, 0xe8, op))
        last = -1
        for source, dest in moves:
            require(source == -1 or (source % 4 == 0 and 0 <= source <= step - 4),
                    "graph read outside node")
            require(dest % 4 == 0 and data + 24 <= cursor + dest <= limit - 4,
                    "graph write outside template")
            if source != last:
                require(source != -1, "lost graph result")
                code.extend(_operand(0x8b, source))
                last = source
            code.extend(_operand(0x89, dest))
        code.extend((0x83, 0xc6, step))
        cursor += step
    require(cursor == limit and voices == players, "player or template mismatch")
    code.extend(b"\x5e\xc3")
    return code


def _gc_template(raw, out, data, nodes):
    """GC template words are mixed packed bytes, halfwords and words."""
    def swap(off, width=4):
        require(0 <= off <= len(out) - width, "bad GC field")
        out[off:off+width] = raw[off:off+width][::-1]

    def word(off):
        return _read(raw, off, big=True)

    for i in range(data, data + 24, 4):
        swap(i)
    p = data + 24
    for op, _, step in nodes:
        for i in range(0, step, 4):
            swap(p+i)
        packed = []
        if op in (13, 17, 21, 22, 28, 30):
            packed = [0]
        elif op == 1:
            packed = [16]
        elif op == 6:
            packed = [12]
        elif op == 27:
            packed = [12, 16, *range(28, step, 12)]
            table = word(p+4)
            swap(table)
            count = word(table)
            require(count <= (len(out) - table - 4) // 12, "bad sample table")
            for entry in range(table+4, table+4+12*count, 12):
                swap(entry+4)
                swap(entry+8)
        elif op == 15:
            table = word(p)
            width = raw[table]
            count = _read(raw, table+2, 2, big=True)
            require(width in (1, 2, 4) and table + 16 + width * count <= len(out),
                    "bad GC curve")
            swap(table+2, 2)
            for off in (4, 8, 12):
                swap(table+off)
            if width > 1:
                for item in range(count):
                    swap(table + 16 + width * item, width)
        elif op in (8, 12, 16):
            swap(p, 2)
            if op == 16:
                swap(p+2, 2)
                swap(p+4, 2)
                swap(p+6, 2)
            else:
                out[p+2:p+4] = raw[p+2:p+4]
            if op == 8:
                swap(p+8, 2)
                swap(p+10, 2)
                require(raw[p+2] == 1, "unsupported GC random list")
                out[p+16:p+step] = raw[p+16:p+step]
        for i in packed:
            out[p+i:p+i+4] = raw[p+i:p+i+4]
        p += step


def _convert_bank(raw):
    require(raw[:4] == b"ABKC" and len(raw) >= 92 and raw[8] in (2, 3, 4), "expected console ABKC")
    big = raw[8] == 4

    def word(off, size=4):
        return _read(raw, off, size, big)

    base, limit = word(32), word(48)
    pointers, names = word(52), word(56)
    require(word(20) == len(raw) and 92 <= base == word(24) <= 65536
            and base + word(36) == limit < len(raw), "inconsistent ABK layout")
    require(limit + 4 + 4 * word(limit) == pointers and pointers + 4 + 4 * word(pointers) == names,
            "inconsistent relocation tables")
    module, count = word(28), word(10, 2)
    require(count in (1, 2) and count == word(names), "inconsistent module count")
    template = word(module+44)
    out = bytearray(raw[:base])
    struct.pack_into("<H", out, 10, count)
    for field in range(12, 48, 4):
        _write(out, field, word(field))
    old, new = [], []
    for i in range(count):
        players = [word(module+60+4*j) for j in range(raw[module+36])]
        following = module + 60 + 4 * (len(players) + raw[module+39])
        start = word(module+40)
        end = word(following+40) if i+1 < count else template
        data, length = word(module+44), word(module+48)
        require(following <= start < end <= template <= data < data + length <= base,
                "module outside ABK")
        if raw[8] == 3:
            nodes = list(_descriptors(raw, start, end))
        else:
            nodes = list(_records(raw, start, end, big, old))
        code = _program(nodes, start, data, length, players, new)
        require(len(code) <= end - start, "graph too large for bank")
        out[start:end] = code.ljust(end-start, b"\0")
        if big:
            for field in (module, *range(module+40, following, 4)):
                _write(out, field, word(field))
            for field in (module+28, module+30):
                struct.pack_into("<H", out, field, word(field, 2))
            _gc_template(raw, out, data, nodes)
        module = following
    require(old == [word(off) for off in range(limit+4, pointers, 4)], "bad callback locations")
    out.extend(_pcm_bank(raw, base, limit))
    _write(out, 36, len(out) - base)
    _write(out, 48, len(out))
    out.extend(struct.pack("<I", len(new)))
    for offset in new:
        out.extend(struct.pack("<I", offset))
    _write(out, 52, len(out))
    for field in range(pointers, names, 4):
        out.extend(struct.pack("<I", word(field)))
    _write(out, 56, len(out))
    delta = len(out) - names
    out.extend(raw[names:])
    _write(out, names + delta, count)
    for index in range(count):
        field = names + 4 + 12 * index
        _write(out, field + delta, word(field))
        _write(out, field + delta + 4, word(field+4) + delta)
    _write(out, 20, len(out))
    return out


# Authorize the complete ordered set before interpreting any graph or writing
# a file. Each fingerprint hashes the concatenated binary SHA-256 digests of
# just the named vehicle banks. Do not accept an unknown graph revision.
_BANK_SETS = {
    "Original Xbox 45410047": "9f146aeeaa40a92015b302165063fbf42398d8aae98059a0b9675258a5ebd044",
    "GameCube USA GNDE69": "d584f6c8d42f472e6a1b399f1c27f81807a810deca13b06424c86fe465deb877",
    "PlayStation 2 USA SLUS_208.11": "a1bc076a3093a6c88b2b11e847cc7e57b3b8a87dbd2a718e65deb5cca3f61432",
}


def _read_set(source, names):
    require(source is not None and source.edition in _BANK_SETS, "unsupported console audio source")
    require(not getattr(getattr(source, "_image", None), "archive", False),
            "select an extracted ISO for vehicle audio")
    digest = hashlib.sha256()
    banks = []
    for name in names:
        try:
            size = source.size(name)
            require(92 <= size <= 1 << 20, f"unexpected bank size for {name}")
            data = source.read(name)
        except KeyError as exc:
            raise AudioError(f"missing {name}") from exc
        require(len(data) == size, f"short read for {name}")
        digest.update(hashlib.sha256(data).digest())
        banks.append(data)
    require(digest.hexdigest() == _BANK_SETS[source.edition],
            f"unrecognized or damaged {source.edition} vehicle bank set")
    return banks


def convert(source, destination):
    """Stage vehicle banks from an open console_source.Source and return relative paths."""
    root = Path(destination).resolve()
    target = root / "Sound"
    for directory in (root, *root.parents):
        if directory.exists():
            break
        require(directory.name.isascii(), "new output directories must use ASCII names")
    original = getattr(source, "_root", None)
    if original is not None:
        require(not root.is_relative_to(Path(original).resolve()), "output inside original game")
    require(not target.exists() and not target.is_symlink() and not target.is_junction(),
            "choose a staging root without an existing Sound directory")
    names = bank_names()
    banks = _read_set(source, names)
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="vehicle-", dir=root) as work:
        for name, raw in zip(names, banks):
            data = _convert_bank(raw)
            path = Path(work) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("xb") as stream:
                stream.write(data)
        (Path(work) / "Sound").rename(target)
    return names


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, type=Path, help="console directory or ISO")
    parser.add_argument("--output", required=True, type=Path, help="staging root without Sound")
    args = parser.parse_args(argv)
    try:
        import console_source
        source = console_source.open_source(args.input)
        names = convert(source, args.output)
    except ModuleNotFoundError as exc:
        print(f"Missing required reader module {exc.name}.", file=sys.stderr)
        return 1
    except (OSError, ValueError) as exc:
        message = str(exc).encode("ascii", "backslashreplace").decode()
        print(f"Vehicle audio failed. {message}", file=sys.stderr)
        return 1
    print(f"{source.edition}: converted {len(names)} vehicle banks.")
    print("Partial audio only. See VEHICLE_AUDIO.md for unsupported effects and runtime checks.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
