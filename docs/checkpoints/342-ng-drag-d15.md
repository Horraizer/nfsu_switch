# NG+ grid and M3 spoilers

CHECKPOINT
role: worker
agent: Codex, 342-ng-drag-d15
updated_utc: 2026-12-15T17:52:52Z
assignment: #342 owner follow-up. Check early NG+ drag tuning and reduce the
BMW list to the factory wing and Underground choices. Include the BMW
trade badge and the private transfer archive for the second Switch.
phase: blocked
branch: codex/split-fx-d12
head: 49a1a479455cdc9dd96939e32cc30a52831ec9dd
base: 59e8ca94868e0ed1f46c41dcc89342c6f0574af6
worktree: split-fx-d12/nfsu-switch under the local Codex worktrees root
saved: local only. D = out/342-ng-drag-d15.
verified: NG+ setup and live pedals, BMW garage, trade and saved bodies.
decisions: owner chose full rival throttle only on Hard NG+ Drag.
remaining: local delivery complete. Board handoff and full green gates blocked.
next: when the private board returns, inspect #342 and existing PR state
before any handoff. Keep private game content and the ZIP off the board.
ownership: worker, local delivery saved. No merge requested.
blockers: Gitea TLS (SEC_E_ILLEGAL_MESSAGE). Public origin is not the
assigned board. No public publication or merge. CTest baseline below.

## Independent review

The existing visible review chat, 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030,
was monitored with read_thread until each turn completed.
- 01a27abc-24b0-77c1-b66a-b91c04eb5624, diff-first at c3a4221, F1.
  The original single-file kit lost hood and bumpers with no garage file.
- 01a27ac2-bd46-73d0-933a-f6f39d31a113, diff-first at 49a1a47,
  REVIEW_PASSED. Rechecked old kits with and without the garage, trade,
  save migration, difficulty isolation and live NG+ drag controls.
  Full host gates, SDK and hardware are worker evidence below.

## Scope and compatibility

The garage reads the installed bank with the original v17 IDs. Old MW
selections in saves and magazine covers migrate to the factory wing, keeping
the low body bits. Out-of-range IDs stay invalid. The older standalone file
is a combined mesh. Without a garage bank it remains intact with its fixed
wing and no interactive choices. With the bank it uses the factory shell
and the same bumper and hood choices. The badge is drawn locally in the
career atlas when the optional BMW is installed. No new commercial assets.

The original event throttle selector is independent of difficulty in career.
The early opponents already got the top ordinary packages via the adaptive
setup. The optional BMW has its own handling, including a different engine.
An all-max Golf still has a lower rating. The NG+ exception lifts only the
ceiling in RaceRun, after validating the original row. It never commands a
pedal value. No vehicle, AI catch-up, event, nitrous or shift tables edited.
The mode comes from the carried unlock history, independent of car or lap.

## Local evidence

D is scratch under the worker tree. A = out/342-m3-garage-d15/root is a
read-only optional installation for the probes. The ordinary PC retail root
for CTest remains unchanged. Local package at X:/Games/nfs/updates/342/ng-drag-d15.
NFSU_switch.nro and SD-root.zip contain the same uninstrumented game.
SD path: switch/nfsu-switch/NFSU_switch.nro. Retain the owner's prior addons.

- D/stage.cpp: original build failed item count. D/trade.cpp: old icon was
  BROWSER_TRADE_IN. Generated the legacy fixture with the old save writer
  (D/old/migration). The new build reads both migrated bodies correctly,
  saves and reloads. D/stage.log and D/matrix.log passed all garage entries
  and physical model combinations. D/legacy-check-test.log and
  D/standalone-test.log verify the old kit with and without a garage.
- D/net1.log: nxlink -a 192.0.2.1 -r 1 -s D/check-bmw.nro
  M3_PROBE trade PASS and M3_PROBE PASS 27 choices at c3a4221.
  A synthetic in-memory NG+ profile used the installed library format.
  The harness advanced the real garage menu, rendered each bank and quit.
- D/net-drag1.log: nxlink -a 192.0.2.1 -r 1 -s D/check-drag.nro
  NG_PROBE PASS at 49a1a47. Both probes used a private RomFS addon mirror.
  No owner saves changed. nxlink printed socket error 0x0 after exiting.
  The second diagnostic reused Hard M3 grids and varied the run flag and
  difficulty to isolate post-GO throttle on events 4 and 9, round 1.
  The non-NG+ row is a control on the same grid, not a normal career BMW.
- D/actual-*.log and D/result-*.log: PC host running the port. The controller
  script shifts from engine and road speed, uses nitrous, and stays in its
  lane. Use traffic runs for setup and start comparisons only: crashes end
  some samples. D/actual-4-0-0.log and D/result-4-0-2.log are clean
  matched finishes. D/actual-4-0-1.log was a temporary full-cap comparison.
  At 49a1a47 on the host the nearest rival was 27.24 m from the M3 at
  finish vs 78.13 m at the original cap (3D positions, one seed).
  D/modes.csv and D/modes.log cover every supported campaign round on all
  difficulties in original and NG+ modes. D/pedals.log tests live controls.
  The previous four Hard event 20 traces match after dropping the extra
  runtime-cap diagnostic line. No numerical results are used as tuning inputs.

## Validation

With the devkitPro shell:
cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=ng-drag-d15
ninja -C out/sdk -j 2 nfsu_switch_race_nro
ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests|race_particle_flat_source_tests)$"
100% tests passed out of 6
D/sdk-hard-*.log. SHA256 of the uninstrumented build:
8F112C9D7B299FF1E29BECC3007414257FC14C10D54D4A9579D4972432539D73

## Host checks

At 49a1a47, with $retail from the configured retail installation.
Both configure and build commands exited 0. The full CTest commands
exited 8. D/default-final-*.log and D/release-final-*.log.
cmake -S . -B build -G Ninja "-DNFSU_RETAIL_ROOT=$retail"
cmake --build build -j 3
ctest --test-dir build --output-on-failure -j 5
97% tests passed, 12 tests failed out of 426
cmake -S . -B build-release -G Ninja "-DNFSU_RETAIL_ROOT=$retail" -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j 3
ctest --test-dir build-release --output-on-failure -j 4
97% tests passed, 12 tests failed out of 429

No skipped tests. The failure lists in both builds, and also the earlier
D/{default,release}-full-tests.log, matched the corresponding baseline
out/342-m3-kit-d15/{default,release}-v4-tests.log by test name.
The full gate remains red. No test was suppressed or repinned.
The following checks used A with the add-on from the actual workspace
path. Both default and Release, exit 0 each, D/final-build-*.log:
nfsu_career_tests.exe A
nfsu_career_tests.exe A --bonus-cars
nfsu_drag_steering_retail_tests.exe A 9 0

## Personal second Switch archive

The owner added a single ZIP for a second device. Kept this private.
E:/Games/NFSU-Switch-Transfer/NFSU-Switch-Full-20261215.zip
SHA256 2a060d33162f330858a7dfb908310c1de83a963c4ca6ffcf3fd8570e598910a2

At 49a1a47 the local transfer archive contained 450 entries, no profiles,
save data or overclock settings. Its SD-root contains nfsu and switch.
The previous forwarder NSP is a separate top-level entry. The path to the
NRO is unchanged. All three PFS0 members match their content IDs. Only
install the forwarder if it is missing. There is no install on device two
in this assignment. Owner-supplied local data only. No public upload.

D/pack.py ran under Python 3.12 from the owner's actual workspace with the
retail root argument. Inputs were checked against the original transfer
kit, retail files, prior local music fix, addon files and NRO. Used the
stock movies, HD artwork, optional V3 model, audio and garage bank. No
legacy preassembled body. D/pack.log reports full extraction and SHA256
agreement. Reopened the delivered copy, checked ASCII paths and every
entry again against the extracted data. The earlier 7z and SD-root stayed
unchanged. The automatic command policy denied cleanup of the two local
scratch duplicates D/pack-stage.zip and D/check-pack, including separate
file removal by verified archive name. Both remain outside Git.

At 49a1a47, with G = D/check-pack/SD-root/nfsu, build-release executables
from the owner's workspace. D/pack-*.log:
nfsu_probe.exe asset-check G --set event-1: exit 0
nfsu_frontend_tests.exe G: exit 0
nfsu_frontend_music_transition_tests.exe G: exit 0
nfsu_career_tests.exe G: exit 0
nfsu_career_tests.exe G --bonus-cars: exit 0
PASS BMW M3 GTR garage, Quick Race grid and live frame
nfsu_drag_steering_retail_tests.exe G 9 0: exit 0
nfsu_race_audio_tests.exe G: failed the unmodified retail bank pin
race audio tests: all retail music segments indexed by bank boundaries

This last assertion includes the original PC codec and frequency for
song 16. The owner's existing replacement uses EA XA v2 at 24000 Hz,
not v1 at 44100 Hz. The ABK and all AST bytes outside the Ride slot
are identical to PC retail. No product tests or pins changed for the kit.
Used D/probe.py music and D/probe.py stream against the Release libraries.
D/music.exe G and D/music.exe $retail both printed:
PASS 27 segment boundaries, full 19 race + 7 menu PCM
Decoded frame counts and checksums matched outside Ride. D/stream.exe G
ran Snapshot, Ride and Supermoves through AstStreamer to completion at
48000 Hz stereo. The output frame count matched the full duration.
PASS full playlist transition
Logs: D/music-pack.log, D/music-original.log, D/stream.log.
