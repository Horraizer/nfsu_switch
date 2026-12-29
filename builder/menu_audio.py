"""Normalize verified local console front-end effects for the port's ABK reader.

Call convert(source, emit) after vehicle_audio has staged its Sound directory.
The race loader addresses countdown and go by sample ID. The menu loader
also checks a PC-only size, identity and layout before reading cue entries.
This converter does not change those checks or process any streams.
"""

import hashlib
import struct

if __package__:
    from . import vehicle_audio as audio
else:
    import vehicle_audio as audio


_COMMON = "Sound/GLOBAL/FE_COMMON_MB.abk"
_FE = "Sound/FE/FE_MB.abk"
# The checked editions have different graph and sample layouts. In particular
# the PS2 common bank has extra entries that must remain addressable.
_INPUTS = {
    "Original Xbox 45410047": (
        (129088, "09584f2e4e6ff04212852ec4416368d197ca7038002b9a9a5ad611b82bb27dea"),
        (2133532, "48fcf193049cbb7903a6846602c66c9d8404a6895013ffc7f9e4813e9fdb68b2")),
    "GameCube USA GNDE69": (
        (88704, "ac288780ce6882281cd5f3eaecbe37f7d20d7ecdb1c33577532a268a85c1bcc2"),
        (1450460, "b217769c57cc1602e0621d104ed282a93db112fd65542df861a721e19aef44c2")),
    "PlayStation 2 USA SLUS_208.11": (
        (113528, "5ed41b9a0f95811f3cce821bae25a2fa036d2b390beb03cef1127bd13d9b748c"),
        (1054784, "b25bcd94b30804e36503b594be7a9d048c28d6881cd8584b4af7572ac8cd7166")),
}


def bank_names():
    return _COMMON, _FE


def _read(source, name, expected):
    length, digest = expected
    try:
        audio.require(source.size(name) == length, f"Unexpected front-end bank size for {name}")
        raw = source.read(name)
    except KeyError as exc:
        raise audio.AudioError(f"Missing front-end bank {name}") from exc
    audio.require(len(raw) == length and hashlib.sha256(raw).hexdigest() == digest,
                  f"Unexpected front-end bank identity for {name}")
    return raw


def _pcm(raw, base, end):
    """Retain the original slot table, including aliases, and decode unique spans."""
    platform = raw[8]
    bank = memoryview(raw)[base:end]
    big = platform == 4
    count, size, payload = struct.unpack_from(">HII" if big else "<HII", bank, 6)
    audio.require(bank[:6] == (b"BNKb" if big else b"BNKl") + b"\x05\0"
                  and 20 + 4 * count < size < size + payload <= len(bank), "Bad FE bank")
    block_frames, block_size, patch, codec = {
        2: (28, 16, 5, None), 3: (64, 36, 7, 20), 4: (14, 8, 6, 18),
    }[platform]
    out = bytearray(struct.pack("<4sHHIII", b"BNKl", 5, count, 0, 0, 0) + bytes(4 * count))
    offsets = {}
    samples = bytearray()
    pointers = []
    previous = size
    for index in range(count):
        slot = 20 + index * 4
        relative = audio._read(bank, slot, big=big)
        if not relative:
            continue
        tags = audio._patches(bank, slot + relative, size, patch)
        frames, rate, start = tags[0x85], tags[0x84], tags[0x88]
        stop = start + ((frames + block_frames - 1) // block_frames) * block_size
        audio.require(tags.get(0xa0) == codec and tags.get(0x82, 1) == 1 and
                      8000 <= rate <= 192000 and size <= start < stop <= size + payload,
                      "Bad FE sample")
        # PS2 PlayCommonSample slots 5 and 18 share encoded data. Each has
        # its own PT record and identity, but only one physical PCM range.
        if start in offsets:
            audio.require(tags == offsets[start][0], "Conflicting FE sample alias")
        else:
            audio.require(previous <= start, "Overlapping FE sample ranges")
            previous = stop
            offsets[start] = (tags, len(samples))
            data = bank[start:stop]
            if platform == 3:
                samples.extend(audio._xbox(data, frames))
            elif platform == 4:
                samples.extend(audio._gamecube(data, frames, tags[0x8f]))
            else:
                samples.extend(audio._ps2(data, frames))
        audio._write(out, slot, len(out) - slot)
        out.extend(b"PT\0\0")
        out.extend((6, 1, tags[6], 0x13, 1, tags[0x13], 0xfd, 0x80, 1, 2, 0xa0, 1, 8))
        if 0x86 in tags or 0x87 in tags:
            audio.require(0 <= tags.get(0x86, -1) <= tags.get(0x87, -1) < frames,
                          "Bad FE sample loop")
        for tag in (0x85, 0x84, 0x86, 0x87):
            if tag in tags:
                out.extend(struct.pack(">BBI", tag, 4, tags[tag]))
        out.extend(b"\x88\x04")
        pointers.append((len(out), offsets[start][1]))
        out.extend(b"\0\0\0\0\xff")
        out.extend(bytes(-len(out) % 4))
    out.extend(bytes(-len(out) % 16))
    struct.pack_into("<II", out, 8, len(out), len(samples))
    for field, offset in pointers:
        struct.pack_into(">I", out, field, len(out) + offset)
    out.extend(samples)
    out.extend(bytes(-len(out) % 128))
    return out


def _convert(raw):
    # FE_MB contains three modules with two shared sample tables. Keep all
    # program starts and template offsets fixed, even for the loop player.
    big = raw[8] == 4

    def word(pos, width=4):
        return audio._read(raw, pos, width, big)

    count, module, base = word(10, 2), word(28), word(32)
    callbacks, pointers, labels = word(48), word(52), word(56)
    audio.require(raw[:4] == b"ABKC" and word(20) == len(raw) and base + word(36) == callbacks
                  and callbacks + 4 + 4 * word(callbacks) == pointers
                  and pointers + 4 + 4 * word(pointers) == labels
                  and word(labels) == count, "Invalid FE module directory")
    out = bytearray(raw[:base])
    struct.pack_into("<H", out, 10, count)
    for field in range(12, 48, 4):
        audio._write(out, field, word(field))
    first_template = word(module+44)
    old, new = [], []
    for index in range(count):
        players = [word(module + 60 + 4 * i) for i in range(raw[module+36])]
        following = module + 60 + 4 * (len(players) + raw[module+39])
        start = word(module+40)
        end = word(following+40) if index + 1 < count else first_template
        data, length = word(module+44), word(module+48)
        audio.require(following <= start < end <= first_template <= data < data + length <= base,
                      "Invalid FE module bounds")
        if raw[8] == 3:
            nodes = list(audio._descriptors(raw, start, end))
        else:
            nodes = list(audio._records(raw, start, end, big, old))
        program = audio._program(nodes, start, data, length, players, new)
        audio.require(len(program) <= end - start, "Oversized FE program")
        out[start:end] = program.ljust(end-start, b"\0")
        if big:
            for field in (module, *range(module+40, following, 4)):
                audio._write(out, field, word(field))
            for field in (module+28, module+30):
                struct.pack_into("<H", out, field, word(field, 2))
            audio._gc_template(raw, out, data, nodes)
        module = following
    audio.require(old == [word(p) for p in range(callbacks+4, pointers, 4)],
                  "Invalid FE callback table")
    out.extend(_pcm(raw, base, callbacks))
    audio._write(out, 36, len(out) - base)
    for field, offsets in ((48, new), (52, [word(p) for p in range(pointers+4, labels, 4)])):
        audio._write(out, field, len(out))
        out.extend(struct.pack(f"<{len(offsets)+1}I", len(offsets), *offsets))
    audio._write(out, 56, len(out))
    delta = len(out) - labels
    out.extend(raw[labels:])
    audio._write(out, labels + delta, count)
    for index in range(count):
        field = labels + 4 + 12 * index
        name = word(field+4)
        struct.pack_into("<II", out, field + delta, word(field), name + delta)
        if big:
            struct.pack_into("<HH", out, name + delta, word(name, 2), word(name+2, 2))
    audio._write(out, 20, len(out))
    return bytes(out)


def convert(source, emit):
    """Verify both source identities and finish both conversions before emitting."""
    expected = _INPUTS.get(getattr(source, "edition", None))
    audio.require(expected is not None, "Unsupported front-end audio edition")
    banks = [_read(source, name, pin) for name, pin in zip(bank_names(), expected)]
    results = [_convert(bank) for bank in banks]
    for name, data in zip(bank_names(), results):
        emit(name, data)
