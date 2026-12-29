# Local console vehicle banks

Use Python 3.12 with `console_source.py` next to `vehicle_audio.py` or on
`PYTHONPATH`. Supply an original Xbox 45410047 game directory or an unpacked
GameCube USA GNDE69 or PlayStation 2 USA SLUS_208.11 ISO. A 7z container
must first be extracted to avoid replaying the compressed disc for every
bank read. Xbox disc images with the same indexed files are untested.

```powershell
py -3.12 -B builder/vehicle_audio.py --input $original --output $stage
```

The caller owns a staging root outside the original installation. It can
already contain other data directories. It must have no existing `Sound`
entry. For integration call `vehicle_audio.convert(source, stage)` with
the result of `console_source.open_source(path)`. It returns a tuple of
relative file names after moving the complete staged `Sound` directory
into place. Handle `OSError` and `ValueError` as conversion failures.

Only local vehicle, tyre and environment ABK banks listed by `bank_names`
are read. The converter verifies the path list and the ordered set of input
hashes before processing a graph. A changed, incomplete or different edition
requires separate validation. There is no PC fallback. Keep the results
local. No music, movies, speech, front-end audio or executables are inputs.

## How the port reads these banks

The converter maps mono console samples to PCM16LE in a little-endian
BNK, retaining the sample slots, frame counts, rates and inclusive loop
endpoints. Source codecs are Xbox IMA, PS2 ADPCM, GameCube DSP ADPCM and
resident GameCube big-endian PCM. See the format references for
[EA defaults](https://github.com/vgmstream/vgmstream/blob/master/src/meta/ea_schl.c),
[Xbox IMA](https://github.com/vgmstream/vgmstream/blob/master/src/coding/ima_decoder.c),
[PS2 ADPCM](https://github.com/vgmstream/vgmstream/blob/master/src/coding/psx_decoder.c)
and [GameCube DSP](https://github.com/vgmstream/vgmstream/blob/master/src/coding/ngc_dsp_decoder.c).
Conversion requires no third-party decoder or network access.

The Xbox descriptors and the fixed PS2 and GameCube record sequences
describe the same kinds of operations. Only recognized forms are mapped
to the restricted language consumed as data by
`EngineAudioGraph::compile`. No instructions from the banks are run.
The converter keeps the input's own parameters, curves, player tables,
triggers and routing, including the different GameCube Sparkchatter
curves. GameCube packed byte fields remain in byte order while the numeric
fields change endianness. The resulting ABKs target the port's readers.
They retain the source platform marker. Retail executable compatibility
has not been tested.

## Checks and limits

Run the unit tests alone or supply a source and the directory containing
the native host tools. Repeat `--source` to check more than one edition.

```powershell
py -3.12 -B builder/test_vehicle_audio.py
cmake --build $hostBuild --target nfsu_audio_dump nfsu_engine_audio_check nfsu_effect_audio_probe nfsu_probe
py -3.12 -B builder/test_vehicle_audio.py --host $hostBuild --source $original
```

The media test checks the exact output file set, the native decoded PCM
manifest and native engine and effect control traces. The two empty stream
directories belong only to the temporary test fixture for the native
scanner. No WAV export or audio playback is needed. Running
`nfsu_probe summary` on this isolated staging root will report missing
game data. A successful sound conversion alone cannot establish readiness
for play.

- Engine, exhaust and turbo banks need compatible car tuning from
  `Global/GLOBALB.BUN` for their complete race loaders. Control traces
  exercise the graphs separately.
- The native player limit excludes the drift banks. Wind needs callback 6,
  which the interpreter rejects. The upgraded pavement tyre bank
  `SKID_PAV2_MB.abk` uses an unsupported shape in callback 28. This
  can stop the race effects group on upgraded tyres. These banks retain
  their authored data. Only their decoded PCM is covered by the media test.
- Traffic, props and collision loaders authenticate specific retail bank
  hashes. Converted banks cannot satisfy those checks. They remain in
  force, independently of PCM and control-trace results.
- This tool does not assemble a playable installation. It does not check
  the sound of the final mix, runtime memory use on devices, or hardware
  playback.
