# Underground PS2 car geometry

`pmesh.convert(data)` accepts the bytes of one complete, offset-zero
`Cars/<name>/GEOMETRY.BIN` from the USA SLUS_208.11 release. It returns a
standalone car archive in the mesh layout read by the port. Input is limited
to 32 MiB, output to 128 MiB. A malformed directory or unsupported packet
raises ValueError. The caller remains responsible for choosing the source
edition and keeping the returned data private.

The decoder needs no console executable, emulator or second edition. With the
console reader available, a caller can use the following from `builder/`.

```python
import console_source
import pmesh

source = console_source.open_source("disc.iso")
if source is not None and "SLUS_208.11" in source.edition:
    car = pmesh.convert(source.read("Cars/240SX/GEOMETRY.BIN"))
```

## Layout and checks

The archive directory, character strings, hashes and bounds are little-endian
where applicable. Directory identity comes from each solid key. Different
long names can have the same truncated display name.

- The geometry children are 0x134A00 (header), 0x134A01 (packet table) and
  0x134A02 (VIF data). The table gives a contiguous range of 16-byte units,
  vertex and face counts, material group, texture and effect slots. Payload
  commands are read as a fixed sequence of fields, never executed.
- Positions come in groups of up to four X values, then Y, then Z, in the
  source slot order. Short groups use the corresponding smaller UNPACK
  format. Each packet bounds these positions with 0.01 of padding. UV pairs
  use `u0,v0,v1,u1`, then an ordinary two-component tail for an odd count.
  The plate corner test and the source vertex capacity check exercise that
  reversal. RGB bytes are kept. The observed constant PS2 alpha of 127 maps
  to opaque host alpha.
- Lit packets have signed byte normal components in four-lane groups. The
  converter divides them by 127. Unlit packets have no stored normals. For
  the port's fixed vertex layout it sums adjacent oriented triangle area
  vectors within the packet and normalizes the result. A zero sum stays zero
  for collapsed or exactly opposing faces. This can split a shared source
  vertex and increase the output vertex count.
- Two mask windows describe suppressed strip vertices. In packet group
  `g = (count - 1) // 4`, the leading window uses word 0, except word 3
  for group 3 and word 2 for group 7. Bit `14 - i` addresses lane i in
  the first window. The trailing window uses word 3 and bit `4*g + 5 - i`.
  An implicit middle bit can be recovered because every strip starts with
  two suppressed kicks. The converter checks pairs, overlapping bits and
  face totals, then alternates winding from the start of each strip.
- The port gets aligned vertex, material and triangle buffers and new
  directory offsets. The archive writer and hull checks follow the shared
  structure of the GameCube adapter. No other adapter is imported. Original
  texture and effect hashes, markers, auxiliary records and collision data
  are retained. The auxiliary records are opaque to the port. Their packet
  references describe the original PS2 data.

## Limits and verification

Some solid headers budget more faces than their packets actually contain.
Only packet triangles are emitted. The empty ECLIPSE_KIT00_SPOILER_D has
no drawable packet and is omitted with a warning. Other unexpected empty
meshes fail. The checks below verify the structure and packet counts.
Visual equivalence, in-game lighting, material effects, animation, damage
and device behavior remain unverified. This module does not convert tracks,
textures or audio and does not establish that a console copy is playable.

From the checkout root use Python 3.12. The second command needs the private
PS2 ISO, the console reader beside the script or on PYTHONPATH, and the host
probe with its runtime libraries on PATH. It verifies every car path in
`builder/assets.txt` and writes one temporary converted archive at a time.

```powershell
py -3.12 -B builder/test_pmesh.py -v
py -3.12 -B builder/test_pmesh.py --media $ps2Image $probe
```
