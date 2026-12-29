"""Synthetic tests for the multi-course converter. No console data required."""

import struct
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import course_set
import world


def chunk(tag, payload=b""):
    return struct.pack("<II", tag, len(payload)) + payload


def record(name, number, file, offset, size, flag=0, aux=17):
    return struct.pack("<8shBB5I20x", name, number, flag, 0, 0, file, offset, size, aux)


def geometry(extra=0):
    hashes = chunk(0x134003, struct.pack("<II", 42, 0))
    return chunk(world.MESH, chunk(0, bytes(extra)) + chunk(0x80134001, hashes))


_HASHES = chunk(0xB3310000, chunk(0x33310002, struct.pack("<II", 1337, 0)))
_TEXTURE = chunk(world.TEXTURE, _HASHES + chunk(0x33320001))
_BODY = chunk(0x33320002, b"texels")
_PACKED = chunk(world.TEXTURE, _HASHES + chunk(0xB3320000, _BODY))
_PADDING = chunk(0, bytes(4096))
_MAIN = "Tracks/STREAML1RA.BUN"


class Source:
    edition = "Original Xbox 45410047"

    def __init__(self):
        self.files = {}
        mesh = geometry()
        stream = mesh + chunk(0, bytes(128 - 8 - len(mesh))) + _TEXTURE
        for number, (track, shared, pack, tex) in course_set._manifest().items():
            self.files[shared] = stream
            self.files[tex] = _TEXTURE + _PADDING
            self.files[pack] = _TEXTURE if number == "1003" else b""
            rows = [
                record(b"--", 0, 0, 0, 100),
                record(b"A1", 101, 1, 0, len(mesh), int(number == "1003"), int(number)),
                record(b"Y0", 2500, 1, 128, len(_TEXTURE)),
            ]
            if self.files[pack]:
                rows.append(record(b"Y50", 2550, 2, 0, len(_TEXTURE)))
                rows.reverse()
            self.files[track] = chunk(world.TABLE, b"".join(rows)) + chunk(
                world.FILE_SIZES, struct.pack("<3I", 100, len(stream), len(self.files[pack]))
            )
        self.names = tuple(self.files)

    def size(self, name):
        return len(self.files[name])

    def read(self, name, offset=0, length=None):
        return self.files[name][offset : None if length is None else offset + length]


def directory(data):
    image = world._image(data)
    a, b = world._one(image, world.TABLE)
    x, y = world._one(image, world.FILE_SIZES)
    return list(world.PC.iter_unpack(image[a:b])), struct.unpack("<3I", image[x:y])


class CourseSetTests(unittest.TestCase):
    def setUp(self):
        self.source = Source()
        self.files = {}

    def emit(self, name, data):
        self.assertNotIn(name, self.files)
        self.assertIsInstance(data, bytes)
        self.files[name] = data

    def test_complete_set_and_shared_relocation(self):
        with (
            patch("xmesh.convert_root", return_value=geometry(2048)) as mesh,
            patch("xtex.convert", return_value=_PACKED) as texture,
        ):
            course_set.convert(self.source, self.emit)
        self.assertEqual(len(self.files), 98)
        self.assertEqual(self.files.keys(), self.source.files.keys())
        self.assertEqual(mesh.call_count, 5)
        texture.assert_called_once_with(_TEXTURE)
        self.assertEqual(self.files["Tracks/STREAML1RA_1001.BUN"], b"")
        self.assertEqual(self.files["Tracks/STREAML1RA_1003.BUN"], _PACKED)
        self.assertEqual(self.files["Tracks/TEX1003TRACK.BIN"], _PACKED + _PADDING)
        self.assertEqual(self.files[_MAIN][4096:], _PACKED)
        for track in ("1001", "1003"):
            raw = self.files[f"Tracks/TRACKB{track}.lzc"]
            self.assertTrue(raw.startswith(b"JDLZ"))
            rows, sizes = directory(raw)
            different = track == "1003"
            order = [2550, 2500, 101, 0] if different else [0, 101, 2500]
            self.assertEqual([r[1] for r in rows], order)
            self.assertEqual(
                sizes, (100, len(self.files[_MAIN]), len(_PACKED) if different else 0)
            )
            by_id = {r[1]: r for r in rows}
            self.assertEqual(by_id[101][2], int(different))
            self.assertEqual(by_id[101][9], int(track))
            kept = len(_PACKED) - len(_BODY)
            self.assertEqual(by_id[2500][5:9], (1, 4096, len(_PACKED), kept))
            if different:
                self.assertEqual(by_id[2550][5:9], (2, 0, len(_PACKED), kept))

    def test_ps2_hashed_sources_and_shared_textures(self):
        self.source.edition = "PlayStation 2 USA SLUS_208.11"
        self.source.names = ()
        with (
            patch("pskin.convert_root", return_value=geometry()) as mesh,
            patch("pskin.convert_texture", return_value=_PACKED) as texture,
        ):
            course_set.convert(self.source, self.emit)
        self.assertEqual(mesh.call_count, 5)
        texture.assert_called_once_with(_TEXTURE)
        self.assertEqual(self.files["Tracks/TEX1003TRACK.BIN"], _PACKED + _PADDING)

    def test_gc_scene_runs_on_aligned_sections(self):
        self.source.edition = "GameCube USA GNDE69"
        with (
            patch("gworld.convert_root", return_value=geometry()),
            patch("gtex.convert", return_value=_PACKED),
            patch("gscene.stream", side_effect=lambda data: data) as scene,
        ):
            course_set.convert(self.source, self.emit)
        self.assertEqual(scene.call_count, 11)
        self.assertEqual(self.files[_MAIN][2048:], _PACKED)

    def test_inconsistent_shared_record_fails_before_emitting(self):
        name = "Tracks/TRACKB1003.lzc"
        self.source.files[name] = self.source.files[name].replace(b"A1", b"B1")
        with self.assertRaisesRegex(ValueError, "conflicting"):
            course_set.convert(self.source, self.emit)
        self.assertFalse(self.files)

    def test_bad_table_or_stream_size(self):
        for name in ("Tracks/TRACKB1003.lzc", _MAIN, "Tracks/STREAML1RA_1001.BUN"):
            with self.subTest(path=name):
                src = Source()
                src.files[name] += b"!"
                with self.assertRaises(ValueError):
                    course_set.convert(src, self.emit)
                self.assertFalse(self.files)

    def test_cannot_skip_unknown_section_data(self):
        data = self.source.files[_MAIN]
        at = len(geometry()) + 8
        self.source.files[_MAIN] = data[:at] + b"X" + data[at + 1 :]
        with (
            patch("xmesh.convert_root", return_value=geometry()),
            self.assertRaisesRegex(ValueError, "unindexed"),
        ):
            course_set.convert(self.source, self.emit)
        self.assertFalse(self.files)

    def test_short_read(self):
        read = self.source.read

        def broken(name, *args):
            raw = read(name, *args)
            return raw[:-1] if name == _MAIN else raw

        self.source.read = broken
        with self.assertRaisesRegex(ValueError, "short read"):
            course_set.convert(self.source, self.emit)
        self.assertFalse(self.files)

    def test_bad_standalone_tail(self):
        path = "Tracks/TEX1001TRACK.BIN"
        self.source.files[path] += _PADDING
        with (
            patch("xmesh.convert_root", return_value=geometry()),
            patch("xtex.convert", return_value=_PACKED),
            self.assertRaisesRegex(ValueError, "invalid track texture"),
        ):
            course_set.convert(self.source, self.emit)
        self.assertNotIn(path, self.files)

    def test_ambiguous_manifest_or_source(self):
        text = Path(course_set.__file__).with_name("assets.txt").read_text("ascii")
        with patch.object(Path, "read_text", return_value=text + "\nTracks/STREAML1RB_1001.BUN\n"):
            self.assertRaises(ValueError, course_set.convert, self.source, self.emit)
        self.source.names += ("Tracks/STREAML1RB_1001.BUN",)
        self.assertRaises(ValueError, course_set.convert, self.source, self.emit)
        self.assertFalse(self.files)

    def test_unsupported_edition(self):
        self.source.edition = "unknown"
        self.assertRaises(ValueError, course_set.convert, self.source, self.emit)
        self.assertFalse(self.files)

    def test_sink_failure_propagates(self):
        sink = Mock(side_effect=OSError("disk error"))
        with (
            patch("xmesh.convert_root", return_value=geometry()),
            patch("xtex.convert", return_value=_PACKED),
            self.assertRaisesRegex(OSError, "disk error"),
        ):
            course_set.convert(self.source, sink)
        sink.assert_called_once()


if __name__ == "__main__":
    unittest.main()
