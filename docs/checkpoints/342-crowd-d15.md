# Grid crowd playback and Kurt on #1 Racer

CHECKPOINT
role: worker
agent: Codex, 342-crowd-d15
updated_utc: 2026-12-15T08:39:21Z
assignment: #342 local owner follow-up on grid gestures and Kurt's comeback
phase: awaiting-evidence
branch: codex/split-fx-d12
head: b4ae40d27ae600f86d7889928b2eae313fe1c118
base: 7d70c5e6cfe6a898278e5bfd9ea175f1f7d3dbc0
worktree: split-fx-d12/nfsu-switch under local Codex worktrees root
saved: local only. D = out/342-crowd-d15, E = X:/Games/nfs/updates/342/crowd-d15
  E/NFSU_switch.nro, E/SD-root.zip and E/evidence/index.html.
  NRO SHA256 3908c1bb42efef298528373673faafd4a5d6db7a30cbd56566ccdef104e408ee
  ZIP SHA256 b6ea3a37814aefaab054a53a9bc2d286853be4199353b117aedcec2626ac7a5c
verified: PC 1.4 USA speed.exe SHA256
  c0fad450912952f53809a54690d235aa8b4e25b9f46650693c7cbee1b4c074b7.
  Ghidra 12.1.4 via D/gh.py, D/gh-fork.py. 57B810/57BB10 and
  57B880/57BCF0 reach 578060, 579750. The compound animation path
  multiplies actor+94 by 0.5 at 5799AE for spectators and starters.
  Unicorn 579878..5799BF and 47B290 with skeleton/animation binding
  stubbed, on the common actor records across 31 TRACKB files.
  D/original.csv. The authored 2.0 gestures in 2305/2307 now advance
  30 keys/s instead of 60. Authored variation remains. No AI edits.
  cmake --build build-release --target nfsu_start_crowd_check -j 2
  build-release/nfsu_start_crowd_check.exe <retail>
  New pose assertion in 2338 failed on spectator stream 1 before
  src/start_crowd.cpp changed, then passed with the same inputs.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=crowd-d15
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R '^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests|race_particle_flat_source_tests)$'
  NRO validator hit timeout during concurrent runs. Repeat passed 6/6.
  D/sdk-repeat.log, NRO tag, matching RomFS against kurt-d15, ZIP member
  and both playable NRO copies checked. No device run of the new crowd.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake --build build -j 3
  ctest --test-dir build --output-on-failure -j 5
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build build-release -j 3
  ctest --test-dir build-release --output-on-failure -j 4
  Both configures and builds passed. D/{default,release}-tests.log.
  Default 411/426, Release 414/429 on initial concurrent pass. No skips.
  ctest --test-dir build --output-on-failure -R '^(nfsu_intro_player_tests|nfsu_vinyl_garage_retail|nfsu_career_fixed_native_retail)$' -j 2
  ctest --test-dir build-release --output-on-failure -R '^nfsu_(career_garage_live_retail|career_fixed_native_retail|engine_raw_gain_native_retail)$' -j 2
  D/{default,release}-repeat.log: both passed 5/5 including fixtures.
  After repeating the three extra timeouts per build, the same twelve
  failures as out/342-kurt-d15/v3-{default,release}-tests.log remain:
  73 76 78 98 107 119 209 241 250 292 298 301. No new FAIL messages.
  Independent local review via send_message_to_thread and wait_threads:
  01a26ac2-ae03-74d3-beb3-cbd4ae3d0030, turn 01a278bf-79ac-7eb2-953a-fffb0c74254f.
  REVIEW_PASSED, diff-first yes on b4ae40d. Nine native actor rates
  and default/Release crowd checks. Limited local scope, no merge approval.
decisions: no balancing changes. At b4ae40d the 12 completed host races
  are D/run-*-122-pro.csv and .txt only. Event 107, reverse 1007, Hard,
  original traffic and Kurt RX-7, Skyline with all eleven levels 3.
  Autonomous controller, no synchronized owner replay. First crossing
  of equal progress vs actual finish stamps. E/evidence/runs.csv and
  E/evidence/index.html. D/report.py regenerates the report.
  D/pc-fork.py executes 462840 -> 435CA0 for actor 100. The optional
  event at 0 s is rejected before any RNG. The mandatory event at 2.79 s
  is taken. At 12 s the optional decision enters the ordinary policy.
  D/fork-325 and fork-194 logs show that pair on lap one and the
  later policy decisions. Measured path difference in 325, lap one,
  10% to 45%: about 74.5 m. No pair contact in that interval. In 194,
  a traffic impact at 18.14025 s also costs time.
  D/nxWitness.py: all 925 refreshes in 194, 325, 573 matched x86
  44BD10/44C010 on both multipliers for supplied port snapshots.
  462B30 relaxes NOS use after 75% of the last lap. D/isolate.cpp
  and D/isolate.py are scratch only. In 194 blocking just the final
  new NOS request changes the deficit at the line from 0.13 to 0.06 s.
  The last half lap had recovered 3.06 s with normal rules. No special
  final boost is required. Different driving, traffic or routing can
  change the winner. The owner's 0.06 s loss is not the test finish.
remaining: no new hardware check of grid playback. Baseline failures persist.
next: on the next device check watch 2305/2307 and 2338 at the grid.
blockers: Gitea TLS SEC_E_ILLEGAL_MESSAGE. Only public origin configured.
  No public push, PR or merge. Full gates not green.
ownership: local owner test delivery
