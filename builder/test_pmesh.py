"""PS2 mesh tests, with optional owner-only ISO and native probe integration."""
import hashlib
from pathlib import Path
import re
from struct import iter_unpack, pack, pack_into, unpack_from
import subprocess
import sys
import tempfile
import unittest

import pmesh


def packet(lit=True):
    """Unit square, two kicks. Distinct UV pairs, RGBA and normal lanes."""
    b = bytearray(pack("<I4B", 0x6E018000, 4, 0, 12, 0))
    b.extend(pack("<5I", 0x6C01C001, 0x6000, 0, 0, 0))
    b.extend(pack("<I6f", 0x6802C002, -.01, -.01, -.01, 1.01, 1.01, .01))
    b.extend(pack("<I12f", 0x6C03C004, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0))
    b.extend(pack("<I8f", 0x6C02C01C, .125, .25, .25, .875, .125, .75, .75, .875))
    b.extend(pack("<I", 0x6E04C02C) + b"\x20\x40\x80\x7F" * 4)
    if lit:
        b.extend(pack("<I12b", 0x6E03804C, 0, -1, 0, 1, 0, 0, -2, 2, 127, 126, 125, 124))
    b.extend(pack("<I", 0x14000000))
    b.extend(bytes(-len(b) % 16))
    return b


def fixture():
    b = bytearray()
    offsets = {}

    def leaf(tag, data, align=1):
        pad = -(len(b) + 8) % align
        b.extend(pack("<II", tag, pad + len(data)) + b"\x11" * pad)
        offsets[tag] = len(b)
        b.extend(data)

    def close(tag):
        pack_into("<I", b, offsets[tag] - 4, len(b) - offsets[tag])

    leaf(0x80134000, b"")
    leaf(0, b"")
    leaf(0x80134001, b"")
    info = bytearray(128)
    pack_into("<II", info, 8, 28, 1)
    leaf(0x134002, info)
    leaf(0x134003, pack("<II", 0x340, 0))
    leaf(0x134004, bytes(20))
    leaf(0x80134008, b"")
    close(0x80134001)
    leaf(0, bytes(-(len(b) + 8) % 16))
    solid = len(b)
    leaf(0x80134010, b"")
    meta = bytearray(176)
    pack_into("<IIHH4B", meta, 12, 0x400013, 0x340, 2, 4, 0, 1, 1, 0)
    pack_into("<3f", meta, 48, 1, 1, 0)
    for at in (64, 84, 104, 124):
        pack_into("<f", meta, at, 1)
    meta[148:154] = b"SQUARE"
    leaf(0x134011, meta)
    leaf(0x134012, pack("<II", 42, 0))
    leaf(0x134013, pack("<II", 101, 0))
    leaf(0x80134100, b"")
    raw = packet()
    leaf(0x134A00, pack("<HH4I", 24, 0x4180, 1, len(raw), 0, 0), 16)
    leaf(0x134A01, pack("<HBB8x4B", 0x4180, 4, 2, len(raw)//16, 0, 0, 0), 16)
    leaf(0x134A02, raw, 16)
    close(0x80134100)
    close(0x80134010)
    close(0x80134000)
    pack_into("<5I", b, offsets[0x134004], 0x340, solid, len(b) - solid, 0, 0)
    pack_into("<III", b, offsets[0x134002] + 104, len(b), 0, 16)
    return bytes(b), offsets


class PS2Tests(unittest.TestCase):
    def test_packet_lanes(self):
        vertices, faces, points = pmesh._packet(packet(), 0x4180, 4, 2, 0)
        self.assertEqual(points, [(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0)])
        self.assertEqual(faces, [(0, 1, 2), (2, 1, 3)])
        self.assertEqual([unpack_from("<2f", v, 28) for v in vertices],
                         [(.125, .25), (.875, .25), (.125, .75), (.875, .75)])
        self.assertEqual(vertices[0][24:28], b"\x20\x40\x80\xff")
        self.assertAlmostEqual(unpack_from("<f", vertices[1], 12)[0], -1/127)
        self.assertAlmostEqual(unpack_from("<f", vertices[2], 16)[0], -2/127)

    def test_unlit_normals(self):
        vertices, _, _ = pmesh._packet(packet(False), 0, 4, 2, 0)
        for v in vertices:
            self.assertEqual(unpack_from("<3f", v, 12), (0, 0, 1))

    def test_restart_on_odd_lane_and_middle_gap(self):
        # Five strips in a real 29-lane packet, including a restart on lane 25.
        masks = (0, 0, 0x186606, 0x403180)
        faces = pmesh._faces(29, 19, masks)
        self.assertEqual([k for _, _, k in faces],
                         [2, 3, 6, 7, 8, 9, 10, 11, 14, 15, 16, 17, 18, 19, 22, 23, 24, 27, 28])
        self.assertEqual(faces[-2:], [(25, 26, 27), (27, 26, 28)])
        # Restart straddling the missing lane 15 in the VU mask windows.
        split = pmesh._faces(30, 18, (0, 0, 0x6198, 0x421860))
        self.assertNotIn(15, [i for _, _, i in split])
        with self.assertRaises(ValueError):
            pmesh._faces(29, 18, masks)
        with self.assertRaises(ValueError):
            pmesh._faces(8, 5, (0x6400, 0, 0, 0))

    def test_native_layout(self):
        original, _ = fixture()
        result = pmesh.convert(original)
        self.assertEqual(pmesh.convert(original), result)
        key, start, size = unpack_from("<III", result, 184)
        self.assertEqual((key, start % 128), (0x340, 0))
        self.assertEqual(unpack_from("<II", result, start), (0x80134010, size - 8))
        at = result.index(pack("<I", 0x134B03)) + 8
        self.assertEqual(unpack_from("<6H", result, (at + 15) & ~15), (0, 1, 2, 2, 1, 3))
        at = result.index(pack("<I", 0x134B02)) + 8
        at = (at + 15) & ~15
        self.assertEqual(unpack_from("<I", result, at + 12)[0], 6)
        self.assertEqual(unpack_from("<II", result, at + 52), (0, 0x4180))

    def test_collision_hull_and_rejection(self):
        original, _ = fixture()
        data = bytearray(original)
        # One synthetic point, one self-reference in the adjacency list.
        base = len(data)
        hull = bytearray(88)
        vertex = bytearray(48)
        pack_into("<HH", vertex, 8, 1, 0)
        entries = bytearray()
        for tag, contents in ((0x39200, hull), (0x39201, vertex), (0x39202, b"\0\0")):
            pad = -(base + 16 + len(entries)) % 16
            entries.extend(pack("<II", tag, pad + len(contents)) + b"\x11" * pad + contents)
        data.extend(pack("<II", 0x80034020, len(entries)) + entries)
        pack_into("<II", data, 136, base, len(entries) + 8)
        result = pmesh.convert(bytes(data))
        at, size = unpack_from("<II", result, 136)
        self.assertEqual(result[at:at+size], data[base:])
        data[-2] = 1
        with self.assertRaisesRegex(ValueError, "neighbor"):
            pmesh.convert(bytes(data))

    def test_zero_area_unlit_direction(self):
        positions = [(0., 0., 0.), (0., 0., 0.), (0., 1., 0.)]
        self.assertEqual(list(pmesh._derived_normals(positions, [(0, 1, 2)])),
                         [(0., 0., 0.)] * 3)

    def test_reject_structural_corruption(self):
        original, at = fixture()
        for tag, offset, replacement in (
                (0x134002, 112, b"\x20"), (0x134003, 0, b"\x00"),
                (0x134004, 4, b"\xff"), (0x134011, 22, b"\x03"),
                (0x134A00, 4, b"\x02"), (0x134A01, 8, b"\x01"),
                (0x134A01, 14, b"\x02"), (0x134A01, 15, b"\x02"),
                (0x134A02, 4, b"\x05"), (0x134A02, 12, b"\x01"),
                (0x134A02, 32, pack("<f", 5)), (0x134A02, 60, pack("<f", float("nan"))),
                (0x134A02, 112, pack("<f", float("inf"))), (0x134A02, 147, b"\x01")):
            data = bytearray(original)
            start = at[tag] + offset
            data[start:start + len(replacement)] = replacement
            with self.subTest(tag=hex(tag), offset=offset), self.assertRaises(ValueError):
                pmesh.convert(bytes(data))
        for data in (b"", original[:10], original[:-1], original + b"junk"):
            with self.assertRaises(ValueError):
                pmesh.convert(data)


def _records(data, start, end):
    result = {}
    while start < end:
        kind, size = unpack_from("<II", data, start)
        start += 8
        if start + size > end:
            raise ValueError("test record past end")
        if kind:
            if kind in result:
                raise ValueError("duplicate test record")
            result[kind] = (start, start + size)
        start += size
    return result


def _payload(data, chunk, alignment=1):
    a, b = chunk
    return memoryview(data)[a + (-a % alignment):b]


def _directory(data):
    size, = unpack_from("<I", data, 20)
    fields = _records(data, 24, 24 + size)
    rows = _payload(data, fields[0x134004])
    # Some 27-byte names have truncated suffixes. Compare directory keys.
    return {key: _records(data, offset + 8, offset + length)
            for key, offset, length, _, _ in iter_unpack("<5I", rows)}


def verify_media(iso, probe):
    from console_source import open_source
    import warnings

    check = unittest.TestCase()
    source = open_source(iso)
    check.assertIn("SLUS_208.11", source.edition)
    paths = [p for p in Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
             if p.upper().startswith("CARS/") and p.upper().endswith("/GEOMETRY.BIN")]
    check.assertEqual(len(paths), 39)
    solids = faces = vertices = packets = 0
    with tempfile.TemporaryDirectory() as work:
        for i, path in enumerate(paths):
            raw = source.read(path)
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                result = pmesh.convert(raw)
            before, after = _directory(raw), _directory(result)
            omitted = {0x82D7844B} if "/ECLIPSE/" in path.upper() else set()
            check.assertEqual(set(before) - omitted, set(after))
            check.assertEqual(len(caught), len(omitted))
            old, n = unpack_from("<II", raw, 136)
            new, m = unpack_from("<II", result, 136)
            check.assertEqual(n, m)
            check.assertEqual(raw[old:old+n], result[new:new+m])
            file_faces = file_vertices = 0
            for key, out in after.items():
                src = before[key]
                for tag in (0x134012, 0x134013, 0x13401A, 0x134017, 0x134018, 0x134019):
                    if tag in src:
                        align = 16 if tag == 0x13401A else 1
                        check.assertEqual(_payload(raw, src[tag], align), _payload(result, out[tag], align))
                ps2 = _records(raw, *src[0x80134100])
                pc = _records(result, *out[0x80134100])
                table = _payload(raw, ps2[0x134A01], 16)
                packets += len(table)//16
                count = sum(table[3::16])
                fields = _payload(result, pc[0x134900], 16)
                check.assertEqual(count, unpack_from("<I", fields, 36)[0])
                vv = _payload(result, pc[0x134B01], 128)
                file_faces += count
                file_vertices += len(vv)//36
                if "/PLATES/" in path.upper():
                    coords = [(u, v) for u, v in iter_unpack("<28x2f", vv)]
                    a, b = 1/2048, 2047/2048
                    check.assertEqual(coords, [(b, b), (b, a), (a, b), (a, a)])
            file = Path(work) / f"car-{i}.bin"
            file.write_bytes(result)
            run = subprocess.run([probe, "meshes", str(file)], capture_output=True, timeout=90)
            file.unlink()
            check.assertEqual(run.returncode, 0, run.stderr[-400:])
            report = run.stdout.decode("ascii").replace("\r", "")
            for field, value in (("meshes", len(after)), ("valid meshes", len(after)),
                                 ("valid vertices", file_vertices), ("valid faces", file_faces)):
                check.assertRegex(report, rf"(?m)^{re.escape(field)}: {value}$")
            solids += len(after)
            faces += file_faces
            vertices += file_vertices
            print("PASS", path, len(after), file_vertices, file_faces,
                  hashlib.sha256(result).hexdigest(), flush=True)
    check.assertEqual((solids, vertices, faces, packets), (9389, 2431069, 1977017, 133049))
    print("PASS all PS2 car archives", len(paths), solids, vertices, faces, packets)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--media"]:
        verify_media(*sys.argv[2:])
    else:
        unittest.main()
