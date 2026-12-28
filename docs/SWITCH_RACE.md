# Event 1 on Switch (#196)

`nfsu_switch_race.nro` runs the selected car through event 1's forward
track-1003 circuit for two laps. Issue #315 selects the car with `--car NAME`
from the 20 playable racers of the retail car type table - the event0 player
car is `--car INTEGRA`, its rivals `--car ECLIPSE|SUPRA|CELICA` - each with
its own geometry, textures, parts, wheel table, skin, shadow texture and
handling record; without `--car` it is the stock 240SX, unchanged. It uses
`RaceSession` from #192, the #59
controls and chase camera, #157 residency, and #198's deko3d track path with
#171 native DXT. The race also uses the command cache merged in #206 and
the bounded track loader merged in #207.

## Underground release gate

Before delivering a Switch build, run the existing retail PC gate:

```powershell
ctest --test-dir build-release --output-on-failure -R "^nfsu_career_critical_flow_retail$"
```

A new profile goes through the production menu action, welcome, prologue
decode, UG0 loader and two seconds after GO. An isolated save with a Civic
reopens through the same action and publishes its car and event map.
The map case first exercises the missing-art failure that previously
surfaced as map::at. The gate requires both routes and uses the race
draw, resource budget and save checks already in the critical-flow test.

The test uses PC retail assets and the shared production code. Switch SDK,
GPU execution, SD and controller behavior have separate coverage.
`nfsu_career_full_retail` covers the authored stages and memory budgets.
Full finish rendering is available with
`tests/career_full_retail.py --finish-sweep`.
`nfsu_career_garage_live_retail` covers live preview and purchase publication.

## Quick Race split-screen

From the main menu choose Multiplayer, then Quick Race / Split Screen.
The Switch controller-selection applet assigns slots 1 and 2. Player 1
can choose Top / Bottom or Left / Right under Split. Each player selects a
car and presses Y on their own controller to open its garage. The room
opens one garage at a time and remembers each player's appearance per car
until they leave Multiplayer. Player 1 can set the track, lap count, shared performance tier and
civilian traffic (Off, Low, Medium or High). Circuit, Sprint, Drag and
Drift have two human racers. Drift runs without civilian traffic and
placement is decided by the drift score. Both drivers can finish their
run after the other driver has crossed the line.
On a paired controller use ZR/ZL to accelerate/brake. On a sideways
Joy-Con use SR/SL. Use A (the right face button in the sideways layout)
for nitrous when the selected tier installs it. Press + (or - on a left
Joy-Con) to pause, then choose Leave Race to exit. Reconnection stops
the race clock and reopens controller selection. When using a single
Joy-Con in menus, the right face button selects, the lower button goes
back and the stick navigates. Solo and LAN need a full controller or
paired Joy-Cons throughout, including the garage and lobby. Reconnect a
full controller after a disconnect. Returning to the main or Multiplayer
menu enables single Joy-Cons again.

In Drag, steer to change lanes. In Drag and manual races, move the right
stick up/down to shift on a full controller. L/R change the music track.
On a sideways Joy-Con, the upper face button shifts up and the left face
button shifts down. The lower face button is the handbrake. The outer
ZL or ZR changes the camera when the face buttons shift gears.

The room has a Steering option for each player. Tilt uses the connected
motion sensor while Stick is the default. Hold the controller straight at
the countdown, then rotate it like a wheel. L3 re-centers on a Pro
Controller or paired Joy-Cons. On one sideways Joy-Con, press its original
L or R shoulder button. Moving the stick takes priority. A disconnected
or stale sensor falls back to the stick.

Both views draw one live world with separate chase cameras, HUDs and
headlight projections. Circuit and Sprint have individual minimaps.
Track animation and movable scenery are shared. Effects in the room
controls particles from the cars and the track, including wheel spray,
sparks, exhaust smoke and active scenery emitters. Wet Reflections enables
the wet-road pass for each view. Particles default to On and Wet Reflections
default to Off. Full-screen blur and the dynamic
reflection capture are disabled in split-screen. The retail PC test
`nfsu_split_screen_retail` covers the four modes, individual controls and
HUD, the start of each Drag and Drift course, pre-start purge, on-track
boost, scene animation and shared GPU resources.
In Circuit and Sprint, each player can trigger the single-player landing
shake and roadside shot in their own view, with the shared simulation
clock unchanged. The Switch
controller applet and deko3d output require a hardware playthrough.

Options > Race Resolution offers docked 1080p for solo races. It renders
the world and presents at 1920x1080. The saved 1080p choice uses the
normal portable defaults when undocked. If the measured GPU allocations
do not fit, the renderer retries at 720p. Menu resolution is independent.

Local split-screen has a 720p cap in both layouts. Selecting 540p renders
the shared scene at 540p. Auto, 720p and 1080p all use 720p for split
play, docked or handheld. The saved solo setting stays unchanged.

Build with `-DNFSU_SPLIT_DIAGNOSTICS=ON` to record
`sdmc:/nfsu-split-profile-NNNN.csv` during a local race. Leave the race to
flush the file. It includes simulation, traffic, contact solving, audio,
scene preparation, submitted geometry, GPU passes and resident GPU memory.
The GPU column `gpu_frame` identifies the completed frame being reported.
For comparisons use the same track and resolution, and vary one of layout,
traffic, effects or wet reflections at a time. The normal build omits
this capture.

## Install and use

For the HOME Menu forwarder, every updated build uses the filename
`NFSU_switch.nro` at `sdmc:/switch/nfsu-switch/NFSU_switch.nro`. To stage
that layout locally, configure a clean SDK Release tree with tests enabled
and all diagnostic and AA overrides off. Build the `nfsu_switch_release`
target with CMake 3.21 or newer. It requires passing compiler flag, NRO
and embedded asset checks and compares the staged copy with the tested
gameplay NRO. Use the named CMake options for diagnostic builds. Defining
diagnostic macros through global compiler flags, even with value zero,
fails compilation of the gameplay target in a production configuration.
Use `release/switch/nfsu-switch/NFSU_switch.nro` inside that build tree
only after the target succeeds. No files are installed by this target.

For the direct diagnostic entry, copy the supplied NRO to `sdmc:/switch/nfsu_switch_race.nro` and launch in
full-memory Homebrew Menu mode. Keep the existing 12 first-lap files under
`sdmc:/nfsu`. The default stock selection needs no additional retail file: the track-info table is
read from the checked `Global/GLOBALB.BUN`, not the modified desktop
`GLOBALB.LZC`. The gameplay NRO reads the same optional `assets.cfg` as
the standalone asset checker. A positional root takes priority. Run the
checker separately for manifest validation.

Configure `-DNFSU_RACE_BUILD_TAG=<head-or-build-id>` for a supplied label.
Without that option, a non-local `NFSU_TRACK_BUILD_TAG` is inherited so the
track build command also labels the race NRO; otherwise the current Git
HEAD (12 characters) is used. Reconfigure after changing HEAD. Source
exports without Git need an explicit label. The menu and nxlink performance
lines clip labels to 12 characters. The NACP display version uses the first
15 ASCII characters. The startup journal and nxlink build line carry the
full tag. CTest checks the ELF, packaged tag and NACP display field.

Use separate SDK trees for campaign diagnostics. Enable
`NFSU_SWITCH_CAMPAIGN_SWEEP` for the smoke run and add
`NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP` to verify finishes and saves.
The two modes keep separate evidence below `sdmc:/switch/nfsu-<tag>/`
in folders named by mode and campaign manifest digest. A single-event
run writes its own summary and shares matching case logs. A mismatched
or interrupted log is preserved. Use a fresh build tag for a clean run.

Without a selector the game starts at the frontend. Use `--live` or
`--replay` for a direct diagnostic run. The options `--panel`, `--hud-trace`
and `--car-shading` require one of these selectors. With nxlink, optional
arguments are `[sdmc:/nfsu] [--live|--replay] [--panel|--profile-frame]
[--sky on|off|early] [--particles=on|--particles=off] [--tuned]
[--car NAME] [--glows] [--car-shading on|off] [--wet-road-reflections on|off]`.
`--profile-frame` requires direct presentation. `--car NAME` resolves the
name against the car type table of the installed `Global/GLOBALB.BUN`, so a
selected racer's own three files must also sit under `sdmc:/nfsu/Cars/<NAME>`
(`GEOMETRY.BIN`, `TEXTURES.BIN`, `VINYLS.BIN`; the stock car's six-file set
still covers the 240SX). `--tuned` stays the 240SX's own preset and is
refused with any other car.
Issue #253 adds `--hud-trace` for a logged submitted HUD state on each direct
frame. It requires HUD enabled and excludes the panel. Its
timestamp is submission time, not scanout; logging changes frame cost and
must be off for performance acceptance. See [HUD_253.md](HUD_253.md) for
capture commands, matched shift evidence and remaining console criteria.
`--sky` exists for console cost A/B runs (issue #227): `on`, the default,
draws the sky after the opaque world; `off` records no sky draws; `early` is
a diagnostic that submits the sky with the opaque pass at its list position,
as the renderer did before #227. Every result page names the mode.
RomFS holds the three checked
offline shaders and the repository's authored `tests/recordings/event1.txt`.
It contains no retail or derived game asset. The application writes no SD
file; every retail input is opened read-only.

Live single-player races handle audio buttons separately before mapping
vehicle input through `switch_race_buttons`. Replays keep their recorded
logical controls.

| Control | Action |
| --- | --- |
| Left stick / D-pad | Steer, with #59 calibration/filter |
| ZR | Throttle |
| ZL | Brake; hold at rest for #59 reverse assist |
| B | Handbrake |
| Right stick up / down | Shift up / down in Drag |
| A | Nitrous |
| L / R | Previous / next music track, including in Drag |
| X | Next shared chase-camera POV |
| Minus | #60 vehicle reset |
| Y (hold) | Sound the horn |
| Plus | Pause or resume |

The diagnostic panel retains Y for pause and Plus for results. For
split-screen and LAN, see [race controls](GETTING_STARTED.md).

Release controls during the countdown to clear the shared hot-plug latch.
Disconnected pads contribute neutral input. Pause, loss of focus and OS
suspension reset the frame clocks. In live single-player races the real
display interval passes through the PC race clock described in RACE_TIMING.md.
The planner, player, traffic and rivals share one world update per measured
interval. The vehicle solver divides that interval into smaller slices before
publishing gear and speed. A stall longer than three display periods advances
at most three periods. Fixed-tick replay and A/B capture retain the recorded
input order and consume at most eight 60 Hz ticks per display.

The menu and loading progress use the libnx framebuffer. Direct mode closes
it before creating the deko3d swapchain. It draws the #64 speed, tachometer,
needle, red zone and gear at native 1280x720 after any scene upscale;
`--no-hud` disables that overlay for paired measurements. Other race status
still reaches nxlink. Use `--panel` on a direct run for the diagnostic
readback panel with race status and heap rows. For `--replay` and detailed
profiling, the framebuffer result screen stays up after the renderer
closes. Press Plus to dismiss it. It contains run statistics that can be photographed without
nxlink stdout. Loading, result and error text is clipped to 105 columns.

## Replay parity

Replay reads the exact bundled LF recording, verifies its SHA-256, and
feeds every run through the shared input mapping, simulation and residency.
It prints each `tick SHA256` row to stdout/nxlink. The digest input matches
`nfsu_race`: encoded session bytes, that tick's residency line including LF,
and the resident record indices in ascending little-endian order. Startup
residency lines precede the binary step digests in the sequence hash.

Stdout/nxlink prints the result, the sequence hash and a SHA-256 over all
textual step rows. The result screen shows the mode, outcome, both lap
times, total, both hashes, last step and `REPLAY EQUAL`, `RUNNING` or
`DIFFERENT`. `REPLAY EQUAL` appears only after all input has been consumed,
both hashes match, and the exact finish, lap times and zero-reset result
match. A mismatch prints `REPLAY DIFFERENT`. `nfsu_race_run_tests` pins the
recording extent, results and hashes; its retail invocation prints the
current values.

The SDK-free executable tests the very same console orchestration:

```text
nfsu_race_run_tests tests/recordings/event1.txt
nfsu_race_run_tests tests/recordings/event1.txt X:/Games/NFSU
nfsu_race_run_tests tests/recordings/event1.txt X:/Games/NFSU --sample-draws
```

The first command is CTest's `nfsu_race_run_tests` and needs no game data. It
checks clock debt, recording identity and extent, invalid call order,
resource/texture rebasing, capacity refusal and mismatched cameras. The retail
run checks every step hash and the result, uploads/retires the combined table
through the neutral ledger, and validates selected race views.
`--sample-draws` also checks one view per second; `--full-draws` checks every
tick's draw commands. The retail test prints the sampled view and maximum draw
counts. No desktop trace is described as console execution evidence.

CTest runs the third command as `nfsu_race_run_retail` (label `retail`) when
the build is configured with `-DNFSU_RETAIL_ROOT=<installation>`, and a
Release configure also registers the `--full-draws` run as
`nfsu_race_run_retail_full_draws` (labels `retail` and `retail-full`).

## Drawing, residency and memory

The loader and native textures are #198's `TrackSlice`. The track and car
commands are joined with rebased upload indices and drawn in one deko3d
pass with one camera. Two depth targets are paired with the two swapchain
images to keep their writable surfaces separate. Car placement follows the
shared vehicle transform; the chase camera includes the existing track collision
hook. The car uses the same selected, painted scene as the desktop race.
Track culling uses the same camera basis as GPU projection.

The complete list must fit the checked draw limit. Far distance starts at 250 and can
fall back to 125, 62.5 or 31.25; no list is silently truncated. Nxlink samples
show the selected far distance. `DrawExecutionPlan` counts the combined
table's buffer allocations and the backend uses that count. The retail
`nfsu_race_run_tests` invocation validates the current resource and allocation
counts against the aggregate GPU budget.

Residency advances from the actual car position and velocity each tick.
The recovered permanent set of this event stays loaded for both laps; the
retail `nfsu_race_run_tests` invocation prints its loads, releases and bytes read.
The app verifies that each residency step still names exactly its uploaded
set. An unsupported request outside that set stops with a diagnostic;
it never renders stale geometry while pretending a new section was loaded.

The memory plan includes retained native track texture blocks, texture
preparation overlap, the prepared car, collision course and two frame uniform
slots. The retail `nfsu_race_run_tests` invocation prints the current payload
sizes and GPU bound, and enforces their budgets. The Switch race NRO enforces
its load and renderer budgets. The GPU budget
includes bounded image tiling, tight and padded staging, plus room for the
executor, targets, descriptors and frame slots. The backend checks actual SDK
image layouts and every GPU block allocation. Staging lives through the upload
fence; resources live through their last use. The retail ledger test uploads
and retires the combined table without a leaked allocation. Track diagnostic
collision/path copies are discarded
before loading the race course; parser and raw car inputs die after scene
preparation. The CPU native block copies follow #171's allowed retention
rule and remain until the scene closes.

These are payload plans, not a claim that all C++ allocations use offset
arenas. Scenery metadata, strings, capacity slack, command metadata and
loading scratch use the ordinary allocator. The merged loader services
HOME/exit and samples `mallinfo` at its parsing checkpoints; the race app
uses shared `HeapUsage` to keep load and run observations separate. The
load observation includes the asset check, track/car/course preparation
and initial commands. The after-load sample is taken before the renderer
is created, not just before its first frame.

deko3d allocates its GPU blocks from the same newlib heap. Therefore
MALLOC IN-USE NOW includes GPU BLOCKS. Do not add the two readings. The
`--panel` screen and nxlink `PERF` samples report these heap observations.
The renderer and GPU blocks are created after the after-load sample. At
`e65960b`, the owner's [live photo 4401](https://git.accad.pro/murzintsevav/nfsu-switch/pulls/199#issuecomment-4401)
showed 155528752 - 58887808 = 96640944 bytes of growth; 86659072 was GPU
blocks, leaving 9981872 for other allocations such as readback, command
tables and race state. At the same head, [finish photo 4470](https://git.accad.pro/murzintsevav/nfsu-switch/pulls/199#issuecomment-4470)
showed 155614608 in-use, 85856 more than the live sample. Two samples in
different modes do not prove absence of a leak.

HEAP LOAD/RUN OBS HWM are the largest sampled in-use values, lower bounds
on the true live peak. ARENA NOW/OBS HWM measure allocator extent, not live
bytes. The load HWM is an absolute in-use reading. Its delta is
`load_peak - before_load` (clamped at zero), and LOAD HEAP OVER is
`max(0, delta - 50331648)`. The absolute HWM threshold is therefore the
before-load reading plus 50331648 bytes; it is not a larger budget. The
race load delta includes car, track, course, audio, and first-frame preparation.
The renderer opens after the load sample, so its GPU allocations affect the
run HWM but not the load HWM. `nfsu_race_loader_peak_tests` measures the
complete desktop C++ allocation peak through the first frame against the
same 48 MiB ceiling. `nfsu_track_loader_peak_tests` separately measures the
track slice. Configured with `-DNFSU_RETAIL_ROOT`, CTest runs both as
`nfsu_race_loader_peak_retail` and `nfsu_track_loader_peak_retail` (label
`retail`). Console acceptance requires a photographed LOAD/MEMORY page
showing LOAD HEAP OVER 0 at the tested head.

## Performance and owner evidence

`--profile-frame` collects the Phase A timing evidence requested in
[FRAME_BUDGET_RESEARCH.md](FRAME_BUDGET_RESEARCH.md). Use the bundled replay
in direct mode. After FINISHED, the result remains frozen until Plus; D-pad
left/right selects numbered identity, replay, active-frame, CPU-stage, GPU
scene and load/memory pages. Each page repeats its build and mode label and
uses at most eight data rows of 80 ASCII columns. The replay page splits both
hashes into labeled halves. The application cannot know the SHA-256 of its
own NRO, so the coordinator records that hash with the full commit and
toolchain/deko3d version of its build. If the build tag is a full commit SHA,
the identity page prints it. CPU, GPU and memory/EMC clock readings that cannot
be queried are explicitly marked unavailable.

CPU rows give count, mean, p95 bin upper edge and exact maximum. CULL/RECORD
uses the five `RaceFrameProfile` subregions. UPDATE separates validation
from uniform writes. PRESENT separates acquire, fence wait, uniform write,
command recording, finishList and submit/flush; PARENT SUM and OTHER account
for the measured frame without adding nested child rows twice. `mallinfo()`
after present has its own row. A GPU timestamp pair brackets each profiled
scene in a per-slot report. The report is read after that slot's completion
fence, with remaining reports drained after the run. The pair measures a
pipeline span, not GPU utilization. Counter reports flush tiled cache and
the profiling build includes their overhead. The result shows completed,
invalid and dropped queries rather than treating missing data as zero.

Only active driving frames enter the aggregates. Countdown, pause, the first
resumed frame and FINISHED remain excluded; unpause resets the CPU and GPU
segments. The normal direct and panel results remain available without
`--profile-frame`. No acceptance claim follows from a desktop build or from
these counters until the coordinator photographs the Switch result pages.

The first frame, every 120th frame and the first finished frame print `PERF`
samples to stdout/nxlink. Direct-mode samples report CPU frame time against
16.67 ms, simulation, residency/hash/logging, cull/record, update validation
and CPU present time. Present is split into swapchain acquire, slot fence
wait, uniform/command recording and submit. The GPU may work on the previous
frame while the CPU prepares the next. A slot's fence is waited before its
uniform or command memory is overwritten. Direct mode performs no GPU
readback or CPU pixel copy. The added frame slot memory is checked against
the same 256 MiB GPU budget. `PERF HEAP` reports load/run high-water and
arena extent observations, including LOAD HEAP OVER.

The result screen reports the number of measured driving frames, frame-time
mean, p50/p95/p99 and exact maximum, the count and share above the stated
slow-frame threshold from `RaceFrameStats`, the
mean of SIM, RES/HASH/LOG, CULL/RECORD, UPDATE, PRESENT CPU and its ACQUIRE,
FENCE, CMD and SUBMIT components, and maximum CATCH-UP ticks. It excludes
countdown, paused, first resumed and finish frames. Statistics reset on
unpause; the screen states the reset count, so a paused run is identified as
the current uninterrupted segment. Percentiles use the upper edge of 0.25 ms
fixed bins through 100 ms and display `>=100` when the selected bin overflows.
The GPU SCENE page shows its own completed-pair count, first and last game
ticks, inclusive tick span and resume count. Its distribution covers that
window, which may be much shorter than the total replay after an unpause.
The accumulator allocates nothing per frame. Plus during a run shows the same
partial statistics. Panel mode reports its draw, transfer/copy and panel means
in place of direct-present timings.

`--panel` uses the original synchronous readback and CPU framebuffer panel.
Its `PERF PANEL FRAME` and on-screen `Previous PANEL FRAME` include readback
and panel costs. They must not be compared as direct-present frame timings.
All stage measurements are CPU timings, not GPU execution times. The samples
are single frames, not averages; their own nxlink printing follows the frame
measurement. A blocked nxlink stdout connection leaves those lines unavailable
to the coordinator; the result screen is driving-segment timing evidence.
Both modes report the bounded command-cache estimate. The result screen also shows
the last sampled frame summary after rendering stops.

[PR #206 comment 4593](https://git.accad.pro/murzintsevav/nfsu-switch/pulls/206#issuecomment-4593)
records the pre-direct cache run. This branch includes that cache through main;
its NRO still needs a coordinator console run in both modes to establish frame
time and visual correctness.

On 2026-09-27 the owner ran the coordinator's NRO built from `e65960b`.
Its SHA-256 is `45d21ebf744acd2a7dc52926f55ee0658822f6ce1668a7a67035bb56d33f51b3`.
It showed BUILD LOCAL; the staging record ties those photos to the head.
The label propagation above fixes that for subsequent builds.

- At `e65960b`, [PR #199 comment 4401](https://git.accad.pro/murzintsevav/nfsu-switch/pulls/199#issuecomment-4401)
  records the owner's live pad drive with the painted car and track visible and the
  lap timer running. At step 4002: full frame 97.20 ms, SIM 8.46 ms for six
  catch-up ticks, RES/HASH 0.82, CULL/RECORD 52.14, UPLOAD 4.48, DRAW 11.19,
  TRANSFER/COPY 8.04 (GPU 1.11), previous HUD/PRESENT 11.73. Debt was zero;
  draws were 1364 track + 94 car; GPU blocks 86659072 bytes. This is about
  10 FPS, well over the 16.67 ms budget. #55 addresses this measured cost.
- At `e65960b`, [PR #199 comment 4470](https://git.accad.pro/murzintsevav/nfsu-switch/pulls/199#issuecomment-4470)
  records the owner's completed two-lap replay: EQUAL, step 48336, total
  13:26.90 and both hashes matching `nfsu_race_run_tests`. The
  panel directly shows the final lap 6:42.80; lap 1 6:44.10 is implied by
  the total and the app's EQUAL check, not separately read from the photo.
  Its 31.93 ms frame is after finish, when simulation and culling stopped;
  it is not a driving performance measurement. GPU blocks remain 86659072.

These establish live control and cross-architecture replay parity at
`e65960b`; they are not measurements of this direct-present NRO. Preserve
that distinction when adding evidence to #159. A completed live lap has not
been photographed. The new loader/heap panel still needs its own console
photo. No pull request is merged by the worker.

## Performance follow-up (#55)

The race recorder now caches immutable track command templates. The
original path remains available to differential tests; visibility and draw
order are unchanged. Bounded command-cache metadata remains in persistent
accounting. See [SWITCH_PERFORMANCE.md](SWITCH_PERFORMANCE.md) for the
retained baseline and regression thresholds. Prior console photos above
still describe e65960b; the new direct-present build needs a combined
console timing and detailed visual check by the owner and coordinator.

## Tuned race selection (#237)

For the integrated demo, these commands enable the red tuned car, tyre smoke
and sparks, sky, car light glows, paint shading, wet road reflections, and the
ground shadow. The shadow is part of the race scene and has no CLI toggle.

```text
nxlink -s build-switch/switch/nfsu_switch_race.nro -- sdmc:/nfsu --live --tuned --particles=on --sky on --glows --car-shading on --wet-road-reflections on
nxlink -s build-switch/switch/nfsu_switch_race.nro -- sdmc:/nfsu --replay --profile-frame --tuned --particles=on --sky on --glows --car-shading on --wet-road-reflections on
```

Append `--tuned` to either race executable to use the viewer's red 240SX,
KIT01 bumpers and skirts, BBS_STYLE01_15_23 wheels and TRIBAL5 vinyl.
Desktop example: `nfsu_race --root X:/Games/NFSU --live --tuned` (see
`--help` for replay and frame output). Switch paired replay commands:

```text
nxlink -s nfsu_switch_race.nro -- sdmc:/nfsu --replay --profile-frame
nxlink -s nfsu_switch_race.nro -- sdmc:/nfsu --replay --profile-frame --tuned
```

Keep the first-lap files above and add these files from the game's own
installation at the same relative paths beneath `sdmc:/nfsu`:

```text
Cars/WHEELS/GEOMETRY.BIN
Cars/WHEELS/TEXTURES.BIN
Cars/240SX/VINYLS.BIN
```

Both race loaders name every unread car input and explain where to copy it.
The selection is visual only: the vehicle, input mapping, contact solver,
fixed time step, residency and replay hashes do not receive the flag.
The normal invocation continues to select the stock car. Profile pages
identify STOCK or TUNED so paired photographs cannot silently swap cars.

The race calls `tuned_240sx_request` and `tuned_240sx_skin` through the same
part resolution and skin preparation as the viewer. Per-car wheel/brake
placement and the shared animated transform handle either selection. The
race refuses tuned car commands with an unbound texture; the CPU frame path
also requires zero fallback triangles. The existing draw and memory limits
remain in force.

Tuned race loading releases parsed raw geometry before reading the vinyl
layer for composition. The common geometry parser validates every wheel
mesh but retains decoded payload only for the already-selected wheel hashes;
all directory identities and offsets remain available to its validation.
This is a retention policy, not a second decoder or part resolver. Stock
loading and viewer preparation retain their existing ownership behavior.

With `NFSU_RETAIL_ROOT` set, CTest runs `nfsu_tuned_race_replay_retail`,
`nfsu_tuned_race_draws_retail` and `nfsu_tuned_race_loader_retail`. Each uses a
fresh output directory and compares complete before/after retail manifests.
`tools/race_replay_check.py --tuned --check-driver` pins the frame set with a
reason for each view and checks every replay step, result, regenerated input
and clean trajectory. `nfsu_race_run_tests ... --full-draws --tuned` compares
every cached draw against the reference on every tick, checks animated parts
and reports stock/tuned draw costs. `nfsu_race_loader_peak_tests ... --tuned`
checks all live allocations through audio and the first frame against the
same load ceiling. The corresponding commands without `--tuned` retain the
stock replay and frame pins.

Desktop tests do not establish Switch frame time. Console acceptance needs
a photograph of the tuned car racing and paired GPU SCENE replay pages for
stock and tuned at the same build, mode and uninterrupted game-tick window.
The target remains 60 fps; there is no alternate simulation rate or 30 fps
acceptance mode.

## Integrated live steering default

Ordinary menu free driving and standalone `--live` select `recovered1` unless
an explicit `--steering` override is supplied. The startup diagnostic prints
the selected path. Explicit `--replay` retains the historical `baseline` path
for its recorded simulation pins; it does not qualify current live handling.
Console acceptance must exercise the ordinary menu entry with the integrated
tyres, including braking, rear slip, reset and return/reentry. No original
live steering predicate or complete wheel-coupling fidelity is inferred from
this port default policy.

The ordinary live/menu profile also enables glows, car shading and the existing
wet-road reflection pass. On direct runs, `--glows=off`, `--car-shading off`
and `--wet-road-reflections off` keep diagnostic overrides available. Bare
`--glows` remains compatible. Replay defaults retain their prior effect
selection for regression pins. The desktop race `--live` path follows the
same live defaults; the desktop car viewer is a separate inspection tool.
These effects retain their documented approximations, including the static
car environment approximation; no dynamic environment-cube completion is
claimed.
