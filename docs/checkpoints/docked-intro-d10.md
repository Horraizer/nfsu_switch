# Docked start cinematics and Bedard Bridge water

CHECKPOINT
role: worker
agent: Codex, race-radio-d9
assignment: owner follow-up to issue 342, start cinematics and then Bedard Bridge water
branch: codex/race-radio-d9, local only
implementation: c124fc8ae879561d4f10157737c9f38308adb550
review: REVIEW_PASSED at that SHA, independent chat 01a260cf-6f71-70d1-84d9-4b0c1b57f8b1
board: git.accad.pro SSH port 2223 refused; HTTPS did not complete TLS. No push or merge.

At c124fc8, tested on docked OLED at native 1080p with fixed replay steps. Olympic Square Reverse had 26 intervals over 30 ms in the baseline cinematic and zero with the revised shader. Median GPU time at those same frames fell from 16.145 ms to 11.229 ms. Lock Up Reverse had 12 intervals over 30 ms before and zero after; GPU 17.205 ms to 12.015 ms. Same driver, timing inputs, draw counts and positions within each comparison.

All 12,441,600 RGBA pixels matched over six full native scene images. The independently reviewed single-file shader change replaces rounded unsigned byte division with an exact shift identity and skips inactive material lighting. Both production manifests and the embedded stages passed all five targeted SDK checks. The normal game executable is byte-identical to the previous build; only bytes of the car fragment DKSH differ in the NRO. This shader-only change did not touch C++ or CMake. Broad desktop tests were not run.

At the same SHA, integrated console runs over both complete cinematics had 0 slow presentations in 402 measured frames on each (previous build 25/377 and 13/390). The unaffected Main Street control stayed at zero. Main Street Construction had 0 against 1 before and Bedard Bridge water had 7 against 9 before. Bedard Bridge remains a separate investigation.

Game: X:/Games/nfs/updates/342/docked-intro-d10/NFSU_switch.nro
SHA-256: 94b67e37c086f96e6f40edb1fdf1a7af9afa30f4dedee363346b2cb13d9b3b92
Hardware logs, five-run comparison and image hashes are beside the build in Intro.md and Logs.zip.

Next: event 27, track 1106 forward, wet marker 56, phases 45 through 52. Run out/dec10-bedard-pass with matched wall-clock and UI steps; measure the spray, compact render, scenery and trail passes separately.
