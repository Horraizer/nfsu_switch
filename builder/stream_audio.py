"""Convert local console stream tables and their companion audio for the port.

The input is an open console_source.Source. The caller owns staging. No PC
files, external codecs, audio devices or intermediate audio files are used.
"""

import hashlib
import io
import struct

if __package__:
    from . import vehicle_audio as audio
else:
    import vehicle_audio as audio


# Base name, destination stream directory, bank id, stream count.
_STREAMS = (
    ("STRM_Music_UG0_MB", "SNDSTREAMS", 0x594, 27),
    ("STRM_English_Speech_MB", "SpeechStreams", 0x5d9, 277),
    ("STRM_SpecialStream_MB", "SNDSTREAMS", 0x593, 33),
)

# Each edition pins the ordered ABK and AST pairs, including the payloads.
# Checking just the table does not authenticate tracks with the same length.
_INPUTS = {
    "PlayStation 2 USA SLUS_208.11": (2, (
        (968, "14f5cd191068bc3e39e8eca1da19cae90e842c01c91c8298217637e7ea37b8c6",
         152024832, "78866bc6d7590980a929d1c0b7d9b83002cf600b2b10bee2f1f2fc1fa312bb17"),
        (3912, "ad7fa03c605a229c55aa6c4debc183f4d016579f0d746ce95f5edf7e7b55b16a",
         19960320, "cbd97cfe0d2c6641f6e558fb9c93c5ba2d3d00622b6a692f9374d4828ca84a5f"),
        (1100, "8a267d827fc1cce1a45a3a4916fe82ca48bea640e9ecf69947474d24ac6251f2",
         5499392, "ae22c685d66bbb14536ca4c1d5e388ed99c4cdb5460237470305859bdbec1c85"),
    )),
    "GameCube USA GNDE69": (4, (
        (1096, "337aadd20d212613aad65f400b1e1a5fdc65f780bd2589889c13037c0923d339",
         152024832, "7a1f5b402dfa76a1b99e4e71ea59d52049918fd3cd6862545f0bfd9d41f779bb"),
        (4040, "54140e30016cb79e7f5dcc39d78cd10d04c04702839a7d25c6c8625612ac9b66",
         19959424, "a13ef8317ed1f7a55aa40e846c9a03255525ef5b30bec1fef31ba0abd5a9674c"),
        (1100, "7b0c895bc0afde599d2679d13182ece101721238ece703f53471fc8ee01f5067",
         5499392, "e0b1b14f5a402f67216eb8f386de96c2acac8edc0e9659df70ff19f54c8e77d4"),
    )),
    "Original Xbox 45410047": (3, (
        (944, "340b59f801eeb39cbc85e792d1850e081b7227be80d93550a62f2654d127f436",
         152024832, "78f8bc88cc63ae883976f2cb7b1066432fd442f5a9cb44426a86fe64394f192d"),
        (3888, "5839c68e589d3a730334ce02d14032c8a182e7acb3fb2a83444045eb01d80efe",
         19959424, "ac6c1dbe0523eb48ea8e5c8eb3ee09b00b6aa946703c05d2fedc8e75439d29c9"),
        (948, "d5dd096596a608f6a993df77d46787cac8da07049c2fe03b1ba7a82afa095d23",
         5755136, "c538e5f4a23a1485c2ee8a0d83b20c72475d5f4b6106254922ca63dbad2a9be6"),
    )),
}


def bank_names():
    names = []
    for base, directory, _, _ in _STREAMS:
        names.extend((f"Sound/STRMBANK/{base}.abk", f"{directory}/{base}.ast"))
    return tuple(sorted(names))


def _offsets(bank, platform, bank_id, count, length):
    def word(pos, width=4):
        return audio._read(bank, pos, width, platform == 4)

    audio.require(len(bank) >= 92 and bank[:4] == b"ABKC" and bank[8] == platform
                  and word(10, 2) == 1 and word(16) == bank_id
                  and word(20) == len(bank) and not word(32), "Invalid stream bank")
    module = word(28)
    end = word(24)
    audio.require(92 <= module <= end - 64 and end <= len(bank)
                  and bank[module+36] == 1 and not bank[module+39], "Invalid stream module")
    player = word(module+44) + word(module+60)
    audio.require(module + 64 <= player <= end - 8, "Invalid stream player")
    table = word(player+4)
    audio.require(player + 8 <= table <= end - 4 - 12*count and word(table) == count,
                  "Invalid stream table")
    offsets = []
    for i in range(count):
        pos = table + 4 + i*12
        start = word(pos+4)
        audio.require(bank[pos:pos+4] == b"\x01\0\0\0" and not word(pos+8)
                      and start < length and start % 128 == 0
                      and (start > offsets[-1] if offsets else start == 0),
                      "Invalid stream entry")
        offsets.append(start)
    return offsets + [length]


def _stream_bank(bank_id, offsets):
    # Data-only ABKC for parse_abk. One 64-byte module with one player,
    # followed by its 8-byte descriptor and the little-endian stream table.
    # The port never uses or executes the console callback code.
    module = 92
    player = module + 64
    table = player + 8
    size = table + 4 + 12 * len(offsets)
    bank = bytearray(size)
    struct.pack_into("<4sIxxH4xIIII", bank, 0, b"ABKC", 0x101, 1, bank_id, size, size, module)
    bank[module + 36] = 1
    struct.pack_into("<II", bank, module + 44, player, 8)
    struct.pack_into("<II", bank, player + 4, table, len(offsets))
    for i, offset in enumerate(offsets):
        struct.pack_into("<III", bank, table + 4 + 12 * i, 1, offset, 0)
    return bytes(bank)


def _segment(raw, platform, output):
    # The block length is always little-endian. Only counts, frame totals
    # and channel offsets within blocks are big-endian on GameCube.
    big = platform == 4
    length = audio._read(raw, 4)
    audio.require(raw[:4] == b"SCHl" and 12 <= length <= min(512, len(raw)-12),
                  "Invalid stream header")
    tags = audio._patches(raw, 8, length, {2: 5, 3: 7, 4: 6}[platform])
    frames = tags.get(0x85, 0)
    channels = tags.get(0x82, 1)
    rate = tags.get(0x84, 22050 if platform == 2 else 24000)
    codec = tags.get(0xa0)
    audio.require(tags.get(0x80) == 3 and rate == 24000 and channels in (1, 2)
                  and 0 < frames <= 100000000 and (codec == 10 or (platform == 3 and codec == 20)),
                  "Unsupported stream format")
    blocks = audio._read(raw, length+8, big=big)
    audio.require(raw[length:length+8] == b"SCCl\x0c\0\0\0" and 0 < blocks <= len(raw)//16,
                  "Invalid stream block count")

    # Set the sample rate explicitly. The port otherwise defaults to 22050.
    # Keep EA-XA reset frames and predictor history intact across blocks.
    patches = bytearray(b"PT\0\0\x80\x01\x02\x85\x04")
    patches.extend(struct.pack(">I", frames))
    patches.extend(b"\x84\x02" + struct.pack(">H", rate))
    patches.extend((0x82, 1, channels, 0xa0, 1, 8 if codec == 20 else 10, 0xff))
    output.write(struct.pack("<4sI", b"SCHl", 8 + len(patches)))
    output.write(patches)
    output.write(struct.pack("<4sII", b"SCCl", 12, blocks))
    pos = length + 12
    total = 0
    header = 12 + 4*channels
    row = struct.Struct((">" if big else "<") + "I"*(channels+1))
    for _ in range(blocks):
        size = audio._read(raw, pos+4)
        audio.require(raw[pos:pos+4] == b"SCDl" and header < size <= min(2048, len(raw)-pos),
                      "Invalid stream block")
        count, *starts = row.unpack_from(raw, pos+8)
        total += count
        audio.require(0 < count <= 1624 and total <= frames and starts[0] == 0,
                      "Invalid stream frame count or offset")
        payload = memoryview(raw)[pos+header:pos+size]
        pos += size
        if codec == 20:
            # Xbox SpecialStream stores planar IMA, one header per 64 samples.
            stride = (count+63)//64 * 36
            audio.require(len(payload) == stride*channels and starts[-1] == stride*(channels-1),
                          "Invalid Xbox stream offsets")
            starts[-1] = count*2*(channels-1)
            payload = b"".join(audio._xbox(payload[c*stride:(c+1)*stride], count)
                               for c in range(channels))
        else:
            minimum = (count+27)//28 * 15
            audio.require(all(b-a >= minimum for a, b in zip(starts, starts[1:] + [len(payload)])),
                          "Invalid EA-XA stream offsets")
        output.write(struct.pack("<4sII", b"SCDl", header + len(payload), count))
        output.write(struct.pack("<" + "I"*channels, *starts))
        output.write(payload)
    audio.require(total == frames and raw[pos:pos+8] == b"SCEl\x08\0\0\0"
                  and 0 <= len(raw)-pos-8 < 128 and not any(raw[pos+8:]), "Invalid stream end")
    output.write(raw[pos:pos+8])
    output.write(bytes(-output.tell() % 128))


def _pair(source, platform, spec, pins):
    base, directory, bank_id, count = spec
    abk = f"Sound/STRMBANK/{base}.abk"
    ast = f"Sound/Streams/{base}.ast"
    bank_size, bank_digest, length, stream_digest = pins
    audio.require(source.size(abk) == bank_size and source.size(ast) == length,
                  f"Unexpected stream pair size for {base}")
    bank = source.read(abk)
    audio.require(len(bank) == bank_size and hashlib.sha256(bank).hexdigest() == bank_digest,
                  f"Unexpected bank identity for {base}")
    offsets = _offsets(bank, platform, bank_id, count, length)
    output = io.BytesIO()
    digest = hashlib.sha256()
    converted = []
    for start, end in zip(offsets, offsets[1:]):
        audio.require(0 < end-start <= 16 << 20, "Excessive stream segment")
        raw = source.read(ast, start, end-start)
        audio.require(len(raw) == end-start, f"Short stream read for {base}")
        digest.update(raw)
        converted.append(output.tell())
        _segment(raw, platform, output)
    audio.require(digest.hexdigest() == stream_digest, f"Unexpected stream identity for {base}")
    return {abk: _stream_bank(bank_id, converted), f"{directory}/{base}.ast": output.getvalue()}


def convert(source, emit):
    """Validate and convert all three pairs before handing any bytes to emit."""
    edition = _INPUTS.get(getattr(source, "edition", None))
    audio.require(edition is not None, "Unsupported stream audio edition")
    audio.require(not getattr(getattr(source, "_image", None), "archive", False),
                  "Select an extracted disc image for stream audio")
    platform, pins = edition
    results = {}
    try:
        for spec, identity in zip(_STREAMS, pins):
            results.update(_pair(source, platform, spec, identity))
    except KeyError as exc:
        raise audio.AudioError(f"Missing stream audio resource {exc}") from exc
    for name in bank_names():
        emit(name, results.pop(name))
