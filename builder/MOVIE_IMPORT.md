# Offline movie conversion and console trial

The trial converts selected local records into a separate directory for
host diagnostics. It never emits a console application or an SD card tree.
Do not put trial outputs into a playable kit. Only the USA editions listed
in CONSOLES.md have been sampled. There is no verified PAL support.

Run from the kit root with Python 3.12. The movie option also needs NumPy,
SciPy and FFmpeg on PATH for the PS2 MPEG video path. No audio is played.

    python -B builder/console_trial.py --source path/to/US.iso --out sample --movie
    python -B builder/console_trial.py --source path/to/xbox --out course --world --car RX7 --track 1001
    python -B builder/console_trial.py --source path/to/ps2.iso --out course2 --track 1001 --section Z17 --pc-tuning --effects
    python -B builder/console_trial.py --source path/to/ps2.iso --out course3 --track 1001 --world --shared

The first command reads English and font data, mixed banks, car art, a raw
track table and the opening movie. It also adapts car geometry.
With --world the Xbox, GameCube or PS2 track streams and table are processed
together. The output TRACKB directory has updated offsets and a JDLZ wrapper.
On PS2 this path includes conversion of skinned start crowds. On GameCube
it also adapts animation data in the streams and the INGAMEB skeletons.
Use these matching outputs together for the start scene. To isolate
one PS2 section use --section instead. For the static track-region and
track-objects probes, use Z17 on 1001 and read Sections/sample.bin.
Skinned crowd sections such as W38 use a different vertex layout. The
static probes reject them. Test those actors through the start crowd
reader on the --world output with its track table, stream and INGAMEB.
Loading a stream does not prove that all materials or objects are resolved,
that a scene fits console memory or that it renders correctly.
--shared adds six texture packs containing shared vehicle art, menu
backgrounds, map segments, track previews, dynamic art and HUD instruments.
Reduced PS2 HUD textures are resampled to the declared power-of-two dimensions
with centered nearest sampling so each pixel keeps an original palette entry.
This does not restore missing detail or verify in-game placement.
--effects includes supported vehicle sound banks, without a music import.
--pc-tuning is opt-in and changes only a known drive-split item table
variant in the output to match the existing PC 1.4 code path. PROBE_ONLY.json records the
files in the result. Container success does not establish runtime parity.

The Python API console_movies.convert(source, name, destination) expects a
console_source.Source, an existing movie member and a new output path. It
returns the video frame count, stereo frame count, output rate and native
video duration in ticks. Inputs are limited to the tested codec variants,
128 MiB per film, 8000 pictures and 12 million input audio frames. Silent
PS2 files, unknown audio formats and missing data are rejected. No missing
movie is replaced with a trailer or a different language. Archive reads
may require repeated decompression. Prefer a local ISO.

Xbox and GameCube MAD video packets stay intact. Xbox six-channel sound
uses a fixed stereo downmix assuming EA L/C/R/Ls/Rs/LFE order. This mapping
is inferred and needs listening tests. Stereo tracks keep their channel
order. GameCube 32028 Hz audio is resampled to 48000 Hz. PCM reset blocks
avoid extra ADPCM loss at a storage cost. Source audio and video lengths
can differ, especially for logos. The converter preserves each duration
independently and does not stretch sound.

PS2 MPEG-2 frames are decoded with local FFmpeg, then encoded as individual
MAD keyframes using the port's own transform tables. It is a lossy conversion
and can increase file size. The method does not validate untrusted bitstreams
or promise smooth playback on any device. Use only local trusted inputs.
Retail files, sound and artwork do not belong in this source distribution.
