"""Read-only Underground console indexes. No media is mounted or executed."""
from contextlib import contextmanager
from dataclasses import dataclass
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
from threading import Timer
from typing import NamedTuple

_SECTOR = 2048
_MAX_NAMES = 16384
_MAX_INDEX = 8 << 20
_MAX_READ = 64 << 20
_MAX_DISC = 9 << 30
_MAX_LISTING = 1 << 20
_XBOX_MAGIC = b"MICROSOFT*XBOX*MEDIA"


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _range(start, size, total):
    _require(isinstance(start, int) and isinstance(size, int)
             and 0 <= start <= total and 0 <= size <= total - start,
             "Range outside console file or container.")


def _name(name, component=False):
    if isinstance(name, bytes):
        name = name.decode("ascii")
    _require(isinstance(name, str) and 0 < len(name) <= 512 and name.isascii()
             and name.isprintable() and ":" not in name, "Invalid console resource name.")
    name = name.replace("\\", "/")
    parts = name.split("/")
    _require(not component or len(parts) == 1, "Invalid directory component.")
    _require(all(p not in ("", ".", "..") and len(p) <= 255 for p in parts),
             "Unsafe console resource name.")
    return name


def _string(data, pos):
    end = data.find(b"\0", pos, pos + 513)
    _require(0 <= pos < end, "Missing or unterminated console name.")
    return data[pos:end], end + 1


def _disjoint(spans):
    end = 0
    for offset, size in sorted(spans):
        if size:
            _require(offset >= end, "Overlapping console records.")
            end = offset + size


def _stat(path):
    info = path.lstat()
    _require(not stat.S_ISLNK(info.st_mode)
             and not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
             "Console reader does not follow links.")
    return info


@contextmanager
def _seven(path, *command):
    # Neither archive member names nor output directories go to the command.
    exe = shutil.which("7z") or shutil.which("7zz")
    if not exe and os.name == "nt":
        installed = Path("C:/Program Files/7-Zip/7z.exe")
        if installed.is_file():
            exe = str(installed)
    _require(exe is not None, "7-Zip unavailable. Select the extracted ISO.")
    with subprocess.Popen([exe, *command, "-t7z", "-p-", "--", str(path)],
                          stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as proc:
        watchdog = Timer(180, proc.kill)
        watchdog.start()
        try:
            yield proc
        finally:
            watchdog.cancel()
            if proc.poll() is None:
                proc.kill()


def _archive_size(path):
    with _seven(path, "l", "-ba", "-slt", "-sccUTF-8") as proc:
        listing = proc.stdout.read(_MAX_LISTING + 1)
        # A large file list may be a normal PC install. Only claim a console
        # archive when a complete directory identifies a single disc image.
        if len(listing) > _MAX_LISTING:
            return None
        _require(proc.wait() == 0, "Invalid 7z directory.")
    members = []
    for entry in listing.decode("utf-8").replace("\r\n", "\n").strip().split("\n\n"):
        fields = dict(line.split(" = ", 1) for line in entry.splitlines() if " = " in line)
        if "Path" in fields and not fields.get("Attributes", "").startswith("D"):
            members.append(fields)
    if len(members) != 1 or not members[0]["Path"].lower().endswith((".iso", ".gcm")):
        return None
    item = members[0]
    _require(item.get("Encrypted") == "-" and item.get("Size", "").isdigit(),
             "Invalid or encrypted console archive.")
    size = int(item["Size"])
    _require(0 < size <= _MAX_DISC, "Excessive console image size.")
    return size


def _forward(stream):
    # Keep the ISO directory area for backwards references. Skip other bytes
    # once, in bounded blocks, never unpacking archive paths to the filesystem.
    prefix = bytearray()
    cursor = 0

    def read(offset, size):
        nonlocal cursor
        if not size:
            return b""
        if offset + size <= len(prefix):
            return bytes(prefix[offset:offset + size])
        _require(offset >= cursor, "Non-streamable disc layout. Select the extracted ISO.")
        result = bytearray()
        while cursor < offset + size:
            stop = offset if cursor < offset else offset + size
            n = min(stop - cursor, 1 << 20)
            block = stream.read(n)
            _require(len(block) == n, "Truncated console archive stream.")
            if cursor < (2 << 20):
                prefix.extend(block[:(2 << 20) - cursor])
            if cursor >= offset:
                result.extend(block)
            cursor += n
        return bytes(result)
    return read


class _Image:
    def __init__(self, path, packed_size=None):
        self.path = path
        info = _stat(path)
        _require(stat.S_ISREG(info.st_mode), "Expected regular console file.")
        self.identity = (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns)
        self.size = info.st_size if packed_size is None else packed_size
        self.archive = packed_size is not None

    @contextmanager
    def reader(self):
        info = _stat(self.path)
        _require(self.identity == (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns),
                 "Source changed since indexing.")
        if self.archive:
            with _seven(self.path, "x", "-so", "-bd", "-bb0") as proc:
                yield _forward(proc.stdout)
        else:
            with self.path.open("rb") as stream:
                def read(offset, size):
                    stream.seek(offset)
                    data = stream.read(size)
                    _require(len(data) == size, "Truncated console resource.")
                    return data
                yield read


class ZRecord(NamedTuple):
    key: int
    bank: int
    sector: int
    absolute_sector: int
    size: int
    tag: int


def _key(name):
    key = 0xffffffff
    for c in name.upper().replace("/", "\\"):
        key = (key * 33 + ord(c)) & 0xffffffff
    return key


@dataclass(frozen=True)
class _File:
    image: _Image
    offset: int
    size: int


class Source:
    """An index of checked physical ranges. Each read opens and closes its own input."""

    def __init__(self, edition, image=None):
        self.edition = edition
        self.zdir = ()
        self._image = image
        self._seen = set()
        self._entries = {}
        self._names = []
        self._budget = _MAX_INDEX

    @property
    def names(self):
        return tuple(self._names)

    def _add(self, name, offset=0, size=None, image=None):
        key = _name(name).upper()
        _require(len(self._seen) < _MAX_NAMES and key not in self._seen,
                 "Duplicate or excessive console names.")
        self._seen.add(key)
        if size is not None:
            image = image or self._image
            _range(offset, size, image.size)
            self._entries[key] = _File(image, offset, size)
            self._names.append(name)

    def _index(self, read, offset, size):
        _range(offset, size, self._image.size)
        _require(0 < size <= self._budget, "Empty or excessive console index.")
        self._budget -= size
        return read(offset, size)

    def _find(self, name):
        key = _name(name).upper()
        if self.zdir and key not in self._entries and not key.startswith("ZDIR/"):
            key = f"ZDIR/{_key(key):08X}"
        if key not in self._entries:
            raise KeyError(name)
        return self._entries[key]

    def size(self, name):
        return self._find(name).size

    def read(self, name, offset=0, length=None):
        entry = self._find(name)
        _range(offset, 0, entry.size)
        if length is None:
            length = entry.size - offset
        _range(offset, length, entry.size)
        _require(length <= _MAX_READ, "Read exceeds 64 MiB. Request a smaller range.")
        if self._image is None:
            for parent in entry.image.path.parents:
                _stat(parent)
                if parent == self._root:
                    break
        with entry.image.reader() as read:
            return read(entry.offset + offset, length)


def _gamecube(image, read, header):
    _require(len(header) >= 0x430 and header[:6] == b"GNDE69"
             and header[28:32] == b"\xc2\x33\x9f\x3d", "Expected GameCube USA GNDE69.")
    source = Source("GameCube USA GNDE69", image)
    offset, size, capacity = struct.unpack_from(">III", header, 0x424)
    _require(offset >= 0x440 and 12 <= size <= capacity, "Invalid GameCube FST header.")
    table = source._index(read, offset, size)
    kind, parent, count = struct.unpack_from(">III", table)
    _require(kind == 0x01000000 and parent == 0 and 1 < count <= _MAX_NAMES
             and 12 * count < size, "Invalid GameCube FST root.")
    spans = [(0, 0x440), (offset, size)]
    stack = [(0, count, "")]
    for i in range(1, count):
        while stack[-1][1] == i:
            stack.pop()
        parent, end, prefix = stack[-1]
        word, a, b = struct.unpack_from(">III", table, i * 12)
        raw, _ = _string(table, count * 12 + (word & 0xffffff))
        name = prefix + _name(raw, component=True)
        if word >> 24 == 1:
            _require(a == parent and i < b <= end and len(stack) < 32,
                     "Invalid GameCube FST subtree.")
            source._add(name)
            stack.append((i, b, name + "/"))
        else:
            _require(word >> 24 == 0, "Invalid GameCube FST entry.")
            source._add(name, a, b)
            spans.append((a, b))
    _disjoint(spans)
    source.summary = f"{len(source.names)} FST files"
    source.missing = "GameCube geometry, GX textures, track bundles and audio"
    return source


def _dual(data, start, width):
    a = int.from_bytes(data[start:start + width], "little")
    b = int.from_bytes(data[start + width:start + width * 2], "big")
    _require(a == b, "Inconsistent ISO9660 endian fields.")
    return a


def _iso_files(source, read, pvd):
    _require(_dual(pvd, 128, 2) == _SECTOR, "Unsupported ISO9660 sector size.")
    limit = _dual(pvd, 80, 4) * _SECTOR
    _range(0, limit, source._image.size)
    spans = [(0, 17 * _SECTOR)]
    seen = set()

    def record(data, i):
        n = data[i]
        _require(34 <= n <= len(data) - i and i % _SECTOR + n <= _SECTOR,
                 "Invalid ISO9660 directory record.")
        row = data[i:i + n]
        _require(row[1] == row[26] == row[27] == 0 and not row[25] & 0x80
                 and 0 < row[32] <= n - 33, "Unsupported ISO9660 extent.")
        base = _dual(row, 2, 4) * _SECTOR
        size = _dual(row, 10, 4)
        _range(base, size, limit)
        return base, size, row[25] & 2, row[33:33 + row[32]]

    def directory(offset, size, prefix, depth):
        _require(offset not in seen and depth < 32, "Invalid ISO9660 directory tree.")
        seen.add(offset)
        data = source._index(read, offset, size)
        spans.append((offset, size))
        i = 0
        while i < size:
            if not data[i]:
                i += _SECTOR - i % _SECTOR
                continue
            base, length, is_dir, raw = record(data, i)
            i += data[i]
            if raw in (b"\0", b"\1"):
                continue
            name = prefix + _name(raw.removesuffix(b";1"), component=True)
            if is_dir:
                source._add(name)
                directory(base, length, name + "/", depth + 1)
            else:
                source._add(name, base, length)
                spans.append((base, length))

    root, size, is_dir, _ = record(pvd, 156)
    _require(is_dir, "Missing ISO9660 root.")
    directory(root, size, "", 0)
    _disjoint(spans)


def _viv(source, read, file):
    _range(0, 16, file.size)
    header = read(file.offset, 16)
    count, end = struct.unpack_from(">II", header, 8)
    _require(header[:4] == b"BIGF" and int.from_bytes(header[4:8], "little") == file.size
             and 0 < count <= _MAX_NAMES and 16 < end <= file.size,
             "Invalid PS2 BIGFILE.VIV header.")
    table = source._index(read, file.offset + 16, end - 16)
    i = 0
    spans = [(0, end)]
    for _ in range(count):
        _range(i, 8, len(table))
        offset, size = struct.unpack_from(">II", table, i)
        raw, i = _string(table, i + 8)
        _range(offset, size, file.size)
        spans.append((offset, size))
        source._add(_name(raw), file.offset + offset, size)
    _require(table[i:] in (b"", b"L232\0\0\0\0"), "Invalid PS2 BIGF directory tail.")
    _disjoint(spans)
    return count


def _zdir(source, read, index, banks):
    _require(0 < index.size <= _MAX_NAMES * 24 and index.size % 24 == 0
             and all(b.size and b.size % _SECTOR == 0 for b in banks),
             "Invalid PS2 ZDIR or ZZDATA size.")
    table = source._index(read, index.offset, index.size)
    rows = tuple(ZRecord(*row) for row in struct.iter_unpack("<6I", table))
    keys = {}
    spans = [[] for _ in banks]
    previous = 0
    for row in rows:
        _require(row.key >= previous and row.bank < len(banks), "Invalid PS2 ZDIR order or bank.")
        previous = row.key
        bank = banks[row.bank]
        start = row.sector * _SECTOR
        _range(start, row.size, bank.size)
        _require(row.absolute_sector * _SECTOR == start + sum(b.size for b in banks[:row.bank]),
                 "Inconsistent PS2 ZDIR sector fields.")
        spans[row.bank].append((start, row.size))
        # The disc repeats resources for locality. Resolve the first record
        # only when the length and opaque final word agree across copies.
        if row.key in keys:
            _require(keys[row.key] == (row.size, row.tag), "Conflicting PS2 ZDIR copies.")
        else:
            keys[row.key] = (row.size, row.tag)
            source._add(f"ZDIR/{row.key:08X}", bank.offset + start, row.size)
    for bank, records in zip(banks, spans):
        cursor = 0
        for start, size in sorted(records):
            if size:
                _require(start == cursor, "Gap or overlap in PS2 ZZDATA.")
                cursor += (size + _SECTOR - 1) // _SECTOR * _SECTOR
        _require(cursor == bank.size, "Incomplete PS2 ZZDATA index.")
    source.zdir = rows
    return len(keys)


def _ps2(image, read, pvd):
    source = Source("PlayStation 2 USA SLUS_208.11", image)
    _iso_files(source, read, pvd)
    count = len(source.names)
    boot = source._find("SYSTEM.CNF")
    _require(source._find("SLUS_208.11").size > 0 and 0 < boot.size <= 4096,
             "Missing PS2 USA boot metadata.")
    _require(re.search(rb"(?im)^BOOT2\s*=\s*cdrom0:\\SLUS_208\.11;1\s*$",
                       read(boot.offset, boot.size)), "Unexpected PS2 boot identifier.")
    # Resolve the physical ISO records before any archive members can
    # enter the same name map. Keep VIV and ZDIR reads in stream order.
    viv = source._find("NFSUNDER/BIGFILE.VIV")
    index = source._find("NFSUNDER/ZDIR.BIN")
    banks = [source._find(f"NFSUNDER/ZZDATA{i}.BIN") for i in range(4)]
    movies = _viv(source, read, viv)
    keys = _zdir(source, read, index, banks)
    source.summary = (f"{count} ISO9660 files, {movies} BIGFILE.VIV entries, "
                      f"{len(source.zdir)} ZDIR records ({keys} keys) in 4 ZZDATA banks")
    source.missing = "PS2 geometry, GS textures, track bundles, audio and video"
    return source


def _xbox_title(source, read):
    file = source._find("default.xbe")
    _range(0, 0x11c, file.size)
    header = read(file.offset, 0x11c)
    base, header_size = struct.unpack_from("<II", header, 0x104)
    cert = struct.unpack_from("<I", header, 0x118)[0] - base
    _require(header[:4] == b"XBEH" and 0x11c <= cert and header_size <= file.size,
             "Invalid original Xbox XBE header.")
    _range(cert, 12, header_size)
    size, _, title = struct.unpack("<III", read(file.offset + cert, 12))
    _require(size >= 12 and title == 0x45410047, "Expected Underground Xbox title 45410047.")
    _range(cert, size, header_size)


def _xbox_directory(path):
    source = Source("Original Xbox 45410047", None)
    source._root = path

    def directory(folder, prefix, depth):
        _require(depth < 32, "Excessive Xbox folder depth.")
        with os.scandir(folder) as entries:
            for entry in entries:
                name = prefix + _name(entry.name, component=True)
                child = Path(entry.path)
                info = _stat(child)
                if stat.S_ISDIR(info.st_mode):
                    source._add(name)
                    directory(child, name + "/", depth + 1)
                else:
                    source._add(name, 0, info.st_size, _Image(child))

    directory(path, "", 0)
    boot = source._find("default.xbe")
    with boot.image.reader() as read:
        _xbox_title(source, read)
    source.summary = f"{len(source.names)} extracted files"
    source.missing = "Xbox geometry, swizzled textures, track bundles and audio"
    return source


def _xiso(image, read, origin, header):
    _require(header[-20:] == _XBOX_MAGIC, "Invalid XISO volume descriptor.")
    source = Source("Original Xbox 45410047", image)
    spans = [(origin + 32 * _SECTOR, _SECTOR)]
    seen = set()

    def directory(sector, size, prefix, depth):
        _require(depth < 32 and sector not in seen, "Invalid XISO directory tree.")
        seen.add(sector)
        base = origin + sector * _SECTOR
        data = source._index(read, base, size)
        spans.append((base, size))
        pending, visited, nodes = [0], set(), []
        while pending:
            i = pending.pop()
            _require(i not in visited and i + 14 <= size, "Bad XISO node or cycle.")
            visited.add(i)
            left, right, start, length, flags, n = struct.unpack_from("<HHIIBB", data, i)
            _range(i + 14, n, size)
            nodes.append((i, 14 + n))
            name = prefix + _name(data[i + 14:i + 14 + n], component=True)
            offset = origin + start * _SECTOR
            _range(offset, length, image.size)
            if flags & 0x10:
                source._add(name)
                if length:
                    directory(start, length, name + "/", depth + 1)
            else:
                source._add(name, offset, length)
                spans.append((offset, length))
            pending.extend(4 * child for child in (left, right) if child)
        _disjoint(nodes)

    directory(*struct.unpack_from("<II", header, 20), "", 0)
    _disjoint(spans)
    _xbox_title(source, read)
    source.summary = f"{len(source.names)} XISO files"
    source.missing = "Xbox geometry, swizzled textures, track bundles and audio"
    return source


def _open(path):
    path = Path(path).absolute()
    if not path.exists():
        return None
    if path.is_dir():
        if not (path / "default.xbe").exists():
            return None
        _stat(path)
        return _xbox_directory(path)
    if not path.is_file():
        return None
    image = _Image(path)
    with image.reader() as read:
        signature = read(0, min(image.size, 6))
    if signature == b"7z\xbc\xaf\x27\x1c":
        size = _archive_size(path)
        if size is None:
            return None
        image = _Image(path, size)
    with image.reader() as read:
        header = read(0, min(image.size, 0x440))
        if header[:6] == b"GNDE69" or header[28:32] == b"\xc2\x33\x9f\x3d":
            return _gamecube(image, read, header)
        if image.size >= 17 * _SECTOR:
            pvd = read(16 * _SECTOR, _SECTOR)
            if pvd[:7] == b"\x01CD001\x01" and pvd[8:40].rstrip(b"\0 ") == b"PLAYSTATION":
                return _ps2(image, read, pvd)
        # XDVDFS volume descriptors are relative to the game partition.
        for origin in (0, 0x18300000):
            if origin + 33 * _SECTOR <= image.size:
                header = read(origin + 32 * _SECTOR, _SECTOR)
                if header.startswith(_XBOX_MAGIC):
                    return _xiso(image, read, origin, header)
    return None


def open_source(path):
    """Return an indexed Source, None for other inputs, or raise on malformed media."""
    try:
        return _open(path)
    except KeyError as exc:
        raise ValueError(f"Required console member missing: {ascii(exc.args[0])}.") from exc


def read_resource(path, name, offset=0, length=None):
    """Read one raw file or slice, without unpacking a directory."""
    source = open_source(path)
    _require(source is not None, "Not a recognized Underground console source.")
    return source.read(name, offset, length)


def inspect(path):
    """Return an ASCII diagnostic for console media, or None for unrelated inputs."""
    try:
        source = open_source(path)
    except (ValueError, OSError) as exc:
        return "Cannot index console source. " + str(exc).encode("ascii", "backslashreplace").decode()
    if source is None:
        return None
    return (f"Need for Speed Underground - {source.edition}. {source.summary}.\n"
            "Read-only index. Use the builder's Inspect action to check verified targets.")
