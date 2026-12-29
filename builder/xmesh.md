# Xbox solid lists

`xmesh.convert(data)` accepts one complete Xbox `CARS/*/GEOMETRY.BIN`.
`xmesh.convert_root(data, source_offset, output_offset)` accepts a single
`0x80134000` chunk including its header. Each offset is the absolute byte
position of that header in the corresponding bank. The bank writer must
update enclosing sizes, offsets and alignment after replacing a root.

Both functions return bytes for the host readers. They require no other
game installation. Unsupported layouts and inconsistent ranges raise
`ValueError`. A `0x134004` directory distinguishes car geometry from
embedded bank solids, which have a `0x134003` hash table alone.

## Record conversion

Lengths exclude the eight-byte chunk header. Alignment is absolute.
Record prefixes use byte `0x11`, even though the same byte may also begin
valid record data. Car mesh containers begin on 128-byte boundaries. The
writer rebuilds their directory offsets, inclusive lengths and hash table
and relocates the standalone file's auxiliary data.

The Xbox `0x134B00` record starts with a format word followed by four
little-endian 16-bit fields for flags, vertex count, material count and
stride. The host reads a 64-byte `0x134900` record. Face counts come from
the consecutive material spans, checked against the stored index buffer.
Some Xbox solid headers report more faces than the buffer contains.

| Buffer | Conversion |
| --- | --- |
| Vertices | Move normals from the end of a 36-byte Xbox vertex to follow position. Keep color and UV together. |
| Unlit vertices | Preserve the 24-byte embedded layout. For cars, derive missing normals by summing incident triangle cross products and normalizing. |
| Skinned vertices | Move the three weights after color and UV. Divide Xbox transform row indices by three to obtain float indices into the draw's byte palette. |
| Materials | Move the index count between the bounds. Keep texture slot, key and palette. Write first index and flags at the end of the 60-byte host record. |
| Faces | Preserve triangle order, vertex order and the zero tail for an odd triangle count. |
| Attachments | Realign the list and preserve every 80-byte marker. |

The vehicle reader requires a material key list even when its count is
zero. It also requires positive draw lengths and nonempty meshes.
The unused trailing draw of `CIVIC_KIT13_REAR_BUMPER_A` and the entirely
empty `ECLIPSE_KIT00_SPOILER_D` have no indexed triangles. They contribute
no vehicle draw or replacement geometry. Embedded empty solids stay in
their original order.

## Validation

Run `python -B builder/test_xmesh.py` for the offline fixtures. For local
data, use `nfsu_probe meshes` on each translated vehicle file, then
`nfsu_probe stock-parts` with the Xbox global bank, vehicle and translated
shared models. A named stock slot may have neither the requested hash nor
its fallback in the original Xbox directories.

Use `nfsu_probe track-region` for ordinary embedded geometry. Its static
reader accepts 24-byte vertices. The separate crowd reader in
`src/start_crowd.cpp` consumes 60-byte skinned vertices. Static region
validation cannot establish crowd animation or rendering correctness.
