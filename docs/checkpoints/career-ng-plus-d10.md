# Career New Game Plus

CHECKPOINT
role: worker
agent: Codex, owner-directed local Switch release
assignment: New campaign save after winning the finale, retaining the player's ride, money and earned tuning.
base: ba44bf6
branch: codex/race-radio-d9
phase: implementing
verified: Event 113 triggers 19_FIN. Current saves use event wins both for access and for map progress.
decision: Carry earned unlocks separately from the new map. Keep the normal race planner and event rewards.
blockers: Private Gitea HTTPS fails during TLS negotiation. Local delivery branch.

Local implementation and runtime checks:
- The normal save codec stays at v14. NG+ adds v15 unlock history while the new career map tracks only the new run.
- The ending unlocks X: New Game+ in the career menu. A new profile slot retains the car, installed parts and inventory, money and unlocks. The normal race setup and opponent policies remain in use.
- The retail career campaign/round-trip regression passed. Debug and Release suites at this change retain the eleven baseline failures listed in out/dec10-race-audit/gate-build.log. NRO structure and embedded shader checks passed in the devkitPro shell.
- Hardware play-through and independent review remain outstanding. No publication to the public repository is requested here.
