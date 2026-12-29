# Console English and gameplay banks

Use `banks.convert(source, name, *, texture_converter=None)` with a
`console_source.open_source(...)` result for Xbox, GameCube USA or PS2 USA.
It returns bytes. Write them under the requested relative name in a separate
output tree. The adapter uses only the selected console source. It does no
file placement, borrowing from other editions or engine modification.

## Language files

- `Languages/LANGUAGE_ENGLISH.BIN` returns the original validated console file.
- `Languages/English.bin` rewrites the widened byte strings and hash directory
  for `career_language`. Byte offsets become offsets into the single-byte pool.
  Sign extension is removed without changing the original low bytes. The
  reader rejects certain CP1252 characters. The converter leaves those
  characters intact. An entry with a real wide character fails conversion.
- The same file includes the shared fonts from GLOBALA, GLOBALB and INGAMEB
  in FNTF format. GameCube glyph and pair records have big-endian fields,
  but its kerning count is little-endian. FrontB's local fonts remain in
  FrontB. In particular the GameCube Impact texture is scaled relative to
  its glyph coordinates.
- `Languages/LanguageTextures.bin` selects the corresponding texture records
  by name and hash. Each glyph must fit its source atlas. The platform
  modules `xtex.convert`, `gtex.convert` or `psdata.convert_textures` are
  selected by source edition unless given explicitly. The HUD decoder takes
  no palette, so indexed textures are expanded through their own palette to
  BGRA. Xbox DXT3 data retains its compression. The standalone pack has
  absolute JDLZ offsets, so it cannot be embedded unchanged in another bank.
- `banks.font_pack(source)` is the console-format intermediate pack. It can
  be used to test the platform module separately.

## Mixed banks

`Global/GLOBALA.BUN`, `Global/GLOBALB.BUN`, `Global/INGAMEB.BUN` and
`FrontEnd/FrontB.lzc` return raw chunk images. The race reader accepts a raw
image under the .lzc name. Conversion widens each of the three rival names
in an event from eight to twelve bytes with zero padding. Rival preset keys,
tuning bytes, event order and the GLOBALB gameplay tables are preserved.
Following chunks keep their original alignment modulo 128.

Embedded texture data stays native by default. For Xbox and GameCube pass
`texture_converter=xtex.convert` or `texture_converter=gtex.convert` to
convert each embedded pack too. Do not pass standalone PS2 texture output
as an embedded pack. PS2 FrontB with art can instead be produced directly
by `psdata.convert` from the source. Do not widen the event table twice.

## Scope of checks

Run `python -B -m unittest discover -s builder -p test_banks.py -v` without
game files. With locally converted banks, use `nfsu_probe textures` and
`export-textures` on LanguageTextures.bin, `car-parts` on GLOBALB and
`race-events` on GLOBALB and FrontB. For the first course, `race-route`,
`race-timing` and `vehicle-track` also need the same edition's original
`Tracks/TRACKB1003.lzc`.

The engine checks PC-specific file identities in career.cpp and frontend.cpp.
The console 240SX tuning record differs from the built-in reference. These
checks and the original tuning stay unchanged. Table and atlas probes do
not validate full game startup, menu layouts, world geometry or gameplay
on hardware.
