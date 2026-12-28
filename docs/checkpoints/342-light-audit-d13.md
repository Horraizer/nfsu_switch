# General race lighting audit, stock cars

CHECKPOINT
role: worker
agent: Codex, 342-light-audit-d13
updated_utc: 2026-12-13T18:56:13.2688609Z
assignment: direct owner check of race glints, lamp intensity and reflections.
  General follow-up to #342. No new PR. Exclude the optional M3.
phase: complete
branch: codex/split-fx-d12 (local)
head: c6d4070d94beb75d68a2d1e858f2c36eb3df326e
base: c6d4070d94beb75d68a2d1e858f2c36eb3df326e
worktree: split-fx-d12/nfsu-switch under the local Codex worktrees root
saved: local audit only. No changes to game code, owner package or NRO.
  D = out/342-light-audit-d13 in that worktree. No original assets in Git.
verified: host results at c6d4070. Read-only retail PC data.
  ctest --test-dir build-release --output-on-failure -R '^nfsu_(shader_source_guards|frontend_glow_fast_tests|frontend_glow_source_tests|lamp_variants_retail|freeride_skyline_retail|traffic_lights_tests|traffic_lights_retail_(5|6)|traffic_lights_native_retail)$'
  11/11 passed, including both manifest checks. See D/targeted.log.
  ctest --test-dir build-release --output-on-failure -R '^nfsu_(track_render_tests|track_draw_list_tests|race_run_tests|car_animation_tests|draw_commands_tests|race_gpu_scene_tests|car_shader_tests|render_tests)$'
  4/4 passed. See D/render.log.
  python -B tools/frontend66_car_glow_native.py --retail-root <PC> --display-width <1280 or 1920>
  Original flare code on supplied records passed both. D/pc-*.log.
  D/audit.cpp and D/front.cpp build against the release libraries. Use
  D/audit.exe <PC> D and D/front.exe <PC> D. Drive 120 ticks after GO in
  Quick Race, event 19, three rivals. Front adds 15 ticks with R3 held.
  Civic, Skyline and Supra all submit both headlamp layers per side on
  look-back. Full cube updates all six faces. Low refreshes all first,
  then cycles one per frame. D/audit.log and D/front.log.
  g++ -std=c++17 -O2 D/ab.cpp -o D/ab.exe -lopengl32 -lgdi32 -luser32
  D/ab.exe D
  D/ab.log. Offscreen desktop OpenGL 4.6. Compile both port GLSL files
  unchanged, plus the generated SDK race_world source. For flare tests
  use the base mip sampled at texel centers, linear filtered, RGBA8 target
  cleared black, SRC_ALPHA/ONE. Compare with the equation of world.efx
  run on identical inputs and with garage mode 8. The reference is the
  shader arithmetic, not an in-game PC recording. D/race.png and D/pc.png
  show isolated Skyline inner halo at 512x256. Diagnostics include a
  vertex color captured in original code and port camera-facing samples.
  At this revision event 19 Skyline input (96,115,163,77) gives central
  RGB (57,68,77) vs (113,136,153). Sum RGB ratio 0.49755. The outer halo
  and the Civic inner each also came within 1% of half the reference.
  An in-memory treatment doubling alpha only for marker 5 matched all
  six cases exactly while preserving marker 6 (nitrous purge). An initial
  invalid comparison kept the larger preview framebuffer bound on case 2.
  Discarded it, restored the native dimensions, reran every case.
  Dry/wet road checks at 1280x720 and 1920x1080 used a test quad,
  depth 20, the original HEADLIGHTS texture, supplied diffuse/road color
  and reflection input. Maximum RGB difference one code value from the
  PC equations. No console pixels or full-scene exposure comparison.
decisions: shaders/textured.frag.glsl and textured_opaque.frag.glsl,
  marker 5, double only RGB. The PC world.efx and garage marker 8 double
  all lanes. The blend uses alpha, so the missing factor affects glow
  contribution. Do not double the projected beam or mesh tint. The mesh
  uses fixed brightening in car_shaded.frag.glsl. Race body highlights
  use the single directional light in car_shaded.vert.glsl, unlike the
  harmonic coefficients in car.efx and the separate garage shader.
  RaceGpuScene captures sky and scenery for the 128x128 cube faces.
  The normal 16:9 race mirror uses 160x90; 320x240 applies to the garage.
  select_reflections and record_lamp_reflections submit scene items and
  street lamps, without the high-quality PC vehicle passes at 4095F5.
  Wet lamp scale 0.02 and alpha 150/255 remain approximations.
remaining: no implementation requested in this audit. Device pixels,
  GPU cost, occlusion and all possible views remain outside this sample.
next: if implementing, isolate marker 5 and keep marker 6 unchanged.
  Validate against D/ab.log plus paired console views before changing
  any beam levels or adding a dynamic vehicle reflection pass.
blockers: none for host audit. No Switch session requested or used.
ownership: worker, local analysis completed
