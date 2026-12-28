# Optional M3 GTR chassis and material states

CHECKPOINT
role: worker
agent: Codex, m3-fit-d13
updated_utc: 2026-12-13T16:44:40.2831736Z
assignment: owner follow-up to local #342. Finish handling, separate glass
  damage, underbody and tail lamp states on the Quick Race M3.
phase: awaiting-evidence
branch: codex/split-fx-d12 (local only)
head: 1c1304216a2f4c7cb3488bd09c02575b3ecf26a8
base: 485e1fe73efb88134068d2288b2832d7d50ccd47
worktree: split-fx-d12/nfsu-switch under the local Codex worktrees root
saved: implementation and this recovery note in the worktree above.
  Host evidence in D = out/342-m3-fit-d13. Owner copies and diagnostics
  in X:/Games/nfs/updates/342/m3-d13. No retail assets in Git.
  NRO SHA256 ba7dcea81422136fb5c043d3dcd887a49cf8ba6afea61871ec8ef188bfdbcad7
  SD-root.zip SHA256 296fcdbdfed777b56ed86f6946a5cf6ac8b6c9b5137edf01bf3a5adeb6c77869
  Model V3 SHA256 e593c05422112341213a4ec95d11453270261516c53a1bdae38400b5a813b79c
  Audio SHA256 e5f297a36bb368ddac11fb2a3f3933459e595c64f09aec0dae5e6c659cde861c
decisions: full bmwm3gtre46 data, UG solver. See include/nfsu/m3_handling.h
  and out/342-m3-d13/mw-physics.txt for MW call sites and source data.
  Convert suspension rates and travel, separate lateral and slip factors,
  average service torque with rear bias, use MW aero split and shift time.
  Preserve the UG contact model, clutch ramps, tyre curves and nitrous.
  BASE_A repeats the triangles of the six individually addressable window
  surfaces. Skip it for V2 and omit it for V3. Derive hit positions from
  each remaining pane. Only V3 supplies MW CARBOTTOM and the second LED map.
  V2 retains UG underside and brake glow. Invalid models hide the bonus.
  No sound pack change. To update an existing V2 install replace both the
  NRO and nfsu/Addons/M3GTR.bin. Install the zip at the SD root.
verified: code at 1c13042. The host toolchain runs in the assigned worktree.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build <dir> -j 2 --target all
  Both configurations built. See D/config-*.log and D/final-*.log.
  ctest --test-dir <dir> --output-on-failure -R "^nfsu_(car_shadow_projection_tests|audio_playback_tests|race_audio_tests|race_audio_cue_tests|bonus_cars_retail|race_audio_retail|race_audio_mix_native_retail|human_engine_native_retail|engine_raw_gain_native_retail|race_particles_tests|race_effect_fast_tests|race_effect_source_tests|vehicle_particles_(bursts|owners|cpu_size|pool)_retail|race_effect_audio_native_retail)$"
  Both 19/19 including the manifest fixture. D/fx-check2-*.log.
  <dir>/nfsu_career_tests.exe <V2 or V3 local data> --bonus-cars
  Both versions passed in both configurations. D/legacy-*.log and D/fx-bonus2-*.log.
  <dir>/nfsu_race_audio_tests.exe D/data --m3-audio
  <dir>/nfsu_race_audio_tests.exe <retail> --m3-fallback
  Both audio modes passed in both configurations.
  ctest --test-dir <dir> --output-on-failure --stop-on-failure
  Both stopped at #73 nfsu_stability_tests with exit 8.
  FAIL: original coupled angular velocity AND momentum in declared jump fixture
  Each completed 73/74 before stopping. See D/gate-*.log and
  out/342-m3-d13/gate-fx-*.log. The same failure predates this diff.
  tests/stability_tests.cpp:137-154 uses stock_240sx_vehicle_spec().
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=m3-d13
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests)$"
  Built, 6/6 passed. D/sdk-build.log and D/sdk-tests.log.
  python -B tools/mw_m3_pack.py <MW> <file> and again with --audio
  Smoke from the owner's original workspace using the worktree script.
  Both files match D/data/Addons byte for byte. NRO0, V3 checksum string,
  tag, lamp state, zip CRC, contents and local copies checked.
  python -B D/optional-check.py and python -B D/catalog-check.py passed.
  D/optional-check.log and D/catalog-check.log include absent, corrupt
  and truncated files, fallback, menus and launching with invalid audio.
  D/perf.cpp, D/curve.cpp and D/brake.cpp use VehicleFlatGround and the
  real VehicleModel without nitrous. Both Skyline acceleration traces
  match the prior owner CSV byte for byte. D/view.cpp checks all six
  contact sectors. Released, braking, intact, shattered and tray PNGs
  are static CPU previews with explicit states, not Switch screenshots.
  Independent visible Codex App chat 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030
  via send_message_to_thread and wait_threads, REVIEW_PASSED diff-first
  at 1c13042. Separate V3/V2/absent runs, geometry, axle parameters, stock
  Supra and Skyline, six damage directions, both command paths and Drift
  with damage disabled. Independent scope excludes SDK, full suite, Switch.
  CRLF inherited on two paths. git -c core.whitespace=cr-at-eol diff --check
  clean. Git Bash path, content, mode and commit message scans clean.
remaining: Switch confirmation. Full test gate required before publication.
next: On a volunteered console check braking, glass and rollover in Quick Race.
blockers: no console run. Full suite blocker above. Gitea TLS error 35
  carried from the base. No public upload or private PR.
ownership: worker, owner delivery local only
