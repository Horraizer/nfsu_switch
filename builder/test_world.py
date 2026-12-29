"""Run with py -3.12 -B builder/test_world.py. All fixtures are synthetic."""

import struct
import unittest

import world


def chunk(kind, data=b""):
    return struct.pack("<II", kind, len(data)) + data


def record(name, number, file, offset, size):
    return struct.pack("<8shBB5I20x", name, number, 1, 0, 0, file, offset, size, 719)


def image(rows, main, pack=0):
    return (
        chunk(0x34107, b"".join(rows))
        + chunk(0x34108, struct.pack("<3I", 128, main, pack))
        + chunk(0x34121, b"keep")
    )


def literal_jdlz(data):
    payload = bytearray(b"\0\0")
    for i, byte in enumerate(data):
        if i and i % 8 == 0:
            payload.append(0)
        payload.append(byte)
    return b"JDLZ\x02\x10\0\0" + struct.pack("<II", len(data), len(payload) + 16) + payload


def mesh_root(key=100, amount=0, material=10):
    hashes = chunk(0x134003, struct.pack("<II", key, 0))
    refs = chunk(0x134012, struct.pack("<II", material, 0))
    solid = chunk(0x80134010, refs + chunk(0, bytes(amount)))
    return chunk(world.MESH, chunk(0) + chunk(0x80134001, hashes) + solid)


def texture_root():
    hashes = chunk(0x33310002, struct.pack("<II", 10, 0))
    return chunk(world.TEXTURE, chunk(0xB3310000, hashes) + chunk(0x33320001))


def packed_texture(address=128):
    hashes = chunk(0x33310002, struct.pack("<II", 10, 0))
    blob = b"JDLZ" + bytes(12)
    pointer = chunk(0x33310003, struct.pack("<5I", 10, address, len(blob), 0, 0))
    info = chunk(0xB3310000, hashes + pointer)
    prefix = bytes([17]) * (128 - 8 - len(info) - 16)
    return chunk(world.TEXTURE, info + chunk(0xB3320000, chunk(0x33320002, prefix + blob)))


class Source:
    names = (r"TRACKS\streaml1ra_1001.bun",)

    def __init__(self, table, stream, pack=b""):
        self.files = {
            "Tracks/TRACKB1001.lzc": table,
            "Tracks/STREAML1RA.BUN": stream,
            "Tracks/STREAML1RA_1001.BUN": pack,
        }

    def read(self, name, offset=0, length=None):
        data = self.files[name]
        return data[offset:] if length is None else data[offset : offset + length]

    def size(self, name):
        return len(self.files[name])


class WorldTests(unittest.TestCase):
    def test_widening_and_alignment(self):
        rows = [record(b"--", 0, 0, 0, 128), record(b"A1", 101, 1, 0, 32)]
        raw = image(rows, 32)
        actual = world.normalize_table(literal_jdlz(raw))
        self.assertEqual(actual, world.normalize_table(raw))
        self.assertEqual(struct.unpack_from("<II", actual), (0x34107, 112))
        self.assertEqual(
            struct.unpack_from("<8shBB6I20s", actual, 64),
            (b"A1" + bytes(6), 101, 1, 0, 0, 1, 0, 32, 32, 719, bytes(20)),
        )
        self.assertEqual((len(actual) - len(raw)) % 128, 0)
        self.assertTrue(actual.endswith(chunk(0x34121, b"keep")))

    def test_console_load_all_is_mapped_only_in_host_directory(self):
        labels = [
            (b"A1", 101),
            (b"W38", 2338),
            (b"X0", 2400),
            (b"Y50", 2550),
            (b"Z4", 2604),
            (b"WATER", 901),
            (b"Q1", 1701),
        ]
        entries = [record(b"--", 0, 0, 0, 128)]
        stream = bytearray()
        for label, number in labels:
            payload = chunk(0xE34010, label)
            entries.append(record(label, number, 1, len(stream), len(payload)))
            stream.extend(payload.ljust(128, b"\0"))
        data = image(entries, len(stream))
        original = world.read_table(data)
        self.assertTrue(all(r.track_flag == 1 for r in original.records))
        files = world.convert(Source(data, bytes(stream)), 1001, mesh=None, texture=None)
        for table, contents in (
            (world.normalize_table(data), stream),
            (files["Tracks/TRACKB1001.lzc"], files["Tracks/STREAML1RA.BUN"]),
        ):
            a, b = world._one(table, world.TABLE)
            rows = list(world.PC.iter_unpack(table[a:b]))
            self.assertEqual([r[2] for r in rows], [0, 1, 0, 0, 0, 0, 1, 1])
            for row, src in zip(rows, original.records, strict=True):
                name, number, _, _, _, index, offset, size, kept, aux = row
                self.assertEqual(
                    (name.rstrip(b"\0"), number, index, size, kept, aux),
                    (src.name.encode(), src.number, src.file, src.size, src.size, src.unknown),
                )
                if index:
                    self.assertEqual(
                        contents[offset : offset + size],
                        stream[src.offset : src.offset + src.size],
                    )

    def test_other_flag_patterns_are_preserved(self):
        main = record(b"W38", 2338, 1, 0, 32)
        for flag in (0, 2):
            other = bytearray(record(b"--", 0, 0, 0, 128))
            other[10] = flag
            table = world.normalize_table(image([other, main], 32))
            self.assertEqual((table[18], table[74]), (flag, 1))
        self.assertEqual(world.normalize_table(image([main], 32))[18], 1)

    def test_rebuild_both_streams(self):
        geometry = mesh_root()
        scenery = chunk(0x80034100, b"keep")
        first = scenery + geometry
        main = first.ljust(2048, b"\0") + geometry
        pack = texture_root()
        rows = [
            record(b"A3", 103, 2, 0, len(pack)),
            record(b"A2", 102, 1, 2048, len(geometry)),
            record(b"A1", 101, 1, 0, len(first)),
        ]
        source = Source(image(rows, len(main), len(pack)), main, pack)
        calls = []

        def convert(raw, before, after):
            self.assertEqual(raw, geometry)
            calls.append((before, after))
            return mesh_root(amount=2048)

        output = world.convert(source, 1001, mesh=convert, texture=lambda raw: packed_texture())
        self.assertEqual(calls, [(12, 128), (2048, 4096)])
        converted = output["Tracks/STREAML1RA.BUN"]
        other = output["Tracks/STREAML1RA_1001.BUN"]
        self.assertEqual(converted[:12], scenery)
        self.assertEqual(converted[4096:], mesh_root(amount=2048))
        self.assertEqual(other, packed_texture())
        table = output["Tracks/TRACKB1001.lzc"]
        # The original directory order, independent of physical stream order.
        self.assertEqual(struct.unpack_from("<4I", table, 8 + 16), (2, 0, len(other), 68))
        self.assertEqual(struct.unpack_from("<I", table, 8 + 56 + 20)[0], 4096)
        self.assertEqual(
            struct.unpack_from("<3I", table, 8 + 3 * 56 + 8), (128, len(converted), len(other))
        )

    def test_file_padding_is_one_chunk_even_for_a_four_byte_gap(self):
        # Whole-file readers walk chunk lengths, including inter-section gaps.
        first = chunk(0x80034100, bytes(2036))
        second = chunk(0x80034100, b"next")
        stream = first + chunk(0, bytes(2044)) + second
        rows = [record(b"A1", 101, 1, 0, len(first)), record(b"A2", 102, 1, 4096, len(second))]
        source = Source(image(rows, len(stream)), stream)
        result = world.convert(source, 1001, mesh=None, texture=None)
        self.assertEqual(result["Tracks/STREAML1RA.BUN"], stream)
        self.assertEqual(result["Tracks/STREAML1RA_1001.BUN"], b"")

    def test_reject_changed_texture_reference(self):
        with self.assertRaisesRegex(ValueError, "texture references"):
            world.convert_section(
                mesh_root(), mesh=lambda *args: mesh_root(material=20), texture=None
            )

    def test_texture_section_relative_offsets_and_animations(self):
        before = chunk(0x80034100, bytes(120))
        after = chunk(0xB0300100, b"anim")
        raw = before + texture_root() + after
        result, kept = world.convert_section(
            raw,
            mesh=None,
            texture=lambda data: packed_texture(),
            source_offset=2048,
            output_offset=4096,
        )
        padding = chunk(0, bytes(16))  # Preserve the original animation alignment.
        self.assertEqual(result, before + packed_texture(256) + padding + after)
        self.assertEqual(kept, len(before) + 68 + len(padding) + len(after))
        with self.assertRaisesRegex(ValueError, "blob address"):
            world.convert_section(raw, mesh=None, texture=lambda data: packed_texture(192))

    def test_standalone_mesh_adapter(self):
        root = mesh_root()
        seen = []

        def single(raw):
            seen.append(raw.index(struct.pack("<I", 0x80134001)))
            return mesh_root(amount=4)

        result, kept = world.convert_section(
            chunk(0, bytes(4)) + root, mesh=world.at_zero(single), texture=None
        )
        self.assertEqual(seen, [28])
        self.assertEqual(result[128:], mesh_root(amount=4))
        self.assertEqual(kept, len(result))

    def test_reject_invalid_directories(self):
        r = record(b"A1", 101, 1, 0, 256)
        data = image([r], 256)
        for bad in (
            data[:-1],
            data + data,
            image([r, r], 256),
            image([r, record(b"A2", 102, 1, 128, 128)], 256),
            image([r[:-1]], 256),
            image([r[:-1] + b"\1"], 256),
            image([record(b"BADLABEL", 101, 1, 0, 256)], 256),
            image([record(b"A1", 101, 3, 0, 256)], 256),
            image([record(b"A1", 101, 1, 1, 255)], 256),
            image([r], 255),
            literal_jdlz(data)[:-1],
            b"JDLZ\x02\x10\0\0" + struct.pack("<II", 4, 20) + b"\1\1\0\0",
        ):
            with self.subTest(prefix=bad[:16]), self.assertRaises(ValueError):
                world.read_table(bad)

    def test_reject_wrong_adapter_output_or_incomplete_input(self):
        for adapter in (
            None,
            lambda *args: b"",
            lambda *args: texture_root(),
            lambda *args: mesh_root(200),
            lambda *args: mesh_root() + chunk(0),
        ):
            with self.assertRaises(ValueError):
                world.convert_section(mesh_root(), mesh=adapter, texture=None)
        with self.assertRaisesRegex(ValueError, "missing chunk"):
            world.convert_section(texture_root(), mesh=None, texture=lambda raw: raw)
        with self.assertRaisesRegex(ValueError, "unsupported stream chunk"):
            world.convert_section(chunk(999), mesh=None, texture=None)
        with self.assertRaisesRegex(ValueError, "wrong size"):
            world.convert(
                Source(image([record(b"A1", 1, 1, 0, 24)], 24), b""), 1001, mesh=None, texture=None
            )


if __name__ == "__main__":
    unittest.main()
