# Local race preferences and speed filter check

CHECKPOINT
role: worker
agent: Codex, split-fx-d12
worktree: split-fx-d12/nfsu-switch
branch: codex/split-fx-d12
base: 4df5fff59b4d4004e4a9db0c0cc617b150b99d96
head: 7c1bac431ed1706d7ac38e13a9e02a9c965dab7e
vita: 6444e9d4af4536361deaf673566a598f0e91f830
saved: X:/Games/nfs/updates/342/settings-248/NFSU_switch.nro
assignment: #342 owner follow-up for platform options, shifting and speed blur
updated_utc: 2026-12-21T06:46:11.705366+00:00
phase: private local delivery. No public push, PR or merge.
paths: A = X:/Games/nfs/vita-d16/342-compare237/settings248
verified: preference loading, stick input and blur checks. See A/progress.txt.
review: visible chat 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 via wait_threads.
  01a2973e-64be-72e2-a87e-d4433ef45d0e raised F88 on custom libvita2d.
  01a29744-8fe6-70d1-9912-f3d6a1347b42 REVIEW_PASSED on both code tips,
  diff-first static review only. No independent runtime verdict.
remaining: no Switch hardware capture or matched original GPU readback.
blockers: existing host test failures. No private Gitea remote configured.
next: follow the existing contact and replay investigation separately.
ownership: local worker. Main checkout belongs to another session.

Settings v5 reads older files with automatic shifting and Performance by
default. Manual uses right stick up/down, including in local two-player
races on Switch. Drag always uses stick shifting. Retain live road steering
and avoid mapping the NOS button to downshift. No LAN protocol change.

Recheck both worktrees with tools/speed_blur_original.py and the built
nfsu_speed_blur_tests, then tools/speed_blur_render_native.py against a
read-only PC 1.4 USA installation. See docs/SPEED_BLUR_RENDER_RECOVERY.md
and A/{vt,sw}-{original,render}.json. This covers the envelope, local
motion, offsets, blend byte, radial vertices and filter contract. It does
not sample the original GPU. Time evolution is per rendered frame.

Switch keeps separate graphics controls and gains Transmission. The
portable Quality setting is Vita-only. Check nfsu_deko_scene_target_tests,
nfsu_drag_input_tests, nfsu_deko_speed_blur_tests and nfsu_speed_blur_tests.
The existing Switch draw order already leaves cars and HUD outside the
speed filter. Split screen retains the owner's no-blur policy. The Vita
worktree records GPU and test details in its 342-vita-d16 checkpoint.

See A/switch-final.log for the native build, embedded shaders and effect
tests. A/menu261.png is only a layout check on Vita. No hardware install
or device-level image claim for Switch.
