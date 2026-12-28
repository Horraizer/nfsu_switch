# Flight camera admission and wheel phase

CHECKPOINT
role: worker
agent: Codex, flight-camera-d13
updated_utc: 2026-12-12T21:24:30.183285+00:00
assignment: owner follow-up on #342, verify jump camera admission with Ghidra
phase: awaiting-evidence
branch: codex/split-fx-d12
head: 348909f4db44d33118bfb80867ec33600d46a434
base: 7f8638ae3c03e537b37eab9a11b6815d55680c2e
worktree: split-fx-d12/nfsu-switch
saved: local commits 78f16b1, 15f7861, 1d3fa8f and 348909f.
  X:/Games/nfs/updates/342/flight-camera-d13/NFSU_switch.nro
  SHA256 8fb5059bdd6689a4849647074a00a6efb9b383a229022a79ff62f590ae0923ff
  Flight-camera.md and Evidence.zip next to the NRO contain the timing
  comparison, sample phases and test output. Scratch out/342-camera-d12.
verified: at 348909f on 2026-12-13, focused gates only.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake --build build -j 1 --target nfsu_crash_camera_tests
    nfsu_race_route_tests nfsu_race_timing_tests nfsu_vehicle_track_tests
    nfsu_vehicle_tests nfsu_race_session_tests nfsu_race_hud_tests
  ctest --test-dir build --output-on-failure -R <camera/route/timing/session/HUD>
  5/5 passed. See check-default.log.
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build build-release -j 1 --target nfsu_crash_camera_tests
    nfsu_race_route_tests nfsu_race_timing_tests nfsu_race_session_tests
    nfsu_race_hud_tests nfsu_race_finish_hud_tests nfsu_drag_finish_retail_tests
    nfsu_lan_probe nfsu_lan_camera_retail_tests nfsu_start_crowd_check
  ctest --test-dir build-release --output-on-failure -R <camera/route/session/HUD/retail>
  12/12 passed including retail fixtures. See check-release.log.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=flight-camera-d13
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R <NRO/shaders/graphics>
  6/6 passed. See final-sdk-tests.log.
  Python 3.12 native.py, phase.py with PC speed.exe read-only passed.
  The admission probe supplies successful prediction and road queries.
  Release flight-probe-delivery and flight-probe-hz used a comparable
  control tape for First Dibs leg 2, not identical controls to the PC clip.
  Both host configurations had the same two vehicle and twelve vehicle
  track failures. Outputs matched rebuilt base sources byte for byte.
  No test pins changed. No full suite or on-device result claimed.
  Independent visible reviewer 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030,
  Codex App send_message_to_thread and wait_threads. R1 found direction
  calculated before the final contact pass. R2 caught the nested count.
  R3 REVIEW_PASSED for code at 348909f. Validation blockers remain.
decisions: PC 426D23 reads the prior view. 430730 publishes after world
  contacts. 587170 and 46AA40 integrate phase from the incoming speed.
  Keep original thresholds and the eight-frame check. Do not offset
  the trigger to match a different pass. See docs/CRASH_CAMERA.md.
remaining: exact owner symptom, identical PC input/wheel history and hardware.
next: when available, compare the same jump on Switch against recorded PC
  conditions including wheel phase, angle, speed, support and sample frame.
blockers: Gitea issue 342 unreachable via curl (35) TLS. No push or PR to
  the public mirror. Full gates and pre-existing vehicle failures outstanding.
ownership: worker, local build delivered for owner evaluation
