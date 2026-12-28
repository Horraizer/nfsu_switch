# Bedard Bridge spray at native 1080p

CHECKPOINT
role: worker
agent: Codex, race-radio-d9
assignment: owner follow-up to issue 342, Bedard Bridge puddle
branch: codex/race-radio-d9, local only
base: 8a51c5a
implementation: f93e1e29ad80d8a73df6c5ab66a317686283fdd1
reviewer: 01a260cf-6f71-70d1-84d9-4b0c1b57f8b1
board: git.accad.pro SSH 2223 refused and HTTPS TLS failed. The public mirror was not used as an alternative.

At f93e1e2 on docked OLED .90, the automatic normal-renderer replays of event 27, forward track 1106, marker 56, reported zero presentation intervals above 30 ms in both runs (83 samples per run). The old normal renderer had seven. Maximum intervals were 19.455 and 17.474 ms versus 33.408 ms. The paired diagnostic with the same playback steps measured eight to zero and median GPU 15.7405 to 14.1895 ms on the formerly slow positions. Five pairs of Switch frames had identical RGB with only transparent strips scissored. CPU clips and GLSL occlusion were also checked independently of the route. Both the native depth grid and original spray emission are retained.

Local artifacts are in X:/Games/nfs/updates/342/docked-bedard-d10 (playable NFSU_switch.nro, Bedard.md and Logs.zip). Game SHA-256: 9f1f9eabbf656050fb4faef3e373dcafb7522755af43389acb9371ae1ce817fb.
Physical evidence is also in out/dec10-bedard-fenced. out/dec10-bedard-mask contains the matched component comparison. out/dec10-bedard-clips contains the five-image controls. The rejected coarse-depth and multisurface experiments were not shipped.

Checks: five targeted SDK checks; nine targeted tests in each desktop configuration; full repository ASCII and Git mode scans. The full desktop test suites remain paused under the owner's load constraint. In the console comparison the GPU remained below budget. The old and new diagnostics also report a separate load-heap high-water over target before driving.

The second recording path uses the existing prewarmed water command recorder. The compact list is inlined into one contiguous allocation from the fenced stream tail, with the established 16 KiB reserved for the full pass. 7a410c0 was not released because cold deko3d secondary list finalization could abort on control-memory exhaustion.
Review: REVIEW_PASSED at f93e1e29ad80d8a73df6c5ab66a317686283fdd1. Independent AArch64 allocation-failure and exact-budget checks confirmed the correction. Local hardware work is complete.
