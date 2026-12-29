# Reading an Underground console source

The builder can identify these console copies and read their original bytes.
[Prepare data](CONSOLE_PREP.md) imports selected banks, cars, tracks,
vehicle sounds and movies for local host tests. For an SD build use
[Inspect and Build](README.md) with a verified source and target.
No reader mounts media or modifies the original.

## Inputs checked

- **GameCube USA GNDE69** in a plain ISO or GCM. The reader checks the disc
  identifier, magic and big-endian file system table (FST). Directory parent
  and end indexes determine the relative paths.
- **PlayStation 2 USA SLUS_208.11** in a plain ISO9660 image. The reader checks
  the PLAYSTATION volume, SYSTEM.CNF boot line and presence of the matching
  executable. It indexes the files in NFSUNDER, including BIGFILE.VIV and
  ZDIR.BIN with all four ZZDATA banks. All six must exist in the ISO
  directory. A BIGFILE.VIV member cannot replace a missing disc entry.
- **Original Xbox 45410047** in an extracted directory containing default.xbe.
  The reader checks the XBE header and certificate title ID. It rejects links
  and Windows reparse points in the tree. The XISO reader also handles XDVDFS
  directory nodes at a partition base of zero or 0x18300000. Both layouts
  have synthetic tests, including a streamed partitioned image. For real
  Xbox media, only the extracted directory has been verified.

These checks identify layouts. They do not authenticate a disc, verify every
payload, or establish compatibility with other regions and revisions.

## API

Use Python 3.12 from the builder directory. Importing the module does no scan.

```python
from pathlib import Path
import console_source

path = Path("disc.iso")
report = console_source.inspect(path)
if report is not None:
    print(report)
```

`inspect` returns None for PC folders and unrecognized inputs. A string is an
ASCII diagnostic for the user, including malformed or unsupported console
sources. Use open_source and its edition field for program selection.
The diagnostic string alone cannot authorize a build.

For a recognized source, reuse an index across reads.

```python
source = console_source.open_source(path)
if source is not None:
    print(source.edition, len(source.names))
    name = "GLOBAL/GLOBALB.BUN"
    size = source.size(name)
    prefix = source.read(name, offset=0, length=min(size, 64))
```

`open_source` returns None for unrecognized sources, raises ValueError for bad
metadata and can raise OSError on I/O failure. A missing resource raises
KeyError. `read_resource(path, name, offset=0, length=None)` is the single-read
shortcut. Omit length to request the rest of a file. Requests must fit the
indexed file and stay within 64 MiB per read. Use successive ranges for larger
files. Names are ASCII, case-insensitive and relative, with either slash style.
The index limits directory depth to 32, names to 16384 and combined on-disc
directory and table data to 8 MiB. Each read reopens the input and checks its
file identity, size and modification time.

### PS2 container lookup

- The BIGF directory in BIGFILE.VIV stores a little-endian archive length,
  then big-endian entry count, table end, member offsets and lengths. Movie
  paths such as `Movies/DragTut.mpc` can be read directly.
- `source.zdir` lists every physical record, including duplicates and
  zero-length members. Each record contains six little-endian 32-bit fields
  named `key`, `bank`, `sector`, `absolute_sector`, `size` and `tag`. Sectors
  are 2048 bytes. The first sector number is relative to its bank, the second
  to the concatenated ZZDATA banks. The final word remains opaque.
- `source.names` includes one `ZDIR/XXXXXXXX` entry per distinct hexadecimal
  key. Named reads also accept the original resource path, for example
  `CARS/240SX/GEOMETRY.BIN`. For lookup, uppercase the path, use backslashes,
  start at 0xffffffff, then multiply by 33 and add each ASCII byte modulo
  2^32. The index stores keys, so matching a path cannot rule out a collision.
  Repeated keys must agree on size and tag. The reader chooses the first copy.
  To inspect another copy, read the corresponding raw bank at the sector
  offset using `source.read` and a bounded length.

### Optional 7z stream

The reader looks for 7z or 7zz on PATH and then for
`C:/Program Files/7-Zip/7z.exe` on Windows. A single unencrypted ISO or GCM
in a 7z archive can be read through standard output. The reader never supplies
an extraction destination or creates paths from archive names. A listing over
1 MiB or multiple files yields None so the PC reader can handle that input.
The declared image is limited to 9 GiB and each invocation to 180 seconds.
It caches the first 2 MiB for backwards metadata reads. Other metadata must be
in forward order. This was tested with the single-ISO PS2 archive. The stream
stops after the requested bytes, so it does not verify full archive integrity.
Every read starts another stream. Prefer a plain image for repeated access.

## Verification

From the checkout root, run synthetic valid and malformed cases with
`py -3.12 -B builder/test_console_source.py`. To verify the private copies
locally, supply the three paths in the order shown. The final 7z argument is
optional. No retail assets belong in the checkout.

```powershell
py -3.12 -B builder/test_console_source.py --media $gcImage $ps2Image $xboxFolder $ps2Archive
```
