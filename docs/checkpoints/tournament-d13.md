# Tournament heat results and final ranking

CHECKPOINT
role: worker
agent: Codex, tournament-d13
updated_utc: 2026-12-13T12:27:21.103368+00:00
assignment: owner follow-up on local #342. Check PC tournament results in
  Ghidra and fix missing heat times and points in Underground tournaments.
phase: awaiting-evidence
branch: codex/split-fx-d12 (local only)
head: 6b03507a4e93e2cd7994905d9f24c2f435b88ecd
base: 53e55304e0b44b90ba2c73297aa35c7663880d04
worktree: split-fx-d12/nfsu-switch
saved: local source commit 6b03507. Logs and witness in out/342-tournament-d13.
  Owner delivery X:/Games/nfs/updates/342/tournament-d13/NFSU_switch.nro
  SHA256 52760a78811842133cb96ea382610c53bac52bdf3e4ce1c7ffc5ece9da8b3c05
  tournament.png shows the host results UI with example values. finish.csv
  records forced finishes on real career tracks, not full driven races.
decisions: PC 1.4 USA 497C50 and 49BA10 share the 735ED4 subpage state.
  499AA0 shows the heat. 49AB60 pairs the earned and cumulative points
  with the same finish places. 49AF90 switches to score order only if
  5A2C00 finds no later round. This is independent of Next Race eligibility.
  Back from style or rewards restores the last available subpage.
  Previously the tournament binder erased times and changed the ordering
  of every view. Keep the ordinary heat intact, store final fields separately.
  The scoring schedule, tournament progression and saved data are unchanged.
verified: focused checks on 6b03507.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j 1 --target nfsu_career_races_tests nfsu_frontend_tests
  cmake --build build-release -j 2 --target nfsu_career_races_tests nfsu_frontend_tests
  ctest --test-dir <dir> --output-on-failure -R "^nfsu_(frontend_tests|frontend_retail|career_tournament_native_retail|career_finish_backing_retail|career_critical_flow_retail)$"
  Both 7/7 passed including retail integrity checks. Logs default.log and release2.log.
  Rebuilt nfsu_career_tests in each configuration for additional worker checks:
  cmake --build <dir> -j 1 --target nfsu_career_tests
  ctest --test-dir <dir> --output-on-failure -R "^nfsu_(career_retail)$"
  3/3 each including integrity checks. See release-score.log and default-score.log.
  python -B out/342-tournament-d13/results-original.py
  PC x86 handler and vtable condition executed in Unicorn, renderer calls
  observed at entry. Offline, idle animation and layout helpers stubbed.
  Checked 220 inputs across 36 round configurations plus a non-tournament control.
  python -B out/342-tournament-d13/all-rounds.py
  All 38 forced finishes in 12 tournaments passed with Release, Civic,
  difficulty 1, scene and start scene checks. Earlier results are synthetic.
  python -B out/342-tournament-d13/animated-check.py
  Init, all views and both Back transitions rendered on the host.
  Return views pixel-identical. The screenshot uses example data.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=tournament-d13
  ninja -C out/sdk -j 1 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests)$"
  6/6 SDK tests passed. NRO0 header, build tag, delivery bytes checked.
  Git Bash path, content, mode and message scans clean.
  Visible reviewer 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 via Codex App
  send_message_to_thread and wait_threads. REVIEW_PASSED diff-first at 6b03507.
  Reviewer independently ran all 38 forced finishes, the 220 inputs, 24
  finishing orders, 192 standings (89 ties), and image checks. A stale
  extra career binary was excluded from review evidence.
remaining: physical Switch acceptance and full repository gates before publication.
next: confirm the intermediate and last heat UI on Switch. Reconcile Gitea
  issue and branch before a private handoff when the service is available.
blockers: private Gitea TLS error 35. No PR. No full suite or hardware run.
ownership: worker, local delivery for the owner
