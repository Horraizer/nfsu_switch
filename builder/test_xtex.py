"""Synthetic tests and opt-in verification against local Xbox files and nfsu_probe."""

from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

if __package__:
    from . import xtex
else:
    import xtex


def chunks(blob):
    pos = 0
    while pos < len(blob):
        if pos + 8 > len(blob):
            raise ValueError(f"truncated outer file at {pos:#x}")
        kind, size = struct.unpack_from("<II", blob, pos)
        end = pos + 8 + size
        if end > len(blob):
            raise ValueError(f"outer chunk {kind:#x} exceeds end of file")
        yield kind, blob[pos:end]
        pos = end


def table(root):
    children = dict(chunks(root[8:]))
    return {kind: part[8:] for kind, part in chunks(children[0xB3310000][8:])}


def check_pixels(root, source, target, probe, mode):
    """Compare small native exports to original Xbox pixels, including alpha."""
    rows = list(struct.iter_unpack("<5I", source[0x33310003]))
    records = source[0x33310004]
    if sum(struct.unpack_from("<I", records, 124 * i + 64)[0]
           for i in range(len(rows))) > 2 << 20:
        raise AssertionError("unexpectedly large pixel test input")
    with TemporaryDirectory(prefix="pixels-", dir=target.parent) as scratch:
        folder = Path(scratch) / "export"
        result = subprocess.run([probe, "export-textures", target, folder, mode],
                                text=True, capture_output=True)
        outputs = sorted(folder.glob("*." + mode))
        if result.returncode or result.stderr or len(outputs) != len(rows) or not rows:
            raise AssertionError(result.stderr or result.stdout[-500:])
        for i, (key, at, size, _, _) in enumerate(rows):
            record = records[i * 124:(i + 1) * 124]
            original = xtex._unpack(root[at:at + size], struct.unpack_from("<I", root, at + 8)[0])
            output = outputs[i].read_bytes()
            if mode == "dds":
                same = output[128:] == original
            else:
                # WHEELS uses square P8 textures. Gather pixels by Morton
                # address, independently of the converter's axis transpose.
                w, h = struct.unpack_from("<HH", record, 68)
                if w != h or record[74] not in (8, 128, 129):
                    raise AssertionError("expected square P8 wheel textures")
                spread = [sum(((x >> j) & 1) << (2 * j) for j in range(record[72]))
                          for x in range(w)]
                palette = [original[p:p + 4] for p in range(len(original) - 1024, len(original), 4)]
                bgra = b"".join(palette[original[x + 2 * y]] for y in spread for x in spread)
                same = output[18:] == bgra
            if not outputs[i].name.startswith(f"t{i:04d}_{key:08X}_") or not same:
                raise AssertionError(f"{outputs[i].name} pixel comparison failed")
        print(mode, "native pixel checks", len(rows), flush=True)


def check_pack(root, target, probe, pixels=None):
    source = table(root)
    converted = xtex.convert(root)
    result = table(converted)
    for key in (0x33310002, 0x33310004):
        if source[key] != result[key]:
            raise AssertionError(f"source table {key:#x} changed")
    with target.open("xb") as file:
        file.write(converted)
    compressed = 0x33310003 in source
    command = "textures" if compressed else "pack-set"
    completed = subprocess.run([probe, command, target], text=True, capture_output=True)
    if completed.returncode or completed.stderr:
        raise AssertionError(completed.stderr or completed.stdout[-500:])
    if pixels:
        check_pixels(root, source, target, probe, pixels)
    target.unlink()
    path = source[0x33310001][36:100].split(b"\0")[0].decode("ascii")
    text = completed.stdout
    count = len(source[0x33310002]) // 8
    summary = f"valid textures: {count}" if compressed else f"textures: {count} valid {count} issues 0"
    if f"path {path} (path hash matches)" not in text or summary not in text:
        raise AssertionError(text[:450])
    rows = re.findall(r"^ *(\d+) ok +0x([0-9A-F]+) +(\S+) +(?:code=\S+ )?(\d+)x(\d+) "
                      r"mips=(\d+) .* alpha_test=\d+\((\d+)\) alpha_blend=\S+\((\d+)\)"
                      r" layer=\d+\((\d+),(\d+)\)", text, re.M)
    if len(rows) != count:
        raise AssertionError(f"{len(rows)} reported rows, expected {count} in {path}")
    for i, row in enumerate(rows):
        record = source[0x33310004][124 * i:124 * (i + 1)]
        fmt = {8: "P8", 128: "P8", 129: "P8", 32: "A8R8G8B8", 34: "DXT1", 36: "DXT3"}
        key = struct.unpack_from("<I", record, 36)[0]
        w, h = struct.unpack_from("<HH", record, 68)
        expected = (i, f"{key:08X}", fmt[record[74]], w, h, record[78],
                    record[85], record[86], record[84], record[81])
        if tuple(map(str, expected)) != row:
            raise AssertionError(f"{path} texture {i}, got {row}, expected {expected}")
    return count


def verify_source(base, probe):
    pixel_tests = {"CARS/WHEELS/TEXTURES.BIN": "tga", "CARS/AMBULANCE/TEXTURES.BIN": "dds"}
    with TemporaryDirectory(prefix="xtex-") as temp:
        target = Path(temp) / "pack.bin"
        for pattern in ("CARS/*/TEXTURES.BIN", "CARS/*/VINYLS.BIN", "GLOBAL/*.B*", "FRONTEND/*.B*"):
            counts = []
            for path in sorted(base.glob(pattern)):
                for kind, root in chunks(path.read_bytes()):
                    if kind == 0xB3300000:
                        pixels = pixel_tests.pop(path.relative_to(base).as_posix().upper(), None)
                        counts.append(check_pack(root, target, probe, pixels))
            if not sum(counts):
                raise AssertionError(f"no textures in {pattern}")
            print(pattern, "roots", len(counts), "textures", sum(counts),
                  "empty", counts.count(0), flush=True)

    if pixel_tests:
        raise AssertionError(f"missing pixel fixtures {list(pixel_tests)}")


def chunk(kind, body):
    return struct.pack("<II", kind, len(body)) + body


def literals(raw):
    # Independent fixture writer, no matches and one initial secondary flag.
    stream = b"".join(b"\0" + raw[i:i + 8] for i in range(0, len(raw), 8))
    return b"JDLZ\x02\x10\0\0" + struct.pack("<II", len(raw), 17 + len(stream)) + b"\0" + stream


PALETTE = bytes(range(256)) * 4
SWIZZLED = bytes([0, 1, 4, 5, 2, 3, 6, 7, 8, 9])
LINEAR = bytes(range(10))


def fixture(compressed=False, code=8, kind=11, offset=1024, key=123, empty=False,
            prefix=0x11, header_extra=0, fmt_extra=0, levels=2):
    head = struct.pack("<I32s64sI20x", 3, b"example", b"Test\\Paint.tpk", header_extra)
    record = bytearray(124)
    record[12:16] = b"test"
    struct.pack_into("<I", record, 36, 123)
    pos, pal = (0, 128) if compressed else (offset, 0)
    struct.pack_into("<5IHH3B", record, 48, pos, pal, 10, 1024, 8, 4, 2, 2, 1, code)
    record[78], record[81], record[84:87] = levels, 5, bytes([1, 2, 2])
    fmt = struct.pack("<5I40x", 1, 0x302, 1, kind, fmt_extra)
    body = literals(SWIZZLED + bytes(118) + PALETTE) if compressed else PALETTE + SWIZZLED
    if empty:
        body = b""

    def info(start):
        payload = chunk(0x33310001, head)
        payload += chunk(0x33310002, b"" if empty else struct.pack("<II", key, 0))
        if compressed:
            row = struct.pack("<5I", key, start, len(body), 256, 0)
            payload += chunk(0x33310003, b"" if empty else row)
        payload += chunk(0x33310004, b"" if empty else record)
        payload += chunk(0x33310005, b"" if empty else fmt)
        return chunk(0xB3310000, payload)

    padding = chunk(0, bytes(-(len(info(0)) + 16) % 128))
    base = 8 + len(info(0)) + len(padding) + 128
    data = chunk(0x33320001, bytes([prefix]) * 120 + body)
    return chunk(0xB3300000, info(base) + padding + data)


class TextureTests(unittest.TestCase):
    def test_raw_mips_alpha_and_palette(self):
        original = fixture()
        result = xtex.convert(original)
        self.assertEqual(table(result)[0x33310004], table(original)[0x33310004])
        fmt = table(result)[0x33310005]
        self.assertEqual(struct.unpack("<8I", fmt), (0, 0, 1, 5, 2, 41, 0, 0))
        head = table(result)[0x33310001]
        self.assertEqual(head[32:96].rstrip(b"\0"), b"Test\\Paint.tpk")
        outer = dict(chunks(result[8:]))[0xB3320000]
        inner = dict(chunks(outer[8:]))
        self.assertEqual(inner[0x33320001][20:24], head[96:100])
        resource = inner[0x33320002]
        self.assertEqual((len(result) - len(resource)) % 128, 0)
        self.assertEqual(resource[8:128], b"\x11" * 120)
        self.assertEqual(resource[128:1162], PALETTE + LINEAR)

    def test_compressed_offsets_and_p8_codes(self):
        for code in (8, 128, 129):
            converted = xtex.convert(fixture(True, code))
            key, pos, size, _, _ = struct.unpack("<5I", table(converted)[0x33310003])
            self.assertEqual((key, pos % 128), (123, 0))
            self.assertEqual(xtex._unpack(converted[pos:pos + size], 1152),
                             LINEAR + bytes(118) + PALETTE)

    def test_empty_roots_keep_storage(self):
        for compressed in (True, False):
            result = table(xtex.convert(fixture(compressed, empty=True)))
            self.assertEqual(0x33310003 in result, compressed)
            self.assertEqual(result[0x33310004], b"")

    def test_argb_rectangular_and_single_pixel(self):
        colors = [bytes([i, 17, 91, 255 - i]) for i in range(16)]
        swizzled = b"".join(colors)
        expected = b"".join(colors[i] for i in (0, 1, 4, 5, 8, 9, 12, 13,
                                                2, 3, 6, 7, 10, 11, 14, 15))
        self.assertEqual(xtex._linear(swizzled, 8, 2, 1, 4), expected)
        self.assertEqual(xtex._linear(swizzled, 2, 8, 1, 4), swizzled)
        self.assertEqual(xtex._linear(colors[0], 1, 1, 1, 4), colors[0])

    def test_runs_and_flag_boundaries(self):
        for length in (1, 3, 4, 8, 4098, 4099, 4100, 4101, 8197, 16393):
            raw = bytes([1]) * length + bytes(range(256)) + b"aaaabbbbcccc" * 23
            self.assertEqual(xtex._unpack(xtex._pack(raw), len(raw)), raw)

    def test_malformed_jdlz(self):
        for stream, reason in ((b"\1\1\0\0", "back-reference"), (b"\0\0", "truncated")):
            blob = b"JDLZ\x02\x10\0\0" + struct.pack("<II", 3, 16 + len(stream)) + stream
            with self.assertRaisesRegex(ValueError, reason):
                xtex._unpack(blob, 3)

    def test_reject_invalid_or_unsupported_roots(self):
        for data, reason in ((fixture()[:-1], "one B3300000"),
                             (fixture() + chunk(0, b""), "one B3300000"),
                             (fixture(header_extra=1), "extension"),
                             (fixture(prefix=0), "prefix"),
                             (fixture(key=12), "inconsistent hash"),
                             (fixture(fmt_extra=1), "format extension"),
                             (fixture(levels=1), "chain size"),
                             (fixture(levels=0), "mip count"),
                             (fixture(offset=0), "overlapping"),
                             (fixture(offset=4096), "out-of-bounds"),
                             (fixture(offset=1), "unaligned"),
                             (fixture(kind=12), "Xbox format"),
                             (fixture(code=99), "texture code")):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                xtex.convert(data)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--verify":
        verify_source(Path(sys.argv[2]), Path(sys.argv[3]))
    else:
        unittest.main()
