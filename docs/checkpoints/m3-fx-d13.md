# Local M3 GTR side exhaust and grid sound

CHECKPOINT
role: worker
agent: Codex, m3-fx-d13
updated_utc: 2026-12-13T14:55:14.7857592Z
assignment: owner follow-up to local #342 on the M3 GTR in Quick Race.
  Aim nitrous flames to the side, use MW exhaust audio, check grid sound.
phase: awaiting-evidence
branch: codex/split-fx-d12 (local only)
head: a7a84b63d1a16ddd6bfad27d2d67b737a5e8b045
base: 8cac108a48356fdf1298a98578dc81685f547149
worktree: split-fx-d12/nfsu-switch
saved: 61e0a7f (runtime) and a7a84b6 (test lifetime).
  No retail content in the commits. X:/Games/nfs/updates/342/m3-d13
  contains the updated NFSU_switch.nro, extracted SD-root and SD-root.zip.
  The existing two optional add-on files still match their original hashes.
  NRO SHA256 7106b80c6e7ccf8191851848430d7d268b70cd0a6eb70cb202c1740beecf0283
  ZIP SHA256 511c2f2288395db6393cca03b3c3177a59fb1ca1a972908978b11bad49a7403e
  M3GTR-before.wav and M3GTR.wav are host renders, isolated motor bus.
decisions: keep the original particle budget and effect timing. Rotate the
  emitter and birth box with each converted BMW outlet. Stock UG placements
  keep the original basis. Do not duplicate the matching SPU engine clips.
  MW bmwm3gtre46 uses the tvr_cerb profile. CAR_66_ENG_MB_EE provides the
  fuel-cut loop, SWTN_CAR_66_MB provides CAR_SWTN shifts and CAR_Sputter.
  Release levels use the original table. Event triggering and the mix are
  UG adaptations. No claim of exact reproduction of the MW audio engine.
  Keep UG shifts and backfire available when the MW bank does not validate.
  The owner's BMW videos show driving after GO. The grid is a reproduction.
verified: local scratch F=out/342-m3-fx-d13 D=out/342-m3-d13.
  At a7a84b6 (both host configs):
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build <dir> -j 2 --target all
  Both built, see D/fx-stops-*.log.
  ctest --test-dir <dir> --output-on-failure -R "^nfsu_(car_shadow_projection_tests|audio_playback_tests|race_audio_tests|race_audio_cue_tests|bonus_cars_retail|race_audio_retail|race_audio_mix_native_retail|human_engine_native_retail|engine_raw_gain_native_retail|race_particles_tests|race_effect_fast_tests|race_effect_source_tests|vehicle_particles_(bursts|owners|cpu_size|pool)_retail|race_effect_audio_native_retail)$"
  Both 19/19 including the manifest fixture. See D/fx-check2-*.log.
  One earlier overlapping invocation lost its before-manifest. Discarded
  and reran the combined selection alone in each build directory.
  <dir>/nfsu_career_tests.exe out/342-m3-d13/data --bonus-cars
  Both passed including the emitters. See D/fx-bonus-build.log and
  D/fx-bonus2-build-release.log.
  <dir>/nfsu_race_audio_tests.exe out/342-m3-d13/data --m3-audio
  <dir>/nfsu_race_audio_tests.exe <retail> --m3-fallback
  Both passed in each configuration. Before a7a84b6 the new default test
  failed in Mixer::render after destroying the skid clips while borrowed.
  The game already stops both owners. The test now finishes both graphs
  and asserts all slots idle. F/fx-gdb.log records the original failure.
  python -B out/342-m3-d13/optional-check.py
  python -B out/342-m3-d13/catalog-check.py
  Passed 11 install variants plus live garage and grid with each file
  corrupted individually. See D/fx-optional.log and D/fx-catalog.log.
  ctest --test-dir <dir> --output-on-failure --stop-on-failure
  Both failed at nfsu_stability_tests, the same coupled angular velocity
  and momentum jump fixture as on the base. See D/gate-fx-*.log.
  At 61e0a7f, unchanged production code at a7a84b6:
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=m3-d13
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests)$"
  Build and 6/6 passed. See F/sdk-*.log. Verified NRO0, tag, CAR_Sputter,
  local copies, zip contents, both WAV payloads and output names.
  F/final.exe out/342-m3-d13/data out/342-m3-fx-d13/final
  Host Quick Race with three rivals on the first circuit. Apply gas at
  step 20, release for steps 68..86 and hold again until driving step 230.
  Hold nitrous from driving step 120 through 172. At 61e0a7f the 483 rows
  in F/final.csv match F/cut-trace.csv apart from the audio peak column.
  Fuel cut active on 79 grid frames. At step 393 both overrun voices play.
  477 births per pipe aligned with each original axis, no PCM clipping.
  F/final.cpp, F/final.log and raw stereo PCM are local only.
  Visible independent reviewer 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030,
  Codex App send_message_to_thread with wait_threads. REVIEW_PASSED
  diff-first at a7a84b6 for both changes. Confirmed both directions,
  cutoff, lift, slots, reset, finish, fallback and unchanged audio for
  Supra, Skyline and Golf. Reviewer scope excludes full CTest and console.
  Git Bash path, content, mode and commit message scans clean.
remaining: physical Switch confirmation and full suite before publication.
next: compare grid revs, right-side nitrous, lift and restart on Switch.
blockers: no physical console run. Full suite blocker above. Private Gitea
  TLS error 35 carried from the base. No private PR or public upload.
ownership: worker, local delivery to owner
