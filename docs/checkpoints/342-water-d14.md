# Native 720p race spray in the playable build

CHECKPOINT
role: worker
agent: Codex, 342-water-d14
updated_utc: 2026-12-14T18:18:30Z
assignment: #342, owner requested a playable NRO using the measured
  native 720p dense spray path after the National Rail test on OLED.
phase: awaiting-evidence
branch: codex/split-fx-d12 (local)
head: 30c288203b7a6d8842fc3143556447aad4b5adf2
base: 49d10248977d758b40c9d6cc1b91fac916434d5e
worktree: split-fx-d12/nfsu-switch under the local Codex worktrees root
saved: X:/Games/nfs/updates/342/water-d14/NFSU_switch.nro and SD-root.zip
  with just switch/nfsu-switch/NFSU_switch.nro. Original name retained.
  SHA256 NRO b95e83ca2db88717e9de80b133f7e87e440b36a71d77a94cd9d681d352f3bb8f
  SHA256 ZIP 3d1ecc6d4090baa362cebd47de277da24ec81f02c3e27db10bd5a1b0e8ef8797
  D = out/342-menu-d14. Native logs under D/checkwater.
decisions: enable span clipping and depth-aware spray on native
  1280x720 as well as 1920x1080. Keep half-width and half-height for
  the dense layer. Scale the area tests. Derive scissors, span viewports
  and resolve size from the target. Keep smoke at 1080p only. Retain
  optional allocation rollback, pause overlay budget, single-view and
  AA checks. The 1080p fallback to native 720p also tries this path.
  No track conditions, density changes or automated inputs in the game.
verified: see 342-sky-d14.md for the previous hardware probe and logs.
  Those runs timed the experiment and did not run the packaged NRO.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=water-d14
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  Built. D/sdk-water.log. Checked NRO header, tag, byte-identical
  RomFS vs sky-d14, no WATER_* probe markers, ZIP readback, SD path
  and SHA256s. Git Bash ASCII and file mode checks passed.
  ctest --test-dir out/sdk --output-on-failure -R '^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests|race_particle_flat_source_tests)$'
  6/6 passed. D/sdk-water-tests.log.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j 2
  cmake --build build-release -j 2
  Both built. Read-only PC 1.4 USA retail tree.
  ctest --test-dir <build or build-release> --output-on-failure -R '^nfsu_(race_particle.*|race_water.*|deko_draw_order_tests|deko_draw_bindings_tests|gpu_upload_tests|shader_manifest_tests|shader_source_guards|race_gpu_scene_tests|render_tests|race_effect_source_tests|.*smoke.*|.*compact_water.*)$'
  18/19 passed in each. Includes bilinear coverage and command limits
  at both 720p and 1080p in nfsu_race_particle_tiles_tests. Failure
  #301 nfsu_race_particle_frame_guards at the CPU smoke frame hash.
  Identical result in both configurations with the nfsu_race executables
  built before this patch. Neither includes the modified headers nor
  compiles the Switch renderer. No expected hashes were changed.
  ctest --test-dir <build or build-release> --output-on-failure --stop-on-failure
  Both stopped at #73 nfsu_stability_tests as before this patch:
  FAIL: original coupled angular velocity AND momentum in declared jump fixture
review: visible thread 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 with wait_threads.
  REVIEW_PASSED, diff-first yes at 30c288203b7a6d8842fc3143556447aad4b5adf2.
  Independent local checks of coverage, command limits and depth
  samples at both sizes, 3200 selection and allocation failure cases,
  particle tiles and shader tests, source and ASCII checks. Nine rebuilt
  shader binaries matched RomFS. No independent full rebuild, whole
  suite, hardware check or driver fault test.
remaining: final hardware playthrough and visual comparison are pending.
next: compare spray edges on the playable build at National Rail, 720p.
  Keep SD game data and user settings unchanged.
blockers: native failures above and private Gitea TLS failure noted in
  prior checkpoint. No public push, merge or publication.
ownership: local owner test delivery
