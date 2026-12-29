"""Offline regression tests for xmesh. Run with python -B builder/test_xmesh.py."""

import struct
import unittest

if __package__:
    from . import xmesh
else:
    import xmesh


def word(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def children(data, parent):
    pos = parent + 8
    end = pos + word(data, parent + 4)
    while pos < end:
        yield word(data, pos), pos
        pos += 8 + word(data, pos + 4)
    if pos != end:
        raise AssertionError("child crosses container boundary")


def fixture(strides=(36, 24), *, car=True, base=0):
    """Two indexed draws per mesh. A zero stride is a source-only empty entry."""
    data = bytearray()

    def start(kind):
        a = len(data)
        data.extend(struct.pack("<II", kind, 0))
        return a

    def finish(a):
        struct.pack_into("<I", data, a + 4, len(data) - a - 8)

    def write(kind, raw, align=1):
        a = start(kind)
        while (base + len(data)) % align:
            data.append(0x11)
        payload = len(data)
        data.extend(raw)
        finish(a)
        return payload

    root = start(0x80134000)
    write(0, bytes(-base % 16))
    head = start(0x80134001)
    info = write(0x134002, bytes(128))
    struct.pack_into("<I", data, info + 12, len(strides))
    hashes = [0x11000011 + 33 * i for i in range(len(strides))]
    write(0x134003, b"".join(struct.pack("<II", h, 0) for h in hashes))
    if car:
        directory = write(0x134004, bytes(20 * len(strides)))
    write(0x80134008, b"")
    finish(head)

    for i, stride in enumerate(strides):
        if car:
            write(0, bytes(-(base + len(data) + 8) % 128))
        mesh = start(0x80134010)
        meta = bytearray(176)
        struct.pack_into("<II", meta, 16, hashes[i], 3 if stride else 0)
        meta[25] = 2 if stride else 0
        meta[26] = 1 if stride and i == 0 else 0
        meta[148:154] = b"TEST_A"
        write(0x134011, meta, 16)
        write(0x134012, struct.pack("<4I", 17, 0, 19, 0) if stride else b"")
        if meta[26]:
            write(0x134013, struct.pack("<II", 23, 0))
        if stride:
            write(0x13401A, bytes(range(80)), 16)

        geometry = start(0x80134100)
        flags = {0: 0, 24: 0, 36: 0x4180, 56: 0x4081}[stride]
        write(0x134B00, struct.pack("<I4H40x", 15, flags, 4 if stride else 0,
                                    3 if stride else 0, stride or 24), 16)
        vertices = bytearray()
        if stride:
            for x, y in ((0, 0), (1, 0), (1, 1), (0, 1)):
                vertices.extend(struct.pack("<3f", x, y, 0))
                if stride == 56:
                    vertices.extend(struct.pack("<3f4H", .75, .25, 0, 6, 9, 0, 0))
                vertices.extend(struct.pack("<I2f", 0x11223344, x, y))
                if stride in (36, 56):
                    vertices.extend(struct.pack("<3f", 0, 1, 0))
        write(0x134B01, vertices, 128)
        materials = bytearray()
        if stride:
            for first, count, slot in ((0, 3, 1), (3, 3, 0), (6, 0, 0)):
                materials.extend(struct.pack("<6f5IB19s", -1, -2, -3, 1, 2, 3,
                                             count, slot, 0x1234, first, 0,
                                             0 if meta[26] else 255, bytes(range(19))))
        write(0x134B02, materials, 16)
        write(0x134B03, struct.pack("<6H", 0, 1, 2, 2, 3, 0) if stride else b"", 16)
        finish(geometry)
        finish(mesh)
        if car:
            struct.pack_into("<5I", data, directory + i * 20,
                             hashes[i], mesh, len(data) - mesh, 0, 0)
    finish(root)
    if car:
        write(0, bytes(-(len(data) + 8) % 16))
        struct.pack_into("<II", data, info + 104, len(data), 12)
        write(0x80034020, b"tail")
    return bytes(data)


class TranslationTests(unittest.TestCase):
    def payload(self, data, pos, align=1, base=0):
        start = pos + 8
        aligned = start + (-(base + start) % align)
        self.assertEqual(data[start:aligned], b"\x11" * (aligned - start))
        return data[aligned:start + word(data, pos + 4)]

    def test_directory_and_buffers(self):
        data = xmesh.convert(fixture((36, 0, 24)))
        root = list(children(data, 0))
        self.assertEqual(root[:2], [(0, 8), (0x80134001, 16)])
        head = dict(children(data, 16))
        info = self.payload(data, head[0x134002])
        self.assertEqual(word(info, 12), 2)
        self.assertEqual(word(info, 104), len(data) - 12)
        self.assertEqual(data[-12:], struct.pack("<II4s", 0x80034020, 4, b"tail"))
        directory = self.payload(data, head[0x134004])
        hashes = self.payload(data, head[0x134003])
        meshes = [pos for k, pos in root if k == 0x80134010]
        self.assertEqual(len(meshes), 2)
        for i, pos in enumerate(meshes):
            self.assertEqual(pos % 128, 0)
            key = 0x11000011 + i * 66
            self.assertEqual(word(hashes, 8 * i), key)
            self.assertEqual(struct.unpack_from("<5I", directory, i * 20),
                             (key, pos, 8 + word(data, pos + 4), 0, 0))
            solid = dict(children(data, pos))
            self.assertEqual(word(self.payload(data, solid[0x134011]), 20), 2)
            self.assertEqual(self.payload(data, solid[0x13401A], 16), bytes(range(80)))
            self.assertEqual(len(self.payload(data, solid[0x134013])), 0 if i else 8)
            parts = dict(children(data, solid[0x80134100]))
            counts = self.payload(data, parts[0x134900], 16)
            self.assertEqual([word(counts, k) for k in (16, 36, 52)], [2, 2, 4])
            vertices = self.payload(data, parts[0x134B01], 128)
            self.assertEqual(len(vertices), 4 * 36)
            normal = (0, 0, 1) if i else (0, 1, 0)
            self.assertEqual(struct.unpack_from("<3fI2f", vertices, 48),
                             (*normal, 0x11223344, 1, 0))
            mats = self.payload(data, parts[0x134B02], 16)
            self.assertEqual(len(mats), 120)
            self.assertEqual(struct.unpack_from("<3fI3fI", mats), (-1, -2, -3, 3, 1, 2, 3, 1))
            self.assertEqual(mats[32], 255 if i else 0)
            self.assertEqual(struct.unpack_from("<II", mats, 112), (3, 0x1234))
            self.assertEqual(self.payload(data, parts[0x134B03], 16),
                             struct.pack("<6H", 0, 1, 2, 2, 3, 0))

    def test_embedded_offsets_and_skin(self):
        src = fixture((24, 0, 56), car=False, base=44)
        data = xmesh.convert_root(src, 44, 92)
        self.assertEqual(word(data, 4), len(data) - 8)
        meshes = [a for k, a in children(data, 0) if k == 0x80134010]
        self.assertEqual(len(meshes), 3)
        for mesh, stride in zip(meshes, (24, 0, 60)):
            parts = dict(children(data, dict(children(data, mesh))[0x80134100]))
            vertices = self.payload(data, parts[0x134B01], 128, 92)
            self.assertEqual(len(vertices), 4 * stride)
            if stride == 60:
                self.assertEqual(struct.unpack_from("<6f", vertices, 36),
                                 (.75, .25, 0, 2, 3, 0))
                mat = self.payload(data, parts[0x134B02], 16, 92)
                self.assertEqual(mat[33:52], bytes(range(19)))
        with self.assertRaises(ValueError):
            xmesh.convert_root(src, 0, 92)

    def test_without_auxiliary_data(self):
        src = bytearray(fixture((36,)))
        info = dict(children(src, 16))[0x134002] + 8
        del src[-12:]
        struct.pack_into("<I", src, info + 108, 0)
        result = xmesh.convert(bytes(src))
        self.assertEqual(word(result, info + 104), len(result))
        self.assertEqual(word(result, info + 108), 0)
        struct.pack_into("<I", src, info + 104, len(src) - 4)
        with self.assertRaisesRegex(ValueError, "auxiliary"):
            xmesh.convert(bytes(src))

    def test_skin_index_and_weight_checks(self):
        src = fixture((56,), car=False)
        mesh = dict(children(src, 0))[0x80134010]
        parts = dict(children(src, dict(children(src, mesh))[0x80134100]))
        vertex = (parts[0x134B01] + 135) & ~127
        for offset, values in ((12, struct.pack("<f", 0.5)), (24, b"\x04"), (26, b"\x39")):
            bad = bytearray(src)
            bad[vertex + offset:vertex + offset + len(values)] = values
            with self.subTest(offset=offset), self.assertRaisesRegex(ValueError, "skin"):
                xmesh.convert_root(bytes(bad))

    def test_invalid_input(self):
        src = fixture()
        head = dict(children(src, 16))
        mesh = dict(children(src, 0))[0x80134010]
        parts = dict(children(src, dict(children(src, mesh))[0x80134100]))
        face = (parts[0x134B03] + 23) & ~15
        mat = (parts[0x134B02] + 23) & ~15
        for bad in (src[:-1], b"", src[:4], xmesh.convert(src)):
            with self.assertRaises(ValueError):
                xmesh.convert(bad)
        for pos in (head[0x134004] + 12, face, mat + 36, mat + 28):
            bad = bytearray(src)
            bad[pos] = 254
            with self.subTest(pos=pos), self.assertRaises(ValueError):
                xmesh.convert(bytes(bad))


if __name__ == "__main__":
    unittest.main()
