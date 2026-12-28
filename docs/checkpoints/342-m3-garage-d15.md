# M3 GTR garage

CHECKPOINT
role: worker
agent: Codex, 342-m3-garage-d15
updated_utc: 2026-12-15T12:07:45Z
assignment: #342 owner follow-up. Select bumpers, hood and all spoilers in game.
phase: awaiting-evidence
branch: codex/split-fx-d12
head: 7108bb0cf2cbf8daf3a9773cef85b16f71c39a14
base: 693767fda124dff27fc9572baf53b6e969d75db5
worktree: split-fx-d12/nfsu-switch under the local Codex worktrees root
saved: local only. D = out/342-m3-garage-d15.
verified: local donor identities and inventory. Retail files read-only.
decisions: keep cosmetics separate from carrier, handling and powertrain.
remaining: repository-wide pre-existing failures and Gitea handoff.
next: board handoff when available. No user action needed for local tests.
blockers: Gitea #342 TLS SEC_E_ILLEGAL_MESSAGE. No public upload.
ownership: local owner assignment

Independent review in visible project chat 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030
at 3601d2e8ffb5b1cd4e273e0628476a7c0acb8c9e, turn
01a27983-f1ed-7f13-9ff4-2d52fd621f31. Poll read_thread for completion.
Second commit only touches Switch input and requires follow-up review.
D/ng-b.log and D/bonus-b.log: optional bank and V3 base, both passed.
D/host1.log: PASS 87 items with the shared garage and UI code.
D/net1.log: nxlink -a 192.0.2.1 -r 1 -s D/check-bmw.nro
Switch diagnostic redirected only addon inputs to its RomFS. No writes to
user saves or SD assets. Fresh GPU session per preview bank; automatic
A, B and cursor operations on the menu model, no physical button input.
M3_PROBE PASS 87 choices, then normal app exit. Shoulder paging was added
after this test. D/matrix.log for all configurations; D/drive-compare.log
compares the post-GO trace with the prototype study's stock.dat.

Review history in the same visible thread:
- REVIEW_CHANGES_REQUESTED at 3601d2e. F1: taper folded the side faces of
  UG 11, 15 and 17. Whole-wing affine fit with inverse transpose normals
  in ad97ac8. The index digest changed. Old test banks are incompatible.
- REVIEW_PASSED at ad97ac80fc54dda21ecfa878f46abdbfa82e8d23, turn
  01a27988-a705-7392-b21b-56e5e923ef98, includes L/R paging at e59d8a8.
- REVIEW_PASSED at 7108bb0cf2cbf8daf3a9773cef85b16f71c39a14, turn
  01a2798c-738d-7ac2-9d13-c6808e6abb40, including the portable scanner
  and the method rename. No change to detection rules. Independent local
  checks included the wing fits, menu, save migration, album, missing
  data, no tuning change, exchange, and --bonus-cars. Full CTest, SDK
  and Switch are worker checks, not part of the reviewer's verdict.

Personal local delivery X:/Games/nfs/updates/342/m3-garage-d15/
SD-root.zip SHA256 32df178f7de9e50c72026faef7351c96c668bd7fc0e2a704c5299a38a207464b
switch/nfsu-switch/NFSU_switch.nro
SHA256 1384d004a3fc671307c11292039e9eafb89bc6b87fe80b42d63534f3e34eb2cf
nfsu/Addons/M3GTR.garage.bin
SHA256 cbd172fcdc6f2443f953d16a53112fc60963aa4cdad141636c140b5ecd63e7a7
Requires the V3 base from the local m3-d13/M3GTR-addon.zip. The fixed
M3GTR.body.bin remains the default until a slot is explicitly confirmed.
Campaign choices go into the NG+ save, with per-cover snapshots and
pre-v17 rollback backups. Quick Race choices last for the process like
the ordinary Quick Race garage. Neither bank replaces the parked ride.

python -B tools/mw_m3_garage.py <MW-root> <UG-root> <fresh-file>
Rebuilt from actual owner workspace. PASS exact local bank bytes.
D/host2.log and D/net2.log are the post-F1 checks. Same nxlink command
as above. M3_PROBE PASS 87 choices, 771 frames on .90, returned to hbmenu.
The second probe also exercises the 12-position move in the menu model.
The diagnostic did not simulate physical controller input or SD installation.
D/matrix2.log PASS 648 configurations; D/drive2-compare.log confirms
identical post-GO traces for stock and 13 changed kits. D/gallery.log
has 81 distinct pre-overlay reference frame digests. spoilers.html and
wings/*.jpg live beside the SD zip, not inside it. Local browser smoke
exercised all entries, filters, paging and an image load.
D/career2.exe D/root
PASS career retail transitions, original rewards/starters/movies, save resume and interrupted-write recovery
D/career2.exe D/root --bonus-cars D/cap-d
PASS BMW M3 GTR garage, Quick Race grid and live frame
PASS bonus cars, original parts, earned thresholds, profile isolation and saved access

cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=m3-garage-d15
ninja -C out/sdk -j 2 nfsu_switch_race_nro
ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests|race_particle_flat_source_tests)$"
100% tests passed, 0 tests failed out of 6
The release NRO before and after the final method rename differs only in
two copies of the 20-byte build ID. Both host build configurations yielded
identical raw sections via objcopy -O binary on the old and new objects.

Host runs (all configured against the read-only ASCII retail root):
cmake -S . -B build -G Ninja "-DNFSU_RETAIL_ROOT=$retail"
cmake --build build -j 3
ctest --test-dir build --output-on-failure -j 4
97% tests passed, 12 tests failed out of 426
cmake -S . -B build-release -G Ninja "-DNFSU_RETAIL_ROOT=$retail" -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j 2
ctest --test-dir build-release --output-on-failure -j 2
97% tests passed, 13 tests failed out of 429
D/default-c-tests.log, D/release-fit-tests.log. Neither skipped any
checks. These binaries preceded the method-only rename. The additional
Release failure was nfsu_platform_neutrality (read flagged on the old
source). The default run scanned the renamed source and passed that test.
Old pre-F1 Release run (-j 3 for build and CTest, D/release-c-tests.log):
97% tests passed, 13 tests failed out of 429

Post-rename reconfigure with the same roots and flags, then:
cmake --build build -j 2
ctest --test-dir build --output-on-failure -R "^(nfsu_platform_neutrality|nfsu_bonus_cars_retail|nfsu_career_retail)$" -j 2
cmake --build build-release -j 2
ctest --test-dir build-release --output-on-failure -R "^(nfsu_platform_neutrality|nfsu_bonus_cars_retail|nfsu_career_retail)$" -j 2
Both: 100% tests passed, 0 tests failed out of 5
D/default-rename-tests.log, D/release-rename-tests.log.
After the rerun, both failure lists match the twelve prior failures
in out/342-m3-kit-d15/{default,release}-v4-tests.log by name. No gate
rules, retail inputs or unrelated game tests changed. No merge or push.
Both CTest manifests passed. Local archive verified byte for byte.
