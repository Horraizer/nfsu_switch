# Docked race particles and profiling

CHECKPOINT
role: worker
agent: Codex, race-radio-d9
assignment: issue #342; owner reopened the docked OLED for focused follow-up and five comparison cases.
phase: awaiting-evidence
branch: codex/race-radio-d9, local only
head: e644fe254f21f9ffa98f2a892b520a838d0af604
base: 173e2a15a2fae418fb3fdd5e4a315aa339e3b7c6
worktree: local Codex worktrees/race-radio-d9/nfsu-switch
saved: implementation commit above. No push to the public mirror.
ownership: heavy validation stopped at owner request; independent reviewer chat 01a260cf-6f71-70d1-84d9-4b0c1b57f8b1, coordinated via wait_threads.

## Findings and reproducibility

At the base revision the OLED survey recorded 104 complete cases. They were two starts on each of the 52 course/direction combinations, including selected road approaches. These were not full races. The immutable input is X:/Games/nfs/updates/342/performance-all-d10/capture.log (SHA-256 863c87415f9257dd2b08a8a1a519d75416d8d75380cdb93a6b9b210278e82d4c). The same directory contains the section definitions and per-case figures.

At the base revision, within measured water approaches, all 113 presentation intervals over 30 ms have a GPU timestamp for the same frame and both adjacent frames on each side. Median same-frame GPU duration was 15.72 ms, simulation 1.42 ms and fence wait 24.67 ms. For the 5,252 intervals below 20 ms with the same neighboring-sample requirement, the respective medians were 8.07, 1.24 and 0 ms. 44 samples two frames before a long interval exceeded 16.67 ms, versus 30 on the long frame itself. This describes a relationship with rendering and queueing, not the exclusive cause of each missed refresh or additive components of the frame interval.

The gameplay change keeps the smoke coverage estimate when a billboard cannot be projected. The water cropper skips a quad only when all corners are confidently behind the eye. A near-plane intersection uses the original fallback. Particle count, spawn rules, atlas, cutoffs and in-draw ordering are unchanged. GPU timestamps for a sampled race can now coexist with a frontend overlay such as the song card.

At the work commit, the separate National Rail recorded water mesh and atlas were replayed at 1920x1080 using the old and new production headers and the same compiler flags. The archive had 191 nonempty frames. Both versions selected native spans in 184. The complete serialized (source quad, screen rectangle) lists were identical, SHA-256 ce23e3e8bbe0721870bea8557cd1543194d43732f09e608c55b276d806f8ad4b. Appending one camera-facing square wholly behind the eye to every frame left 0 eligible frames with the old header and 184 with the new. The new list remained byte-identical to the archived control. The appended geometry is synthetic. The measured original sequence did not gain any eligible frames. This is not a console frame-time measurement.

Replay helper: active checkout out/dec10-all1080/issue342-coverage-compare.py, executed from the root project with the ASCII active checkout path as argument. It consumes build/tournament69-d02/upstream-fix/dynamics/build-sewer342/live-quads.bin and live-atlas.bin relative to that root. The permanent desktop regression is nfsu_race_particle_tiles_tests. The earlier extracted smoke coverage comparison is performance-all-d10/smoke-coverage-check.txt.

The earlier checkpoint attributed SHA-256 ffc1d61528c1e4d0b07a42bdd44499bcbcdd3197a3661850ac47220f4f577607 to the rebuilt game. That file was a byte-for-byte copy of the previous release. Building the ELF target and testing the existing NRO did not package the new ELF. The owner drove that older binary in Free Run. The corrected build command is cmake --build out/sdk --target nfsu_switch_race_nro -j1. The fresh ELF and NRO at work commit 106ebfa share build ID a65d8b3fdf71ad24eb5d74a8e213d440f70cbf94. Verified the copied package SHA-256 fd082f2ed207c05c3c14f0b132856d8a214c5f849bb1eaa76d07687050faea8f at X:/Games/nfs/updates/342/particle-coverage-d10/NFSU_switch.nro and reran the NRO packaging check (pass).

The owner authorized five selected hardware windows on .90. At 106ebfa, a fresh native 1080p run completed all five with zero errors. Relative to the first run of each matched case at 173e2a1, counts of consecutive presentation intervals over 30 ms were Olympic Square reverse intro 25 to 25, Main Street reverse after GO 19 to 19, Main Street Construction reverse after GO 19 to 18, Lock Up reverse intro 13 to 13 and Bedard Bridge forward water marker 56 10 to 8. Both water samples covered 83 frames with 21 frames of at least three wet wheels. Old and new runs were single observations. See Worst-five-1080p.md and worst-five-console.log beside the playable NRO. The wall-clock and return-time counters do not by themselves isolate a particular shader.

The owner reopened Netloader for a run after a change. A shader-only candidate discarded exactly black light-trail samples before additive blending. Both diagnostic NROs used the same ELF and differed in exactly one RomFS file. Five current control/candidate counts over 30 ms were 25/26, 19/19, 18/18, 13/13 and 8/9 respectively. The corresponding slow-window medians on Main Street reverse were 17.69/17.68 ms of GPU time. The candidate was not promoted. Raw data and paired figures are in Streak-comparison.md and black-streak-console.log beside the playable NRO. Both console series ended with P10_DONE cases=5 errors=0, with no additional runs queued.

remaining: resolve the measured dry-start and water frame misses. The desktop Debug/Release gates remain interrupted.
blockers: no push to Gitea; broad hardware and desktop sweeps remain stopped.

## Dense vehicle smoke follow-up

At e644fe2, the work on issue #342 isolated the dry post-GO stall to dense vehicle smoke. Omitting only the smoke GPU draw in the first paired control changed median GPU time from 17.668 to 14.004 ms. The old compact pass used scene color as the accumulation background. The accepted implementation uses a transparent 960x360 smoke layer inside the existing 960x540 allocations at native docked 1080p. It retains the authored particles and performs depth-guided reconstruction near scene geometry. Code for the additional shaders fits in existing code pages.

Two intermediate changes were rejected during independent static review by chat 01a260cf-6f71-70d1-84d9-4b0c1b57f8b1. The first could cover thin occluders, and the second could lose a matching neighbor at a zero bilinear weight. The reviewer passed the source and the packaged shader bytes at e644fe2. No heavy host validation was resumed.

At e644fe2, the OLED with the final packaged shaders replayed the same simulation and UI intervals on Main Street reverse. The baseline missed 18 refreshes by the >30 ms criterion and the candidate missed none across the driving window. Median GPU time on the matched frames changed from 17.717 to 15.458 ms. Three separate image readbacks covered 391680 RGB pixel samples; the duplicate native reference matched every sample. The network log stopped in the final duplicate's telemetry dump after all required pixel measurements and both timed runs had arrived. This capture is partial and is kept as such.

The five independent integrated-renderer runs ended with P10_DONE cases=5 errors=0. Old/new intervals over 30 ms: Main Street reverse 19/0, Main Street Construction reverse 18/1, Olympic Square reverse intro 25/25, Lock Up reverse intro 13/13, Bedard Bridge water 8/9. This change addresses the dry smoke burst; intro and water misses remain. The original timings, source details, graph, raw hardware logs, review summary and normal playable NFSU_switch.nro are under X:/Games/nfs/updates/342/docked-smoke-d10/. Playable SHA-256 5fbb99d943a53a56de2f90b2ccdfde7a2e79dea870ecf240105ce9d72982a97d; GNU build ID e70cca3d5aa996117b7321b290285526f43485b3. No public push.
