# Local split-screen visual effects

CHECKPOINT
role: worker
agent: Codex, split-fx-d12
updated_utc: 2026-12-12T15:09:42.446562+00:00
assignment: owner local follow-up to #342, restore split effects except speed blur.
phase: awaiting-evidence
branch: codex/split-fx-d12, local only
head: 90f7afa5973adea25dfbfead28e0d100cfd60e21
base: e04580c0bcbd84d16526deb25181570cab9e2f48
worktree: split-fx-d12/nfsu-switch
saved: local commits 34fd115, 80c5110, 90f7afa. Not pushed. The Gitea HTTPS
  issue API failed TLS (curl 35), no PR. Origin is the public mirror.
  Game: X:/Games/nfs/updates/342/split-fx-d12/NFSU_switch.nro
  Local SDK output: out/sdk/switch/nfsu_switch_race.nro
  Diagnostic only: out/fx-auto-d12/NFSU_switch.nro in this worktree.
reviewer: 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 via wait_threads.
  Local REVIEW_CHANGES_REQUESTED at 80c5110, REVIEW_PASSED at 90f7afa.
  The two contact findings were fixed by seeding separate per-participant
  intervals once per job and keeping each first refresh's change.
decisions: maintain the d12 local 720p cap, selected 540p and both custom rims.
  Wet road reflections default on with a lobby switch. Each camera captures
  its own complete environment, then cycles one face at a time. Only temporary
  depth is shared. Streaks fade and resolve in the active scissor rectangle.
  Damage layout is bound per car except drift as in solo. Speed blur stays off.
verified: targeted checks only, both default and Release on retail data.
  At 80c5110, 24/24 tests passed per configuration. At 90f7afa the split
  and race session rechecks passed in each. On this same head, a separate
  nfsu_race_world_contact_retail test failed with 149 mismatches. Direct runs
  on the e04580c checkout and this commit gave byte-identical failure output
  in both configurations. No reference states or tolerances were altered.
  Six targeted Switch SDK tests passed, including NRO and embedded shaders.
  The old ordinary GPU sample source test failed on e04580c too. Its checks
  now include the optional grid, overlay scene sampling and split timing.
  See Evidence.zip beside the game for run logs and commands.
  At 90f7afa the local fx-all host sweep passed all 52 route and direction
  entries (16 circuit, 16 sprint, 12 drag, 8 drift). Tier 3 Civic and Skyline,
  high traffic except drift, both views of both layouts. This measures loading,
  host command planning and the visual payload without audio on the grid.
  It does not measure GPU time, image correctness or a complete drive.
remaining: physical Switch frame times, final image, split to results.
  Full desktop suite paused per existing owner load constraint.
next: send the dedicated fx-auto-d12 NRO to the docked OLED via nxlink once
  the owner opens Netloader. Check the three FX DONE lines and FX PROBE PASS.
  It runs the start with HUD, no music, no profile and no controller input.
  Confirm in-game results transition in the ordinary NRO separately.
blockers: no hardware response for this task yet. Existing world-contact test
  failures and the unreachable Gitea prevent a clean full-gate handoff.
ownership: current worker, local build delivered pending hardware access
