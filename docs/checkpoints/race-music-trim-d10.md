# Race music output trim

CHECKPOINT
role: worker
agent: Codex, race-radio-d9
assignment: Owner request in chat, five percent more race music for every car.
phase: local delivery verified; private remote unavailable
branch: codex/race-radio-d9 (local delivery branch)
head: 24c568ca1f8f1baeb038aa9fab444158eaaed164
base: 626cd0b64a488b27800d65392a2416f1c590d8b1
worktree: race-radio-d9/nfsu-switch
saved: local checkpoint
verified: Single, split-screen and LAN races use RaceAudioService.
decisions: Apply the trim at the race stream output after the original profile.
remaining: Private board handoff and independent review when the service returns.
next: Resume private board handoff using the code head above.
blockers: Gitea HTTPS handshake failed and its SSH service refused the connection.
ownership: worker, local checkpoint, not pushed
delivery: X:/Games/nfs/updates/342/race-music-d10/NFSU_switch.nro
sha256: 00003f7872f4c82261aabd6917c98f1c6e3480fd6400156b8fab6b6e65da2b33
evidence: out/race-music-5/ab.log, sdk.log, sdk-check.log
pcm: Skyline at 100 percent +0.423846 dB, Civic at 40 percent +0.423891 dB.
pcm: With music muted, engine and effects matched the old output byte for byte.
pcm: With both sliders at zero, both recordings were silent.
sdk: Switch release build passed. Both NRO and embedded shader checks passed.
ascii: Full Bash path, blob and mode scans at the code commit returned no matches.
hardware: Waveforms measured on host through the production mixer using real assets.
At 24c568c on 2026-12-10, validation in this worktree used:
cmake -S . -B build -G Ninja "-DNFSU_RETAIL_ROOT=X:/Games/nfs/Need For Speed - Underground/Need For Speed Underground" (passed)
cmake --build build -j 4 (passed)
ctest --test-dir build --output-on-failure -j 7 (exit 8)
97% tests passed, 11 tests failed out of 425
cmake -S . -B build-release -G Ninja "-DNFSU_RETAIL_ROOT=X:/Games/nfs/Need For Speed - Underground/Need For Speed Underground" -DCMAKE_BUILD_TYPE=Release (passed)
cmake --build build-release -j 4 (passed)
ctest --test-dir build-release --output-on-failure -j 7 (exit 8)
97% tests passed, 11 tests failed out of 428
Both failure lists matched out/dec10-race-audit/gate-build*.log. No skips.
cmake --build out/sdk --target nfsu_switch_race_nro -j 4 (passed)
ctest --test-dir out/sdk --output-on-failure -R "^nfsu_switch_race_(nro|embedded_shaders)$" (2/2 passed)
