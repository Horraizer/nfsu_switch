# PS2 USA resource adapter

Use the owner's SLUS_208.11 image with the console source reader. The adapter
only returns bytes. It never writes to the image or starts the game.

```python
from pathlib import Path
import console_source
import psdata

source = console_source.open_source(Path("ug-us.iso"))
car_pack = psdata.convert(source, "Cars/240SX/TEXTURES.BIN")
track_pack = psdata.convert(source, "Tracks/TEX1003TRACK.BIN")
front = psdata.convert(source, "FrontEnd/FrontB.lzc")
```

Use logical names for dispatch. The reader resolves the physical ZDIR entries.
A standalone PS2 pack already in memory can be passed to
`convert_textures(data)`. Unsupported resources raise ValueError.
The adapter does not copy substitute data from other editions.

## Implemented layouts

- A standalone version 3 texture pack contains a B3310000 table container and
  a 33320001 data chunk. An optional blob table identifies compressed storage.
  Compressed records use absolute JDLZ offsets and a palette after aligned
  index data. Raw records use separate image and palette offsets relative
  to the aligned data start. Names and texture keys come from the source.
- The 84-byte GS descriptor stores the pixel format at +4, dimensions at
  +16 and the swizzled transfer flag at +23. The converter expands PSMT4
  low nibble first, reverses the GS transfer order when flagged, swaps CLUT
  address bits 3 and 4 for PSMT8 and converts RGBA to BGRA. A GS alpha of
  128 maps to 255 using saturated doubling. PSMCT32 is accepted for linear
  raw data. Output uses the native P8 or A8R8G8B8 format and JDLZ storage.
- Global/GLOBALA.BUN and FrontEnd/FrontB.lzc have embedded raw packs.
  Their normalized blob offsets are measured from the start of the bundle
  image. Unrelated chunks retain their original bytes and alignment modulo
  128. This does not convert their PS2 geometry or verify rendering.
- `convert_events(data)` takes the compressed FrontB file and returns a
  JDLZ file with its embedded textures and event table adapted. Each
  320-byte PS2 event has three 24-byte rival slots at +0xD4. Padding each
  eight-byte name to twelve bytes moves its preset key from +8 to +12
  within the slot. The trailing settings move from +0x11C to +0x128.
  The adapter preserves the original settings, race slots and ordering.

## Scope and verification

The standalone reader rejects empty traffic packs, mixed bundles and
non-power-of-two HUD images. Car geometry needs a separate VIF decoder.
In particular the PS2 mesh uses 00134A00/01/02 in place of the native
00134900 and 00134B01/02/03. A passing texture or event probe does not
establish that a complete PS2 input can build a playable game.

Run synthetic regressions from the repository root.

```text
py -3.12 -B builder/test_psdata.py
```

For the optional host test, put the probe's runtime libraries on PATH.
Select an existing private scratch directory. The test creates an isolated
temporary subdirectory for each run and removes it at exit.

```text
py -3.12 -B builder/test_psdata.py --iso ug-us.iso --probe build-release/nfsu_probe.exe --scratch out
```

This checks native texture loading and decoded pixel digests, the embedded
front-end texture pack, the event table and an event 1 timing replay. The
global database and track bundle used by this test come directly from PS2.
The timing replay uses the host probe's built-in drive. It does not test an
entire campaign, the original executable, or console hardware.
