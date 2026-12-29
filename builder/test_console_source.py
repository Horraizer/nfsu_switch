"""Synthetic console reader regression tests. Optional --media uses private originals."""
from contextlib import contextmanager
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

import console_source as reader


S = 2048


def gamecube():
    disc = bytearray(0x610)
    disc[:6] = b"GNDE69"
    disc[28:32] = b"\xc2\x33\x9f\x3d"
    names = b"CARS\0MODEL.BIN\0EMPTY\0"
    table = b"".join(struct.pack(">III", *row) for row in (
        (0x1000000, 0, 4), (0x1000000, 0, 3), (5, 0x600, 6), (15, 0x606, 0))) + names
    struct.pack_into(">III", disc, 0x424, 0x500, len(table), len(table))
    disc[0x500:0x500 + len(table)] = table
    disc[0x600:0x606] = b"model!"
    return disc


def iso_entry(name, sector, size, folder=False):
    row = bytearray(33 + len(name) + (len(name) + 1) % 2)
    row[0] = len(row)
    row[2:10] = struct.pack("<I", sector) + struct.pack(">I", sector)
    row[10:18] = struct.pack("<I", size) + struct.pack(">I", size)
    row[25] = 2 if folder else 0
    row[32] = len(name)
    row[33:33 + len(name)] = name
    return row


def ps2():
    disc = bytearray(S * 30)
    boot = b"BOOT2 = cdrom0:\\SLUS_208.11;1\r\n"
    table = struct.pack(">II", 64, 5) + b"Movies\\clip.mpc\0" + b"L232\0\0\0\0"
    viv = b"BIGF" + struct.pack("<I", 69) + struct.pack(">II", 1, 16 + len(table)) + table
    viv = viv.ljust(64, b"\0") + b"movie"
    rows = [(0x12345678, 2, 0, 2, 4, 2), (0x4c937012, 0, 0, 0, 4, 7),
            (0x4c937012, 3, 0, 3, 4, 7), (0x60d945f4, 1, 0, 1, 4, 1),
            (0x99000001, 2, 1, 3, 0, 0)]
    zdir = b"".join(struct.pack("<6I", *r) for r in rows)
    root = (iso_entry(b"NFSUNDER", 21, S, True) + iso_entry(b"SLUS_208.11;1", 23, 4)
            + iso_entry(b"SYSTEM.CNF;1", 22, len(boot)))
    sub = (iso_entry(b"BIGFILE.VIV;1", 24, len(viv)) + iso_entry(b"ZDIR.BIN;1", 25, len(zdir))
           + b"".join(iso_entry(f"ZZDATA{i}.BIN;1".encode(), 26 + i, S) for i in range(4)))
    pvd = bytearray(S)
    pvd[:7] = b"\x01CD001\x01"
    pvd[8:40] = b"PLAYSTATION".ljust(32)
    pvd[80:88] = struct.pack("<I", 30) + struct.pack(">I", 30)
    pvd[128:132] = b"\0\x08\x08\0"
    pvd[156:190] = iso_entry(b"\0", 20, S, True)
    for sector, value in enumerate([root, sub, boot, b"ELF!", viv, zdir,
                                    b"data", b"mesh", b"else", b"data"], 20):
        disc[sector * S:sector * S + len(value)] = value
    disc[16 * S:17 * S] = pvd
    return disc


def xbe():
    header = bytearray(0x300)
    header[:4] = b"XBEH"
    struct.pack_into("<II", header, 0x104, 0x10000, len(header))
    struct.pack_into("<I", header, 0x118, 0x10184)
    struct.pack_into("<III", header, 0x184, 0x100, 0, 0x45410047)
    return header


def xiso():
    disc = bytearray(37 * S)
    for i in (32 * S, 33 * S - 20):
        disc[i:i + 20] = b"MICROSOFT*XBOX*MEDIA"
    struct.pack_into("<II", disc, 32 * S + 20, 33, 64)
    for pos, right, sector, size, flags, name in [
            (33 * S, 8, 34, len(xbe()), 0, b"default.xbe"),
            (33 * S + 32, 0, 35, 32, 16, b"CARS"),
            (35 * S, 0, 36, 4, 0, b"car.bin")]:
        struct.pack_into("<HHIIBB", disc, pos, 0, right, sector, size, flags, len(name))
        disc[pos + 14:pos + 14 + len(name)] = name
    disc[34 * S:34 * S + len(xbe())] = xbe()
    disc[36 * S:36 * S + 4] = b"body"
    return disc


class ReaderTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.path = self.folder / "disc.iso"

    def reject(self, media, changes):
        for offset, replacement in changes:
            with self.subTest(offset=offset, replacement=replacement):
                data = media.copy()
                data[offset:offset + len(replacement)] = replacement
                self.path.write_bytes(data)
                with self.assertRaises(ValueError):
                    reader.open_source(self.path)
                message = reader.inspect(self.path)
                self.assertTrue(message and message.isascii())
                self.assertIn("Cannot index", message)

    def test_ignore_pc_and_unknown(self):
        (self.folder / "speed.exe").write_bytes(b"PC")
        self.path.write_bytes(b"unrecognized")
        self.assertIsNone(reader.inspect(self.folder))
        self.assertIsNone(reader.inspect(self.path))
        self.assertIsNone(reader.inspect(self.folder / "missing"))
        with self.assertRaises(ValueError):
            reader.read_resource(self.path, "dummy")

    def test_gamecube_and_bounds(self):
        self.path.write_bytes(gamecube())
        self.assertIn("GNDE69", reader.inspect(self.path))
        source = reader.open_source(self.path)
        self.assertEqual(source.names, ("CARS/MODEL.BIN", "EMPTY"))
        self.assertEqual(source.read("cars\\model.bin", 1, 3), b"ode")
        self.assertEqual(source.read("EMPTY"), b"")
        self.assertEqual(source.read("cars/model.bin", 6), b"")
        for offset, length in ((7, 0), (-1, 1), (5, 2), (1, -1), (2**64, 0)):
            with self.assertRaises(ValueError):
                source.read("CARS/MODEL.BIN", offset, length)
        for name in ("../X", "D:/Y", "A//B", "A/.", "/X", "X\0", "X\xff", "dir\\..\\file"):
            with self.assertRaises(ValueError):
                source.read(name)
        with self.assertRaises(KeyError):
            source.size("missing")
        with patch.object(reader, "_MAX_READ", 5), self.assertRaises(ValueError):
            source.read("cars/model.bin")
        self.path.write_bytes(b"short")
        with self.assertRaisesRegex(ValueError, "changed"):
            source.read("cars/model.bin")

    def test_duplicate_fst_entry_and_budgets(self):
        disc = gamecube()
        # Extend CARS to the last leaf, then reuse MODEL.BIN as that name.
        disc[0x517] = 4
        disc[0x527] = 5
        self.path.write_bytes(disc)
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            reader.open_source(self.path)
        self.path.write_bytes(gamecube())
        for limit in ("_MAX_NAMES", "_MAX_INDEX"):
            with patch.object(reader, limit, 1), self.assertRaises(ValueError):
                reader.open_source(self.path)

    def test_bad_fst(self):
        self.reject(gamecube(), [(0x424, b"\xff"), (0x508, b"\xff"), (0x510, b"\1"),
                                 (0x517, b"\5"), (0x518, b"\2"), (0x51c, b"\xfe"),
                                 (0x530, b"../X"), (0x535, b"\xff"), (0x544, b"X")])

    def test_ps2_names_and_copies(self):
        self.path.write_bytes(ps2())
        source = reader.open_source(self.path)
        self.assertIn("SLUS_208.11", reader.inspect(self.path))
        self.assertEqual(len(source.zdir), 5)
        self.assertEqual(source.read("global/globalb.bun"), b"data")
        self.assertEqual(source.read("ZDIR/4C937012"), b"data")
        self.assertEqual(source.read("ZDIR/99000001"), b"")
        self.assertEqual(source.read("CARS/240sx/geometry.bin"), b"mesh")
        self.assertEqual(source.read("NFSUNDER/ZZDATA2.BIN", 0, 4), b"else")
        self.assertEqual(reader.read_resource(self.path, "MOVIES/CLIP.MPC"), b"movie")
        with self.assertRaises(ValueError):
            source.read("GLOBAL/GLOBALB.BUN", 2, 3)

    def test_bad_iso(self):
        self.reject(ps2(), [(16 * S + 80, b"\x02"), (16 * S + 128, b"\x01"),
                            (20 * S, b"\x1a"), (20 * S + 2, b"\x14\0\0\0\0\0\0\x14"),
                            (21 * S + 25, b"\x80"), (21 * S + 33, b"../X"),
                            (21 * S + 33, b"NOTFILE"), (22 * S + 16, b"X")])

    def test_bad_bigf(self):
        self.reject(ps2(), [(24 * S, b"BAD!"), (24 * S + 4, b"\x01"),
                            (24 * S + 8, b"\xff"), (24 * S + 12, b"\x7f"),
                            (24 * S + 16, b"\x10"), (24 * S + 19, b"\x01"),
                            (24 * S + 23, b"\x06"), (24 * S + 24, b"../"),
                            (24 * S + 39, b"\xff")])

    def test_bad_zdir(self):
        self.reject(ps2(), [(25 * S, b"\xff" * 4), (25 * S + 4, b"\x04"),
                            (25 * S + 8, b"\x01"), (25 * S + 12, b"\x00"),
                            (25 * S + 16, b"\xff" * 4), (25 * S + 68, b"\x09"),
                            (25 * S + 48, struct.pack("<IIII", 0x4c937012, 0, 0, 0))])


    def test_xbox_folder(self):
        boot = self.folder / "default.xbe"
        boot.write_bytes(xbe())
        (self.folder / "CARS").mkdir()
        (self.folder / "CARS" / "A.BIN").write_bytes(b"car")
        self.assertIn("Original Xbox", reader.inspect(self.folder))
        self.assertEqual(reader.read_resource(self.folder, "cars/a.bin"), b"car")
        original = reader.open_source(self.folder)
        (self.folder / "CARS" / "A.BIN").write_bytes(b"replaced")
        with self.assertRaisesRegex(ValueError, "changed"):
            original.read("cars/a.bin")
        for pos in (0, 0x104, 0x108, 0x118, 0x184, 0x18c):
            data = xbe()
            struct.pack_into("<I", data, pos, 0xffffffff)
            boot.write_bytes(data)
            with self.subTest(pos=pos), self.assertRaises(ValueError):
                reader.open_source(self.folder)

    def test_xiso_tree(self):
        self.path.write_bytes(xiso())
        self.assertIn("XISO", reader.inspect(self.path))
        self.assertEqual(reader.read_resource(self.path, "cars/car.bin"), b"body")
        self.reject(xiso(), [(33 * S - 20, b"x"), (32 * S + 24, b"\xff" * 4),
                             (33 * S + 2, b"\xff"), (33 * S + 32, b"\x08"),
                             (33 * S + 36, b"\x21"), (35 * S + 4, b"\x26"),
                             (35 * S + 13, b"\x20"), (34 * S + 0x18c, b"\0")])

    def test_partitioned_xiso_stream(self):
        # Put the child directory before the XBE for a forward-only stream.
        x = xiso()
        x[34*S:36*S] = x[35*S:36*S] + x[34*S:35*S]
        struct.pack_into("<I", x, 33*S + 4, 35)
        struct.pack_into("<I", x, 33*S + 36, 34)
        origin = 0x18300000
        self.path.write_bytes(b"7z\xbc\xaf\x27\x1c")

        class Disc:
            pos = 0

            def read(self, count):
                leading = min(count, max(0, origin - self.pos))
                first = max(self.pos - origin, 0)
                self.pos += count
                return bytes(leading) + x[first:first + count - leading]

        @contextmanager
        def seven(path, command, *args):
            self.assertEqual(command, "x")
            yield type("Proc", (), {"stdout": Disc()})()

        with patch.object(reader, "_archive_size", return_value=origin + len(x)), \
                patch.object(reader, "_seven", seven):
            self.assertIn("Original Xbox", reader.inspect(self.path) or "")
            self.assertEqual(reader.read_resource(self.path, "cars/car.bin"), b"body")

    def test_viv_cannot_replace_iso_members(self):
        for name, sector, length in ((b"ZDIR.BIN", 25, 120), (b"ZZDATA3.BIN", 29, S)):
            disc = ps2().replace(name + b";1", b"X" + name[1:] + b";1")
            self.path.write_bytes(disc)
            self.assertIn("missing", reader.inspect(self.path))
            archived = disc[sector*S:sector*S + length]
            directory = struct.pack(">II", 64, length) + b"NFSUNDER/" + name + b"\0"
            viv = b"BIGF" + struct.pack("<I", 64 + length) + struct.pack(">II", 1, 16 + len(directory))
            viv = (viv + directory).ljust(64, b"\0") + archived
            # Use a fresh extent, including room for a full bank.
            entry = iso_entry(b"BIGFILE.VIV;1", 30, len(viv))
            disc[21*S:21*S + len(entry)] = entry
            disc.extend(viv.ljust(2*S, b"\0"))
            disc[16*S + 80:16*S + 88] = struct.pack("<I", 32) + struct.pack(">I", 32)
            self.path.write_bytes(disc)
            with self.subTest(member=name), self.assertRaisesRegex(ValueError, "missing"):
                reader.open_source(self.path)
            self.assertTrue(reader.inspect(self.path).startswith("Cannot index console source."))

    def test_pc_7z_listing(self):
        self.path.write_bytes(b"7z\xbc\xaf\x27\x1c")
        names = Path(__file__).with_name("assets.txt").read_text("ascii").splitlines()
        listing = b"".join(
            (f"Path = PC\\{name}\r\nSize = 16\r\nPacked Size = 16\r\n"
             "Modified = 2020-01-01 00:00:00.0000000\r\nAttributes = A\r\n"
             "CRC = 1234ABCD\r\nEncrypted = -\r\nMethod = Copy\r\nBlock = 0\r\n\r\n").encode()
            for name in names)
        self.assertGreater(len(listing), 65536)

        @contextmanager
        def directory(path, command, *args):
            self.assertEqual(command, "l")
            yield type("Proc", (), {"stdout": io.BytesIO(listing), "wait": lambda self: 0})()

        with patch.object(reader, "_seven", directory):
            self.assertIsNone(reader.inspect(self.path))
            listing *= 20
            self.assertIsNone(reader.inspect(self.path))

    def test_single_iso_stream(self):
        self.path.write_bytes(b"7z\xbc\xaf\x27\x1c")
        disc = ps2()
        row = f"Path = sub\\disc.iso\r\nSize = {len(disc)}\r\nEncrypted = -\r\n".encode()
        listing = row

        @contextmanager
        def seven(path, command, *args):
            self.assertEqual(path, self.path)
            stream = io.BytesIO(listing if command == "l" else disc)
            yield type("Proc", (), {"stdout": stream, "wait": lambda self: 0})()

        with patch.object(reader, "_seven", seven):
            self.assertEqual(reader.read_resource(self.path, "global/globalb.bun"), b"data")
            listing = row + b"\r\n" + row
            self.assertIsNone(reader.inspect(self.path))
            listing = row.replace(b"Encrypted = -", b"Encrypted = +")
            with self.assertRaisesRegex(ValueError, "encrypted"):
                reader.open_source(self.path)
            listing = row
            del disc[24 * S:]
            with self.assertRaisesRegex(ValueError, "Truncated"):
                reader.open_source(self.path)
            self.assertEqual(list(self.folder.iterdir()), [self.path])


def verify_media(gc, ps2_path, xbox, archive=None):
    """Optional checks of the owner's exact copies, never part of public fixtures."""
    checks = unittest.TestCase()
    names = ("GLOBAL/GLOBALB.BUN", "CARS/240SX/GEOMETRY.BIN")
    for path, files, sizes in ((gc, 500, (1003552, 2861536)),
                               (ps2_path, 562, (1349152, 4926784)),
                               (xbox, 386, (1825568, 4783584))):
        source = reader.open_source(path)
        checks.assertEqual(len(source.names), files)
        checks.assertEqual(tuple(source.size(n) for n in names), sizes)
        for name, prefix in zip(names, (b"\0R\x13\0", b"\0@\x13\x80")):
            checks.assertEqual(source.read(name, 0, 4), prefix)
            checks.assertEqual(len(source.read(name, source.size(name) - 4)), 4)
        print("PASS", source.edition, source.summary, flush=True)
    ps = reader.open_source(ps2_path)
    checks.assertEqual(len(ps.zdir), 657)
    checks.assertEqual(len({r.key for r in ps.zdir}), 399)
    checks.assertEqual(ps.size("Movies/DragTut.mpc"), 13604812)
    checks.assertEqual(ps.read(names[0], 0, 64), ps.read("ZDIR/4C937012", 0, 64))
    if archive:
        compressed = reader.open_source(archive)
        checks.assertEqual(compressed.names, ps.names)
        checks.assertEqual(compressed.zdir, ps.zdir)
        for name in ("Movies/DragTut.mpc", names[0]):
            checks.assertEqual(compressed.read(name, 0, 64), ps.read(name, 0, 64))
        print("PASS single-ISO 7z stream and direct PS2 image agree")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--media"]:
        verify_media(*sys.argv[2:])
    else:
        unittest.main()
