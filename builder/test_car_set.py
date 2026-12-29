"""Offline tests and optional host probes for the complete console car set."""

import argparse
from collections import Counter
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import car_set


def chunk(kind, body):
    return struct.pack("<II", kind, len(body)) + body


def pack(path, label=b"CARTEXTURES", empty=False):
    header = struct.pack("<I32s64s24x", 3, label, path)
    tables = chunk(0x33310001, header)
    tables += chunk(0x33310002, b"" if empty else struct.pack("<II", 123, 0))
    for kind in (0x33310003, 0x33310004, 0x33310005):
        tables += chunk(kind, b"")
    root = chunk(0, b"") + chunk(0xB3310000, tables)
    root += chunk(0, bytes(60)) + chunk(0x33320001, b"\x11" * 120)
    return chunk(0xB3300000, root) + chunk(0, bytes(4096))


class Source:
    edition = "GameCube USA GNDE69"

    def __init__(self):
        self.data = {
            "Cars/240SX/GEOMETRY.BIN": bytes(48) + b"..\\GAMECUBE\\CD\\CARS\\240SX\\GEOMETRY.BIN\0",
            "Cars/240SX/TEXTURES.BIN": pack(b"Global\\Art\\Cars\\240SX\\240SX_Textures.tpk"),
            "Cars/240SX/VINYLS.BIN": pack(b"Global\\Art\\Cars\\240SX\\240SX_Vinyls.tpk", b"VINYL"),
            "Cars/TEXTURES.BIN": pack(b"Global\\CarTextures.tpk"),
        }
        self.reads = Counter()

    def size(self, name):
        return len(self.data[name])

    def read(self, name):
        self.reads[name] += 1
        return self.data[name]


class CarSetTests(unittest.TestCase):
    def test_inventory(self):
        names = car_set._inventory()
        self.assertEqual(len(set(names)), 118)
        self.assertIn("Cars/TEXTURES.BIN", names)
        self.assertEqual(sum(n.endswith("/GEOMETRY.BIN") for n in names), 39)
        self.assertEqual(sum(n.endswith("/TEXTURES.BIN") for n in names), 40)
        self.assertEqual(sum(n.endswith("/VINYLS.BIN") for n in names), 39)
        for replacement in (names[1:], names[1:] + names[1:2], names + ["Cars/../BAD"]):
            with patch.object(Path, "read_text", return_value="\n".join(replacement)):
                self.assertRaises(ValueError, car_set._inventory)

    def test_conversion_order_and_tail(self):
        source = Source()
        names = list(source.data)
        output = {}
        with patch.object(car_set, "_inventory", return_value=names), \
                patch("gmesh.convert", return_value=b"mesh") as mesh, \
                patch("gtex.convert", return_value=b"root") as texture:
            car_set.convert(source, output.__setitem__)
        self.assertEqual(list(output), names)
        self.assertEqual(source.reads, Counter(names))
        mesh.assert_called_once_with(source.data[names[0]])
        self.assertEqual(output[names[0]], b"mesh")
        self.assertEqual(texture.call_count, 3)
        for name, call in zip(names[1:], texture.call_args_list):
            self.assertEqual(call.args, (source.data[name][:-4104],))
            self.assertEqual(output[name], b"root" + chunk(0, bytes(4096)))

    def test_preflight(self):
        for missing in (True, False):
            source = Source()
            names = list(source.data)
            if missing:
                del source.data[names[-1]]
            else:
                source.data[names[-1]] = b""
            emit = Mock()
            with patch.object(car_set, "_inventory", return_value=names):
                self.assertRaisesRegex(ValueError, names[-1], car_set.convert, source, emit)
            self.assertFalse(source.reads)
            emit.assert_not_called()
        source.edition = "GameCube unknown"
        self.assertRaisesRegex(ValueError, "edition", car_set.convert, source, emit)

    def test_wrong_names_and_corruption(self):
        source = Source()
        geo, tex, vinyl, common = source.data.values()
        wrong = ((geo, geo.replace(b"240SX", b"CIVIC")),
                 (tex, vinyl), (tex, common), (tex, tex.replace(b"CARTEXTURES", b"OTHER")),
                 (tex, tex[:160] + bytes(4) + tex[164:]),
                 (tex, tex[:-1] + b"X"))
        for good, bad in wrong:
            source = Source()
            name = next(n for n, data in source.data.items() if data == good)
            source.data[name] = bad
            emit = Mock()
            with patch.object(car_set, "_inventory", return_value=[name]):
                self.assertRaisesRegex(ValueError, name, car_set.convert, source, emit)
            emit.assert_not_called()

    def test_genuine_empty_tables(self):
        name = "Cars/BUS/VINYLS.BIN"
        path = b"Global\\Art\\Traffic\\BUS\\BUS_Vinyls.tpk"
        data = pack(path, empty=True)
        for edition in ("GameCube USA GNDE69", "Original Xbox 45410047",
                        "PlayStation 2 USA SLUS_208.11"):
            with self.subTest(edition=edition):
                source = Source()
                source.edition = edition
                source.data = {name: data}
                output = {}
                with patch.object(car_set, "_inventory", return_value=[name]):
                    car_set.convert(source, output.__setitem__)
                result = output[name]
                self.assertEqual(result[32:36], struct.pack("<I", 4))
                self.assertEqual(result[64:128].split(b"\0")[0], path)
                self.assertEqual(result[156:188], data[156:188])
                self.assertEqual(result[-4104:], data[-4104:])
                for index in (48, 135, 160, 177, 290, -1):
                    bad = bytearray(data)
                    bad[index] ^= 1
                    source.data[name] = bytes(bad)
                    with patch.object(car_set, "_inventory", return_value=[name]):
                        self.assertRaisesRegex(ValueError, name, car_set.convert, source, Mock())

    def test_stop_on_writer_failure(self):
        source = Source()
        with patch.object(car_set, "_inventory", return_value=list(source.data)), \
                patch("gmesh.convert", return_value=b"mesh"):
            fail = Mock(side_effect=OSError("write failed"))
            self.assertRaisesRegex(OSError, "write failed", car_set.convert, source, fail)
        self.assertEqual(sum(source.reads.values()), 1)


def _parts(data, start, end):
    while start < end:
        kind, size = struct.unpack_from("<II", data, start)
        start += 8
        if start + size > end:
            raise ValueError("Chunk exceeds container")
        yield kind, start, start + size
        start += size


def _part(data, span, kind):
    return next((a, b) for k, a, b in _parts(data, *span) if k == kind)


def _material_hashes(data):
    # Read original draw groups independently from the native mesh output.
    # Xbox uses 64-byte material rows, GC and PS2 use strip group indices.
    result = Counter()
    root = _part(data, (0, len(data)), 0x80134000)
    for kind, start, end in _parts(data, *root):
        if kind != 0x80134010:
            continue
        a, b = _part(data, (start, end), 0x134012)
        hashes = [h for h, _ in struct.iter_unpack("<II", data[a:b])]
        geo = _part(data, (start, end), 0x80134100)
        for tag, a, b in _parts(data, *geo):
            a = (a + 15) & ~15
            if tag == 0x134B02:
                for pos in range(a, b, 64):
                    count, slot = struct.unpack_from("<II", data, pos + 24)
                    if count:
                        result[hashes[slot]] += 1
            elif tag in (0x134801, 0x134A01):
                offset = 9 if tag == 0x134801 else 13
                groups = {}
                for pos in range(a, b, 16):
                    group, slot = struct.unpack_from("BB", data, pos + offset)
                    if groups.setdefault(group, slot) != slot:
                        raise ValueError("Conflicting texture slots for one draw")
                result.update(hashes[slot] for slot in groups.values())
    return result


def _texture_table(data):
    bins = _part(data, (0, len(data)), 0xB3300000)
    tables = _part(data, bins, 0xB3310000)
    a, b = _part(data, tables, 0x33310002)
    keys = [h for h, _ in struct.iter_unpack("<II", data[a:b])]
    a, b = _part(data, tables, 0x33310004)
    # Preserve every name (including full-length fields), hash, class and size.
    rows = [data[p+12:p+44] + data[p+68:p+74] for p in range(a, b, 124)]
    return keys, rows


def verify(source_path, probe_path, scratch):
    import console_source

    if scratch.resolve().is_relative_to(source_path.resolve()):
        raise ValueError("Use scratch outside the source")
    source = console_source.open_source(source_path)
    check = unittest.TestCase()
    check.assertIsNotNone(source)
    expected = [n for n in Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
                if n.startswith("Cars/")]
    reads, written, materials, textures = [], [], {}, {}
    stats = Counter()

    class Audit:
        edition = source.edition
        size = source.size

        def read(self, name):
            reads.append(name)
            data = source.read(name)
            if name.endswith("GEOMETRY.BIN"):
                materials[name] = _material_hashes(data)
            else:
                textures[name] = _texture_table(data)
            return data

    def probe(command, *args):
        result = subprocess.run([probe_path, command, *args], text=True, capture_output=True,
                                timeout=120, encoding="ascii", errors="replace")
        check.assertEqual(result.returncode, 0, result.stderr or result.stdout[-500:])
        check.assertFalse(result.stderr)
        check.assertTrue(result.stdout)
        stats[command] += 1
        return result.stdout

    def count(report, label):
        return int(re.search("^" + label + r": (\d+)$", report, re.M)[1])

    with tempfile.TemporaryDirectory(prefix="car-set-", dir=scratch) as folder:
        root = Path(folder)

        def emit(name, data):
            check.assertEqual(name, expected[len(written)])
            path = root / name.replace("/", "_")
            with path.open("xb") as f:
                f.write(data)
            written.append(name)
            if name in materials:
                report = probe("meshes", path)
                n = count(report, "meshes")
                check.assertGreater(n, 0)
                check.assertEqual(n, count(report, "valid meshes"))
                stats["models"] += n
            else:
                report = probe("textures", path)
                check.assertIn("(path hash matches)", report)
                check.assertNotIn(" name_hash=no ", report)
                check.assertIn("packs: 1 complete 1", probe("pack-set", path))
                keys, rows = textures[name]
                check.assertEqual((keys, rows), _texture_table(data))
                check.assertEqual(len(rows), len(keys))
                check.assertEqual(len(keys), count(report, "textures"))
                check.assertEqual(len(keys), count(report, "valid textures"))
                stats["images"] += len(keys)
                if name.endswith("VINYLS.BIN"):
                    path.unlink()

        car_set.convert(Audit(), emit)
        check.assertEqual(reads, expected)
        check.assertEqual(written, expected)
        for name, refs in materials.items():
            mesh = root / name.replace("/", "_")
            remaining = set(refs)
            for pack_name in (name.replace("GEOMETRY", "TEXTURES"), "Cars/TEXTURES.BIN"):
                report = probe("texture-bindings", mesh, root / pack_name.replace("/", "_"))
                entries = re.findall(r" slot \d+ hash (0x[0-9A-F]+) @.*? -> (texture \d+|not in pack)",
                                     report)
                check.assertEqual(Counter(int(h, 16) for h, _ in entries), refs)
                keys = set(textures[pack_name][0])
                absent = Counter(int(h, 16) for h, state in entries if state == "not in pack")
                check.assertEqual(absent, Counter({h: n for h, n in refs.items() if h not in keys}))
                remaining.difference_update(keys)
            stats["materials"] += sum(refs.values())
            stats["outside_pair"] += sum(refs[h] for h in remaining)
    print(source.edition, dict(stats))


if __name__ == "__main__":
    if "--source" in sys.argv:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--source", type=Path, required=True)
        parser.add_argument("--probe", type=Path, required=True)
        parser.add_argument("--scratch", type=Path, required=True)
        args = parser.parse_args()
        verify(args.source, args.probe.resolve(), args.scratch)
    else:
        unittest.main()
