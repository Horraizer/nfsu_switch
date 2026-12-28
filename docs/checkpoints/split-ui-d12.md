# Local split-screen interface

CHECKPOINT
role: worker
agent: Codex, split-ui-d12
updated_utc: 2026-12-12T16:43:32.031283+00:00
assignment: owner local follow-up on #342, split-screen interfaces
phase: awaiting-evidence
branch: codex/split-fx-d12, local only
head: 251af2aa06c01df503e891ced43b9a92ad648601
base: 2a52546d091f07c3fdbed4ba198d9c27d2b58616
worktree: split-fx-d12/nfsu-switch
saved: commits 3c7c82f, 26dc362, 251af2a. Not pushed. Gitea issue endpoint
  unavailable (curl TLS error 35). Origin is the public mirror. No PR.
  Game: X:/Games/nfs/updates/342/split-ui-d12/NFSU_switch.nro
  SHA256 bae70650ca3486f06aa3c0ad6dbbd6253dcbeb5f819241f44f36119f2bca2d06
  Evidence.zip beside the NRO: host UI layers, input and test logs. The
  old split-fx-d12 build was left intact. SDK output out/sdk/switch/.
verified: 251af2a, 2026-12-12, targeted desktop, SDK and host probes only.
  cmake -S . -B build -G Ninja -DNFSU_RETAIL_ROOT=<retail>
  cmake --build build (CMAKE_BUILD_PARALLEL_LEVEL=2)
  ctest --test-dir build --output-on-failure -R "nfsu_(world_object_contact_tests|world_object_contact_retail|lan_tests|race_hud_tests|race_minimap_hud_tests|race_minimap_rear_(tests|retail)|race_lap_hud.*|frontend_tests|frontend_atlas_residency_retail|race_finish_hud_retail|frontend_retail|frontend_music_transition_retail|split_screen_retail|drift_hud_retail|race_session_tests|race_result_tests|race_style_tests|race_finish_flow_tests)$"
  All 19 passed. Logs: out/ui-d12-build-{b,ctest}.log.
  cmake -S . -B build-release -G Ninja -DNFSU_RETAIL_ROOT=<retail> -DCMAKE_BUILD_TYPE=Release
  cmake --build build-release (CMAKE_BUILD_PARALLEL_LEVEL=2)
  ctest --test-dir build-release --output-on-failure -R "nfsu_(world_object_contact_tests|world_object_contact_retail|lan_tests|lan_camera_retail|race_hud_tests|race_minimap_hud_tests|race_minimap_rear_(tests|retail)|race_lap_hud.*|frontend_tests|frontend_atlas_residency_retail|race_finish_hud_retail|frontend_retail|frontend_music_transition_retail|split_screen_retail|drift_hud_retail|race_session_tests|race_result_tests|race_style_tests|race_finish_flow_tests)$"
  All 20 passed. Logs: out/ui-d12-build-release-{b,ctest}.log.
  cmake -S . -B out/sdk -DNFSU_RACE_BUILD_TAG=split-ui-d12
  ninja -C out/sdk -j 2 nfsu_switch_race_nro
  ctest --test-dir out/sdk --output-on-failure -R "^nfsu_(switch_race_nro|switch_race_embedded_shaders|switch_vertex_locations|switch_gpu_sample_contract|switch_shadow_height_contract|race_effect_source_tests)$"
  All six passed. Logs: out/ui-d12-sdk.log and out/ui-d12-sdk-tests.log.
  git -c core.whitespace=cr-at-eol diff --check and Bash tree / ASCII scans clean.
  Host scratch: out/ui-d12-{pages,post,sweep}.cpp. Run each matching .exe
  with the retail root as the only argument from this worktree. Generated
  images and validation logs are in the archive. The room/pause harness
  exercises the production functions with simulated pad, audio and GPU
  services. It covered both controllers, 78 room presentations and 24 pause
  flows. Guest left/right in Options changed cars before 251af2a. Strong
  guest impacts against fixed objects in both directions were absent from
  the contact queue before 251af2a. Both regression cases passed after.
  Host split command coverage passed all 52 route/direction entries (16
  circuit, 16 sprint, 12 drag, 8 drift), both players, both layouts. Initial
  310 steps, tier 3 Civic/Skyline, high traffic except drift, visual payload
  without audio. Not complete drives or a GPU measurement. The post probe
  uses controlled two-human terminal records with P2 first.
reviewer: visible chat 01a26ac2-ae03-74d3-beb3-cbd4ae3d0030 via wait_threads.
  Local REVIEW_CHANGES_REQUESTED on 26dc362, guest fixed contacts and
  guest car input outside Cars. Local REVIEW_PASSED on 251af2a, diff-first.
  Re-ran Release fixed contacts, flow and split probe. No hardware or full gate.
decisions: use the existing solo game art and loading, shared pause and
  results, independent player displays, one song card, a Switch-specific
  three-page room. Retain total 540p/720p and no speed blur as requested.
remaining: hardware UI and performance, original console visual comparison.
  Not an audit of career or network play. See split-fx-d12.md for the old
  world-contact discrepancies and previous constraints on full desktop tests.
next: with the owner's OLED available, use this normal NRO and two pads to
  check both layouts, controller selection, both garages, pause and return,
  music over Drag, P2 first and restart. Record GPU timings separately.
blockers: no hardware run, no full desktop gate, Gitea unreachable.
ownership: local worker, independent review returned. No public update.
