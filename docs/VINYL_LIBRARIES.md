# Vinyl library palette layouts

Compressed P8 records describe the index-chain virtual start at info +48
and the palette virtual start at info +52. The difference is the physical
palette offset inside the decompressed JDLZ blob. The complete mip chain is
info +56 bytes; the palette contains 256 ARGB words.

The supplied Eclipse library stores its palette immediately after that
complete chain. Other supplied car libraries align the palette to 128 bytes.
The old loader inferred the aligned offset and rejected the packed records
before composition. Career selection and purchases still stored the intended
part, but the composer skipped its unusable source. Thus selecting a design
could leave the stock body unchanged even after a successful purchase.

The loader now reads the declared offset and accepts those two layouts. It
still requires an exact decompressed size, a complete palette, valid blob
bounds and zero alignment padding when present. Other palette addresses,
overlap, truncation and inconsistent headers are rejected. Raw P8 storage
and ARGB expansion are unchanged. The rule does not depend on a car name,
file date, part hash or replacement retail asset.

Input provenance for the 2026-11-29 reproduction:

- `Cars/ECLIPSE/VINYLS.BIN`: 16859016 bytes, SHA-256
  `c288b91720a74547664571d67b8bdce6ab6319de3585b4158a9dddfc0375e550`.
- `Cars/CIVIC/VINYLS.BIN`: 16222836 bytes, SHA-256
  `101f35faf968a29fe9f2b22249f155060ae098d9cf5e867a1538dca67501d54a`.

These identities describe the actual read-only inputs, not a claim that the
Eclipse file is an unmodified 2003 release. Its texels are decoded in place.
The original PC P8 upload copies the indexed ARGB palette word; see the
native upload evidence in [BODY_SKIN.md](BODY_SKIN.md). No power, performance
or color difference is invented to compensate for the missing vinyl.

`nfsu_texture_tests` covers packed and aligned P8 records, the full mip chain,
all palette bytes, ARGB expansion and malformed-layout refusal.
`nfsu_vinyl_garage_retail` drives the ordinary CareerGarage and frontend bank
interfaces for Eclipse and Civic. It checks real source and mask pixels,
cursor-only FLAME1/TEAR1 preview on an empty layer before the first accept,
one-B restoration of the exact old body, repeat hover and purchase of the
same design, layer composition, remap colors, reorder, save/load,
Quick Ride and fixed-performance local garage reentry, removal and warm
geometry-cache reuse. Career
cases also render the actual placed owned race actor through the chase
camera and validate the skin bound by
the cached and reference RaceGpuScene command paths.

To retain fresh reference images outside retail, run the registered test
executable with the retail root and a nonexistent output directory:

```text
nfsu_vinyl_garage_tests <retail-root> <new-output-directory>
```

The captures use production assets and the CPU reference renderer. They do
not establish native Switch rendering, input timing or device-cache behavior.
There is no save-format change: selected vinyl and remap parts remain in
the existing ride slots, and Quick Ride retains its existing per-session
per-car storage semantics.
