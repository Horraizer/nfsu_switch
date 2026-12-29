"""Synthetic MW donor tests, plus optional --media <SLUS_213.51 ISO>."""
from contextlib import contextmanager
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

import console_source
import mwps_source
from test_console_source import iso_entry


S = 2048
# Logical name, ZDIR key and independently measured ZZDATA2 sector.
MEMBERS = {
    "GLOBAL/GLOBALB.BUN": (0x4C937012, 314019),
    "CARS/BMWM3/GEOMETRY.BIN": (0x11A65899, 206626),
    "CARS/SPOILER/GEOMETRY.BIN": (0x4893AED1, 254158),
    "CARS/BMWM3GTRE46/GEOMETRY.BIN": (0xC0889415, 210538),
    "CARS/BMWM3GTRE46/TEXTURES.BIN": (0x9C13B48D, 210850),
    "CARS/BMWM3GTRE46/VINYLS.BIN": (0x13BD8BEE, 210921),
    "SOUND/ENGINE/CAR_66_ENG_MB_EE.abk": (0xAD0559A3, 350935),
    "SOUND/ENGINE/GIN_TVR_Cerbera.gin": (0xB2A1056E, 356480),
    "SOUND/ENGINE/GIN_TVR_Cerbera_DCL.gin": (0xC10461A0, 356528),
    "SOUND/ENGINE/CAR_WHINE_00.abk": (0x04ED7221, 351793),
    "SOUND/ENGINE/SWTN_CAR_66_MB.abk": (0x46D0498C, 358454),
}


def synthetic(changes=None):
    # Two segments of an unrelated key deliberately have different sizes.
    payloads = {name: bytes([i]) * i for i, name in enumerate(MEMBERS, 1)}
    rows = [(0x4EF66B8C, 0, 0, 0, 7, 0), (0x4EF66B8C, 1, 0, 1, 13, 1)]
    for i, (name, data) in enumerate(payloads.items()):
        rows.append((MEMBERS[name][0], 2, i, i + 2, len(data), 0))
    if changes:
        changes(rows)
    index = b"".join(struct.pack("<6I", *r) for r in sorted(rows))
    sizes = (S, S, len(payloads) * S, S)
    sectors = 26 + sum(sizes) // S
    image = bytearray(sectors * S)

    def put(sector, raw):
        image[sector * S:sector * S + len(raw)] = raw

    pvd = bytearray(S)
    pvd[:7] = b"\x01CD001\x01"
    pvd[8:40] = b"PLAYSTATION".ljust(32)
    pvd[80:88] = struct.pack("<I", sectors) + struct.pack(">I", sectors)
    pvd[128:132] = b"\0\x08\x08\0"
    pvd[156:190] = iso_entry(b"\0", 20, S, True)
    put(16, pvd)
    put(20, iso_entry(b"NFS", 21, S, True)
        + iso_entry(b"SYSTEM.CNF;1", 22, len(mwps_source._BOOT))
        + iso_entry(b"SLUS_213.51;1", 23, 4))
    directory = iso_entry(b"ZDIR.BIN;1", 24, len(index))
    for i, size in enumerate(sizes):
        sector = 26 + sum(sizes[:i]) // S
        directory += iso_entry(f"ZZDATA{i}.BIN;1".encode(), sector, size)
    put(21, directory)
    put(22, mwps_source._BOOT)
    put(23, b"test")
    put(24, index)
    for i, data in enumerate(payloads.values()):
        put(28 + i, data)
    pins = dict(_IMAGE_SIZE=len(image), _BANK_SIZES=sizes, _INDEX_SIZE=len(index),
                _INDEX_SHA=hashlib.sha256(index).hexdigest(),
                _FILES={k: (len(v), hashlib.sha256(v).hexdigest()) for k, v in payloads.items()})
    return image, payloads, pins


def contents(root):
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob("*") if p.is_file()}


class MWSourceTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.iso = self.base / "disc.img"
        self.out = self.base / "new" / "mw"

    def test_mapping(self):
        self.assertEqual(mwps_source._FILES.keys(), MEMBERS.keys())
        for name, (key, _) in MEMBERS.items():
            self.assertEqual(console_source._key(name), key)
        self.assertEqual(sum(n for n, _ in mwps_source._FILES.values()), 8660533)

    def test_fixed_output_and_no_unrelated_reads(self):
        image, payloads, pins = synthetic()
        self.iso.write_bytes(image)
        self.assertFalse(mwps_source.identify(self.iso))
        original = console_source._Image.reader
        reads = []

        @contextmanager
        def tracked(source):
            with original(source) as read:
                def observe(offset, size):
                    reads.append((offset, size))
                    return read(offset, size)
                yield observe

        with patch.multiple(mwps_source, **pins), patch.object(console_source._Image, "reader", tracked):
            self.assertTrue(mwps_source.identify(self.iso))
            mwps_source.stage(self.iso, self.out)
            with self.assertRaises(FileExistsError):
                mwps_source.stage(self.iso, self.out)
        self.assertEqual(self.iso.read_bytes(), image)
        self.assertEqual(contents(self.out), payloads)
        allowed = {16, 20, 21, 22, 24, *range(28, 28 + len(payloads))}
        self.assertEqual({offset // S for offset, _ in reads}, allowed)
        self.assertTrue(all(offset % S == 0 and size <= S for offset, size in reads))

    def test_failed_write_does_not_publish_partial_donor(self):
        image, _, pins = synthetic()
        self.iso.write_bytes(image)
        original = Path.open
        writes = []

        def interrupted(path, mode="r", *args, **kwargs):
            if mode == "xb":
                writes.append(path)
                if len(writes) == 2:
                    raise OSError("simulated write failure")
            return original(path, mode, *args, **kwargs)

        with patch.multiple(mwps_source, **pins), patch.object(Path, "open", interrupted):
            with self.assertRaisesRegex(OSError, "simulated write failure"):
                mwps_source.stage(self.iso, self.out)
        self.assertEqual(len(writes), 2)
        self.assertEqual(list(self.out.parent.iterdir()), [])
        self.assertEqual(self.iso.read_bytes(), image)

    def test_invalid_inputs_never_stage(self):
        for path in (self.base, self.iso):
            self.assertFalse(mwps_source.identify(path))
        original, _, pins = synthetic()
        # Volume, boot, ZDIR, first and last selected file, truncation.
        for where in (16 * S, 22 * S, 24 * S, 28 * S, 38 * S, None):
            with self.subTest(where=where), patch.multiple(mwps_source, **pins):
                image = original.copy()
                if where is None:
                    image.pop()
                else:
                    image[where] ^= 1
                self.iso.write_bytes(image)
                self.assertFalse(mwps_source.identify(self.iso))
                with self.assertRaises(ValueError):
                    mwps_source.stage(self.iso, self.out)
                self.assertFalse(self.out.parent.exists())

    def test_records_checked_even_with_matching_index_digest(self):
        for kind, change in (
            ("duplicate", lambda rows: rows.append(rows[-1])),
            ("missing", lambda rows: rows.pop()),
            ("bank", lambda rows: self.change_field(rows, 1, 4)),
            ("sector", lambda rows: self.change_field(rows, 2, 99)),
            ("absolute", lambda rows: self.change_field(rows, 3, 0)),
            ("size", lambda rows: self.change_field(rows, 4, 0)),
        ):
            image, _, pins = synthetic(change)
            self.iso.write_bytes(image)
            with self.subTest(kind=kind), patch.multiple(mwps_source, **pins):
                self.assertFalse(mwps_source.identify(self.iso))
                with self.assertRaises(ValueError):
                    mwps_source.stage(self.iso, self.out)
                self.assertFalse(self.out.exists())

    @staticmethod
    def change_field(rows, index, value):
        row = list(rows[-1])
        row[index] = value
        rows[-1] = tuple(row)


def verify_media(iso):
    """Check logical reads against direct physical sectors in the retail image."""
    checks = unittest.TestCase()
    before = iso.stat()
    checks.assertTrue(mwps_source.identify(iso))
    with tempfile.TemporaryDirectory() as work, iso.open("rb") as raw:
        root = Path(work) / "donor"
        mwps_source.stage(iso, root)
        files = contents(root)
        checks.assertEqual(files.keys(), MEMBERS.keys())
        for name, (_, sector) in MEMBERS.items():
            raw.seek(1928292352 + sector * S)
            checks.assertEqual(files[name], raw.read(len(files[name])), name)
        checks.assertEqual(sum(map(len, files.values())), 8660533)
    after = iso.stat()
    checks.assertEqual((before.st_size, before.st_mtime_ns), (after.st_size, after.st_mtime_ns))
    print("PASS MW PS2 SLUS_213.51, 11 exact M3 resources, no executable")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--media"]:
        verify_media(Path(sys.argv[2]))
    else:
        unittest.main()
