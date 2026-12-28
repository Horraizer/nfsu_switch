# Magazine delivery and additional NG+ rewards

CHECKPOINT
role: worker
agent: Codex, magazines-d13
updated_utc: 2026-12-13T07:58:25.400126+00:00
assignment: owner follow-up on local #342. Inspect PC magazine menus in
  Ghidra and fix omissions. Check new unique choices in NG+ and all TJ trials.
phase: awaiting-evidence
branch: codex/split-fx-d12 (local only)
head: 7a94ac741a7ea2d721afe59736f6f49e449cad3e
base: b9bb40414199d214fb38404a01dde8cd52b5379b
worktree: split-fx-d12/nfsu-switch
saved: local commits 936c89f and 7a94ac7. Build and test evidence in
  out/342-magazine-d13. Owner delivery X:/Games/nfs/updates/342/magazines-d13
  NFSU_switch.nro SHA256 fb849c77cfc45d76f46f14fddd572eac364b13b0de1a7da61bc0caa7d1c0e922
verified: 7a94ac7 on 2026-12-13. Focused tests only.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  For each of build and build-release:
  cmake --build <dir> -j 1 --target nfsu_career_races_tests nfsu_career_magazine_menu_tests nfsu_career_tests
  ctest --test-dir <dir> --output-on-failure -R "^nfsu_(career_retail|career_magazine_.*|career_unique_reward_native_retail|frontend_magazine_camera_native_retail|career_unique_ui_retail|career_info_retail)$"
  14/14 passed in each. See default3.log and release3.log. The independent
  x86 witnesses use the hashed PC 1.4 USA executable and game data.
  Release nfsu_career_races_tests <retail> <event> 0, CIVIC, scene check,
  start scene check and finish sweep on all three difficulties for every
  TJ and Samantha time trial. 21/21 launch, countdown, clock and forced
  crossing checks passed, see Trials.csv and Evidence.zip. No full driving.
  Release nfsu_career_tests <retail> --reward-rims-motion passed.
  Release nfsu_career_magazine_menu_tests <retail> out/342-magazine-d13/after3 passed.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=magazines-d13
  ninja -C out/sdk -j 1 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests)$"
  6/6 passed. See sdk3-tests.log. Bash ASCII/path/mode checks clean.
  Earlier 936c89f, ui-release.log, 11/11 additional checks passed, including
  critical career flow, trading, live garage and fixed-selector comparison.
  Visible reviewer 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 via Codex App
  send_message_to_thread and wait_threads. R1 F1 confirmed incompatible rims.
  R2 REVIEW_PASSED at 7a94ac7. Retail wheel, vinyl and spoiler checks,
  career, NG+, magazine and forced TJ checks passed independently.
decisions: 513C90 closes a single photo directly, batch and album keep their
  respective lists. PC 4ACD20, 4AA10B, 51B8D0 and 51BA00 drive offline
  record covers. NG+ keeps the unlock history separate from actual part
  ownership. One new eligible choice per victory. No retrospective awards.
  PC 4C7790 and 4C7750 limit compatible parts and Samantha vinyls.
remaining: on-device acceptance, full repository gates and Gitea handoff.
next: compare single, batch and album on Switch with the host evidence.
  When Gitea is reachable, reconcile the issue and branch before publication.
blockers: private Gitea TLS error 35. No PR. The public mirror is not the
  issue tracker. No full suite or physical Switch coverage claimed.
ownership: worker, local release for the owner
