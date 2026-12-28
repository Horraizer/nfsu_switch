# Track signs, drift marks, Underground finish and BMW

CHECKPOINT
role: worker
agent: Codex, 342-track-d15
updated_utc: 2026-12-15T10:21:55Z
assignment: #342 owner follow-up. Track audit, career finish, optional NG+ BMW,
repeat NG+ and tuning feasibility. Local Switch package requested now.
phase: awaiting-evidence
branch: codex/split-fx-d12
head: 4f1483ae587af5b66faea4b6d23788d15bc2174d
base: e4c6921af5c859648d8b55c35cc90a6cad76496d
worktree: split-fx-d12/nfsu-switch under local Codex worktrees root
saved: local only. D = out/342-track-d15. P = X:/Games/nfs/updates/342/track-d15.
verified: P/NFSU_switch.nro matches the only file in P/SD-root.zip.
P/evidence/index.html links the audit tables, visual check and old/new traces.
Review: visible independent chat 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030.
Wake: mcp__codex_app__wait_threads. F1 through F6 corrected and reviewed.
REVIEW_PASSED in turn 01a27932-be35-7e20-93f5-539c3503a416 on the code head.
decisions: PC 41F8DE/589BA0/5894E0/589DA0 use sets of wheel ribbons.
Keep visible ribbons when replacing sets. PC 4EAD89/4EAEA2 supplies the
completion message. Use Trade In only, not a new button. Preserve parked
ride, cash, old magazine identities and packless fallback. M3 is fixed.
remaining: Switch runtime check, existing full gate failures, board sync.
next: launch P/NFSU_switch.nro on the owner's Switch with the optional pack,
confirm Trade In both ways and repeat drift on the same visible surface.
blockers: Gitea issue 342 TLS SEC_E_ILLEGAL_MESSAGE. No board handoff or
public release. No hardware run claimed.
ownership: local owner assignment

## Verification record

At the interim implementation, both configured against the PC retail tree:
cmake -S . -B build -G Ninja "-DNFSU_RETAIL_ROOT=$retail"
cmake --build build -j 3
ctest --test-dir build --output-on-failure -j 4
97% tests passed, 12 tests failed out of 426
cmake -S . -B build-release -G Ninja "-DNFSU_RETAIL_ROOT=$retail" -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j 3
ctest --test-dir build-release --output-on-failure -j 3
97% tests passed, 12 tests failed out of 429
D/{default,release}-tests.log match the failure names in
out/342-kurt-d15/v3-{default,release}-tests.log. No retail skips.

At 4f1483a, for B in build and build-release:
cmake --build $B -j 2
ctest --test-dir $B --output-on-failure -j 2 -R "^nfsu_(career_retail|bonus_cars_retail|race_skid_retail|race_skid_tests|world_motion_retail|world_motion_tests)$"
100% tests passed, 0 tests failed out of 8
See D/{default,release}-focused.log and D/preview.log with optional files.
cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=track-d15
ninja -C out/sdk -j 2 nfsu_switch_race_nro
ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests|race_particle_flat_source_tests)$"
100% tests passed out of 6
See D/sdk-final-tests.log. Package digest in P/evidence/index.html.

## Scope of measurements

Compared PC direction fixtures and prepared mesh, flags and transforms,
including Eddie (internal 112, 1108R) and TJ (111, 1007R). Shared city
chevrons and separate turn boards are expected. Section preloads are not
visibility evidence. D/tracks.csv, D/env.csv, D/world.csv and D/scene.log
are local probe outputs. Particle geometry near each emitter and texture
animation bindings do not certify every effect in motion or every sound.
Investigate ambient train, trolley and waterfall audio separately.
M3 material survey is in P/evidence/m3-materials.csv. No tuning UI enabled.
