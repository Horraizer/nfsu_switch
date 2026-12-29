"""GameCube EAGL scene data for the port's little-endian StartCrowd reader.

Use bank() after banks.convert on Global/INGAMEB.BUN and stream() after
world.convert on the shared track stream. Section sizes and offsets do not
change. The ELF containers and their relocation slots are little-endian
already. Only typed numeric data inside their payloads needs conversion.
"""

from math import isfinite
from struct import iter_unpack, unpack_from


_SKELETON = 0xE34009
_ANIMATION = 0xE34010
# Rig signatures and pose sizes in the ROOT, Bip02/03 and Bip01/04-07 banks.
_JOINTS = {0x1414: 2, 0xEBD7: 24, 0xC6C5: 35}


def _check(ok, reason):
    if not ok:
        raise ValueError(reason)


def _align(n, stride):
    return (n + stride - 1) & -stride


def _span(data, at, size):
    _check(0 <= at <= len(data) and 0 <= size <= len(data) - at,
           f"EAGL range {at}+{size} exceeds {len(data)} bytes")


def _name(data, at):
    _span(data, at, 1)
    stop = data.find(b"\0", at, at + 256)
    _check(stop > at and all(32 <= c < 127 for c in data[at:stop]), "bad EAGL name")
    return data[at:stop]


class _Payload:
    """Read the immutable source even when several clips share one table."""

    def __init__(self, data, relocations):
        self.data = data
        self.out = bytearray(data)
        self.used = bytearray(len(data))
        self.relocations = relocations
        self.shared = set()

    def claim(self, at, size):
        _span(self.data, at, size)
        _check(self.used.find(b"\1", at, at + size) < 0, "overlapping EAGL records")
        self.used[at:at + size] = b"\1" * size

    def pointer(self, at):
        _span(self.data, at, 4)
        _check(at in self.relocations, f"missing EAGL relocation at {at}")
        self.relocations.remove(at)
        value, = unpack_from("<I", self.data, at)
        _span(self.data, value, 1)
        return value

    def swap(self, at, count, width=2):
        size = count * width
        _span(self.data, at, size)
        end = at + size
        for i in range(width):
            self.out[at + i:end:width] = self.data[at + width - 1 - i:end:width]

    def floats(self, at, count):
        self.swap(at, count, 4)
        _check(all(map(isfinite, unpack_from(f">{count}f", self.data, at))),
               "non-finite EAGL value")

    def skeleton(self, at, bones):
        d = self.data
        _span(d, at, 16)
        rig, size, reserved, count, tail = unpack_from(">HHIII", d, at)
        _check(_JOINTS.get(rig) == count and size == count * 10 and not (reserved or tail),
               "unsupported GameCube skeleton declaration")
        _check(at == count * 16 and len(d) == at + 16 + count * 112 + 16
               and sorted(bones) == list(range(0, at, 16)), "invalid skeleton table")
        self.swap(at, 2)
        self.swap(at + 4, 3, 4)
        for i in range(count):
            _check(unpack_from(">4I", d, 16 * i) == (i, 0, 0, 0), "invalid bone index")
            self.swap(16 * i, 1, 4)
            start = at + 16 + i * 112
            parent, = unpack_from(">i", d, start + 12)
            _check((parent == -1 if not i else 0 <= parent < i), "invalid bone parent")
            self.floats(start, 3)
            self.swap(start + 12, 1, 4)
            self.floats(start + 16, 24)

    def indices(self, at, n, joints, dims, quaternion=False):
        if not n:
            return ()
        width = 1 if quaternion else 2
        _span(self.data, at, n * width)
        if quaternion:
            values = self.data[at:at + n]
            _check(max(values) < joints, "quaternion bone outside skeleton")
        else:
            values = unpack_from(f">{n}H", self.data, at)
            _check(all(i // 12 < joints and i % 12 + dims <= 12 for i in values),
                   "animation component outside skeleton")
            self.swap(at, n)
        return tuple(values)

    def scalar(self, at, kind, frames, joints):
        # Types 10/11 are independent scalar curves, including the four
        # components of a quaternion. Their indices address pose floats.
        d = self.data
        start = self.pointer(at + 4)
        _span(d, start, 4)
        n, bits, reserved = unpack_from(">HBB", d, start)
        dims = 4 if kind == 11 else 1
        _check(0 < n <= 12 * joints and n % dims == 0 and bits in (8, 16) and not reserved,
               "unsupported scalar delta declaration")
        _check(unpack_from(">H", d, at + 8)[0] == frames, "scalar frame count mismatch")
        values = start + 4 + 12 * n
        end = values + frames * n * (bits // 8)
        _check(_align(end, 4) == at, "invalid scalar delta span")
        self.claim(start, end - start)
        self.claim(at, 10 + 2 * (n // dims))
        self.swap(at + 8, 1)
        indices = self.indices(at + 10, n // dims, joints, dims)
        _check(len(set(indices)) == len(indices), "duplicate scalar channel index")
        self.swap(start, 1)
        self.floats(start + 4, 3 * n)
        if bits == 16:
            self.swap(values, frames * n)

    def blocked(self, at, kind, frames, joints):
        # Type 17 uses bone numbers, type 20/21 use float offsets. Block
        # starts are absolute words followed by byte deltas. Do not swap
        # those deltas, byte indices, shift counts or alignment bytes.
        d = self.data
        q = kind == 17
        dims = 1 if kind == 21 else 3
        offset = at + (4 if q else 12)
        count = d[at + 6] if q else unpack_from(">H", d, at + 14)[0]
        fixed = d[at + (7 if q else 17)]
        _check(unpack_from(">H", d, offset)[0] == frames and d[at + 16] <= 8
               and not any(d[at + 8:at + 12]), "invalid blocked animation header")
        _check(0 < count + fixed <= (joints if q else 12 * joints) and count <= 192,
               "invalid blocked channel count")
        self.swap(offset, 1 if q else 2)
        ptr = at + (12 if q else 4)
        active = ()
        if count:
            index = self.pointer(ptr)
            table = (index, count, q)
            if table not in self.shared:
                self.claim(index, count if q else 2 * count)
                self.shared.add(table)
            active = self.indices(index, count, joints, dims, q)
        else:
            _check(not any(d[ptr:ptr + 4]), "unexpected empty animation pointer")

        block = 1 << d[at + 16]
        head = at + (18 if q else 20)
        first = head + 12 * count * (1 if q else dims)
        stride = _align((block + 1) * count * dims, 2)
        full, partial = divmod(frames, block)
        tail = first + full * stride
        if partial:
            tail += (partial + 1) * count * dims
        if not q:
            tail = _align(tail, 2)
        constants = _align(tail + fixed * (1 if q else 2), 2 if q else 4)
        end = constants + fixed * (6 if q else 4 * dims)
        self.claim(at, end - at)
        if q:
            self.swap(head, count * 6)
        else:
            for i in range(count):
                p = head + i * 12 * dims
                self.floats(p, 2 * dims)
                self.swap(p + 8 * dims, 2 * dims)
        if count:
            for i in range(full + bool(partial)):
                self.swap(first + i * stride, count * dims)
        static = self.indices(tail, fixed, joints, dims, q)
        _check(len(set(active + static)) == count + fixed, "duplicate blocked channel index")
        if q:
            self.swap(constants, fixed * 3)
        else:
            self.floats(constants, fixed * dims)

    def animation(self, at):
        d = self.data
        self.claim(at, 24)
        size, count = unpack_from(">II", d, at)
        _check(size == 24 and 0 < count < 1024 and self.pointer(at + 8) == 0,
               "invalid GameCube animation bank")
        self.swap(at, 2, 4)
        clips = self.pointer(at + 12)
        names = self.pointer(at + 16)
        self.claim(clips, count * 4)
        self.claim(names, count * 4)
        for i in range(count):
            start = self.pointer(names + 4 * i)
            name = _name(d, start)
            self.claim(start, len(name) + 1)
            clip = self.pointer(clips + 4 * i)
            _span(d, clip, 12)
            tag, rig, channels, frames = unpack_from(">HH4xHH", d, clip)
            joints = _JOINTS.get(rig)
            _check(tag == 15 and joints and channels in (1, 3) and 0 < frames <= 1024,
                   f"unsupported EAGL clip {name!r}")
            self.claim(clip, 12 + 4 * channels)
            self.swap(clip, 2)
            self.swap(clip + 8, 2)
            timing = self.pointer(clip + 4)
            self.claim(timing, 12)
            _check(unpack_from(">IHH", d, timing) == (1, 1, 1), "unknown EAGL timing record")
            self.swap(timing, 1, 4)
            self.swap(timing + 4, 2)
            for k in range(channels):
                p = self.pointer(clip + 12 + 4 * k)
                _span(d, p, 10)
                kind, signature = unpack_from(">HH", d, p)
                _check(signature == rig, "channel rig does not match compound clip")
                self.swap(p, 2)
                if kind in (10, 11):
                    self.scalar(p, kind, frames, joints)
                elif kind in (17, 20, 21):
                    _span(d, p, 18 if kind == 17 else 20)
                    self.blocked(p, kind, frames, joints)
                else:
                    raise ValueError(f"unknown EAGL animation channel {kind}")


def _elf(raw, skeleton):
    # This is the EAGL data container used by eagl::Elf. No loader or code
    # sections are required. Section, symbol and relocation tables stay intact.
    _span(raw, 0, 52)
    _check(raw[:7] == b"\x7fELF\x01\x01\x01" and unpack_from("<HH", raw, 16) == (1, 8),
           "expected a GameCube EAGL data container")
    table, = unpack_from("<I", raw, 32)
    stride, count = unpack_from("<HH", raw, 46)
    _check(stride == 40 and count == (5 if skeleton else 6), "unsupported EAGL section table")
    _span(raw, table, count * 40)
    sections = [unpack_from("<10I", raw, table + 40 * i) for i in range(count)]
    kinds = [0, 1, 3, 3, 2] + ([] if skeleton else [9])
    _check([s[1] for s in sections] == kinds and sections[1][2] == 3,
           "unexpected EAGL section types")
    previous = 52
    for section in sections[1:]:
        start, size = section[4:6]
        _check(previous <= start <= table and size <= table - start,
               "overlapping or truncated EAGL section")
        previous = start + size
    start, size = sections[1][4:6]
    _check(start % 16 == 0 and 0 < size <= 1 << 20, "invalid EAGL payload")
    data = raw[start:start + size]
    strings, length = sections[3][4:6]
    names = raw[strings:strings + length]
    sym = sections[4]
    _check(sym[6] == 3 and sym[9] == 16 and sym[5] % 16 == 0 and sym[5] <= 128 * 16,
           "invalid EAGL symbol table")
    address = None
    bones = []
    for index, value in iter_unpack("<II8x", raw[sym[4]:sym[4] + sym[5]]):
        if not index:
            continue
        name = _name(names, index)
        if name.startswith(b"__LASTCHANGELIST:::"):
            continue
        if skeleton and name.startswith(b"__Bone:::"):
            bones.append(value)
            continue
        expected = name.startswith(b"__Skeleton:::") if skeleton else name == b"__AnimationBank:::bank"
        _check(expected and address is None, f"unexpected EAGL symbol {name!r}")
        address = value
    _check(address is not None, "missing EAGL bank symbol")

    pointers = set()
    if not skeleton:
        rel = sections[5]
        _check(rel[6:8] == (4, 1) and rel[9] == 8 and rel[5] % 8 == 0 and rel[5] <= 16384 * 8,
               "invalid EAGL pointer table")
        for p, kind in iter_unpack("<II", raw[rel[4]:rel[4] + rel[5]]):
            _check(kind == 258 and p % 4 == 0 and p + 4 <= size and p not in pointers,
                   "invalid EAGL pointer record")
            pointers.add(p)
    payload = _Payload(data, pointers)
    if skeleton:
        payload.skeleton(address, bones)
    else:
        payload.animation(address)
        _check(not pointers, "unrecognized EAGL relocation slots")
    return start, payload.out


def _convert(data, common):
    limit = (32 if common else 256) << 20
    _check(isinstance(data, bytes) and len(data) <= limit, "invalid GameCube scene input")
    out = bytearray(data)
    cursor = count = skeletons = 0
    while cursor < len(data):
        count += 1
        _check(count <= 200000 and len(data) - cursor >= 8, "invalid scene chunk header")
        tag, size = unpack_from("<II", data, cursor)
        body = cursor + 8
        _span(data, body, size)
        cursor = body + size
        if tag not in (_SKELETON, _ANIMATION):
            # Mixed INGAMEB has many unrelated resources. The stream
            # adapter accepts the same non-animation chunks as world.py.
            if common:
                _check(tag & 0xFFFFFF00 != 0xE34000, f"unknown EAGL chunk 0x{tag:x}")
            else:
                _check(tag in (0, 0x34035, 0x80034100, 0x80134000, 0xB0300100, 0xB3300000),
                       f"unknown GameCube stream chunk 0x{tag:x}")
            continue
        skeleton = tag == _SKELETON
        _check(not skeleton or common, "skeleton in track animation stream")
        skeletons += skeleton
        at = _align(body, 16)
        _check(at < cursor and size <= 2 << 20 and data[body:at] == b"\x11" * (at - body),
               "invalid scene container size or padding")
        try:
            offset, result = _elf(data[at:cursor], skeleton)
        except ValueError as exc:
            raise ValueError(f"scene chunk 0x{tag:x} at 0x{body - 8:x}: {exc}") from exc
        out[at + offset:at + offset + len(result)] = result
    _check(not common or skeletons, "no GameCube skeletons in INGAMEB")
    return bytes(out)


def bank(data: bytes) -> bytes:
    """Convert scene resources in the mixed GameCube INGAMEB bank once."""
    return _convert(data, True)


def stream(data: bytes) -> bytes:
    """Convert embedded scene banks. Empty and texture-only streams are valid."""
    return _convert(data, False)
