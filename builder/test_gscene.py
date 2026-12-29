"""Synthetic EAGL records for py -3.12 -B builder/test_gscene.py."""

from struct import pack, pack_into, unpack_from
import unittest

if __package__:
    from . import gscene
else:
    import gscene


def container(data, symbols, relocations=()):
    """Little-endian object with a single writable data section."""
    names = bytearray(b"\0")
    rows = bytearray(32)
    for name, address in symbols:
        rows.extend(pack("<IIIBBH", len(names), address, 4, 17, 0, 1))
        names.extend(name + b"\0")
    obj = bytearray(64)
    obj[:7] = b"\x7fELF\x01\x01\x01"
    pack_into("<HHI", obj, 16, 1, 8, 1)
    sections = [bytes(40)]

    def section(kind, value, flags=0, link=0, info=0, stride=0):
        obj.extend(bytes(-len(obj) % 16))
        sections.append(pack("<10I", 0, kind, flags, 0, len(obj), len(value),
                             link, info, 16, stride))
        obj.extend(value)

    section(1, data, flags=3)
    section(3, bytes(1))
    section(3, names)
    section(2, rows, link=3, info=2, stride=16)
    if relocations:
        entries = b"".join(pack("<II", p, 258) for p in relocations)
        section(9, entries, link=4, info=1, stride=8)
    pack_into("<I", obj, 32, len(obj))
    pack_into("<HHH", obj, 46, 40, len(sections), 2)
    obj.extend(b"".join(sections))
    tag = 0xE34010 if relocations else 0xE34009
    return pack("<II", tag, len(obj) + 8) + b"\x11" * 8 + obj


def skeleton():
    d = bytearray(pack(">I12xI12x", 0, 1))
    d.extend(pack(">HHIII", 0x1414, 20, 0, 2, 0))
    for i in range(2):
        d.extend(pack(">3fi8f16f", 1, 1, 1, i - 1, 0, 0, 0, 1, 4.5 * i, -7, 0, 0,
                      *[float(j + 1) for j in range(16)]))
    d.extend(bytes(16))
    symbols = [(b"__Skeleton:::ROOT", 32), (b"__Bone:::ROOT.One", 0),
               (b"__Bone:::ROOT.Two", 16)]
    return container(d, symbols)


def animation(kind, bits=16):
    """Three frames, including a partial final block for types 17/20/21."""
    d = bytearray(b"\0clip\0" + bytes(10))
    d.extend(pack(">IHH4B", 1, 1, 1, 30, 48, 48, 48))
    slots = []
    at = {"curve": len(d)}
    if kind in (10, 11):
        n = 4 if kind == 11 else 1
        d.extend(pack(">HBB", n, bits, 0))
        d.extend(pack(">3f", -2.5, 0.25, 0.5) * n)
        at["samples"] = len(d)
        d.extend((b"\x23" if bits == 8 else b"\x23\x45") * 3 * n)
        d.extend(bytes(-len(d) % 4))
        channel = len(d)
        d.extend(pack(">HH", kind, 0x1414) + pack("<I", at["curve"]) + pack(">HH", 3, 16))
        slots.append(channel + 4)
    else:
        q = kind == 17
        dims = 1 if kind == 21 else 3
        d.extend(bytes(4) if q else pack(">H2x", 8))
        channel = len(d)
        d.extend(pack(">HH", kind, 0x1414))
        if q:
            d.extend(pack(">HBBI", 3, 1, 1, 0) + pack("<I", at["curve"]) + b"\x01\0")
            d.extend(pack(">6H", 17, 18, 19, 20, 21, 22))
            slots.append(channel + 12)
        else:
            d.extend(pack("<II", at["curve"], 0) + pack(">HHBB2x", 3, 1, 1, 1))
            d.extend(pack(">f", 2.25) * (2 * dims) + pack(">H", 41) * (2 * dims))
            slots.append(channel + 4)
        at["samples"] = len(d)
        d.extend(pack(">H", 0x1234) * dims + bytes(range(1, dims + 1)) + b"\0")
        at["partial"] = len(d)
        d.extend(pack(">H", 0xABCD) * dims)
        d.extend(b"\x01\0" if q else pack(">H", 20))
        d.extend(bytes(-len(d) % (2 if q else 4)))
        at["fixed"] = len(d)
        d.extend(pack(">H", 0x1234) * 3 if q else pack(">f", 1.5) * dims)

    at["channel"] = channel
    d.extend(bytes(-len(d) % 4))
    clip = len(d)
    d.extend(pack(">HH", 15, 0x1414) + pack("<I", 16) + pack(">HH", 1, 3) + pack("<I", channel))
    ptr = len(d)
    d.extend(pack("<II", clip, 1))
    bank = len(d)
    d.extend(pack(">III", 24, 1, 0) + pack("<III", ptr, ptr + 4, 0))
    slots.extend((clip + 4, clip + 12, ptr, ptr + 4, bank + 8, bank + 12, bank + 16))
    at.update(clip=clip, bank=bank)
    raw = container(d, [(b"__AnimationBank:::bank", bank)], slots)
    return raw, {key: 80 + pos for key, pos in at.items()}


class SceneTests(unittest.TestCase):
    def test_mixed_bank(self):
        prefix = pack("<II8s", 0x34026, 8, b"original")
        raw = prefix + skeleton()
        out = gscene.bank(raw)
        start = len(prefix) + 80
        self.assertEqual(out[:start], raw[:start])
        self.assertEqual(out[start + 272:], raw[start + 272:])
        self.assertEqual(unpack_from("<I", out, start + 40), (2,))
        self.assertEqual(unpack_from("<i", out, start + 60), (-1,))
        self.assertEqual(unpack_from("<2f", out, start + 192), (4.5, -7))
        self.assertEqual(unpack_from("<f", out, start + 268), (16,))
        self.assertEqual(len(out), len(raw))
        with self.assertRaises(ValueError):
            gscene.bank(out)

    def test_scalar_curves_and_little_endian_pointers(self):
        for kind in (10, 11):
            for bits in (8, 16):
                with self.subTest(kind=kind, bits=bits):
                    raw, p = animation(kind, bits)
                    out = gscene.stream(raw)
                    self.assertEqual(len(raw), len(out))
                    self.assertEqual(unpack_from("<3f", out, p["curve"] + 4), (-2.5, 0.25, 0.5))
                    self.assertEqual(unpack_from("<HHIHH", out, p["channel"]),
                                     (kind, 0x1414, p["curve"] - 80, 3, 16))
                    self.assertEqual(out[p["samples"]], 0x23 if bits == 8 else 0x45)
                    self.assertEqual(out[p["clip"] + 12:p["bank"]], raw[p["clip"] + 12:p["bank"]])
                    with self.assertRaises(ValueError):
                        gscene.stream(out)

    def test_blocks_preserve_byte_deltas(self):
        for kind in (17, 20, 21):
            with self.subTest(kind=kind):
                raw, at = animation(kind)
                out = gscene.stream(raw)
                dims = 1 if kind == 21 else 3
                self.assertEqual(unpack_from("<H", out, at["samples"]), (0x1234,))
                self.assertEqual(unpack_from("<H", out, at["partial"]), (0xABCD,))
                p = at["samples"] + 2 * dims
                self.assertEqual(out[p:p + dims], bytes(range(1, dims + 1)))
                if kind == 17:
                    self.assertEqual(unpack_from("<3H", out, at["fixed"]), (0x1234,) * 3)
                else:
                    self.assertEqual(unpack_from("<H", out, at["curve"]), (8,))
                    self.assertEqual(unpack_from("<f", out, at["fixed"]), (1.5,))

    def test_bad_skeleton(self):
        for offset, fmt, value in ((40, ">I", 65), (60, ">i", 1), (172, ">i", 1),
                                   (48, ">f", float("nan"))):
            raw = bytearray(skeleton())
            pack_into(fmt, raw, 80 + offset, value)
            with self.assertRaises(ValueError):
                gscene.bank(bytes(raw))

    def test_bad_channels_and_bounds(self):
        raw, at = animation(20)
        for pos, fmt, val in ((12, "B", 0), (16 + 32, "<I", 0xFFFFFFFF),
                              (at["bank"] + 4, ">I", 1024), (at["clip"] + 12, "<I", 0xFFFF),
                              (at["channel"], ">H", 33), (at["channel"] + 16, "B", 16),
                              (at["curve"], ">H", 23), (at["fixed"], ">f", float("inf"))):
            bad = bytearray(raw)
            pack_into(fmt, bad, pos, val)
            with self.assertRaises(ValueError):
                gscene.stream(bytes(bad))
        for bad in (raw[:-1], b"short", skeleton(), pack("<II", 0xE34011, 0)):
            with self.assertRaises(ValueError):
                gscene.stream(bad)
        with self.assertRaises(ValueError):
            gscene.bank(raw)

    def test_optional_pack(self):
        for data in (b"", pack("<II", 0xB3300000, 0)):
            self.assertEqual(gscene.stream(data), data)


if __name__ == "__main__":
    unittest.main()
