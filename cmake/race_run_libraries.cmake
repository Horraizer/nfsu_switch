# Event metadata and the console race orchestration compile on both hosts.
add_library(nfsu_race_events src/race_events.cpp)
target_link_libraries(nfsu_race_events PUBLIC nfsu_core)
nfsu_enable_warnings(nfsu_race_events)
add_library(nfsu_event0_setup src/event0_setup.cpp)
target_link_libraries(nfsu_event0_setup PUBLIC nfsu_race_events nfsu_race_session nfsu_sha256)
nfsu_enable_warnings(nfsu_event0_setup)
add_library(nfsu_light_glows src/light_glows.cpp)
target_link_libraries(nfsu_light_glows PUBLIC nfsu_stock_frame nfsu_render)
nfsu_enable_warnings(nfsu_light_glows)
add_library(nfsu_race_run src/race_run.cpp src/race_gpu_scene.cpp src/car_shadow.cpp src/car_neon.cpp src/start_crowd.cpp src/race_skid.cpp)
target_link_libraries(nfsu_race_run PUBLIC nfsu_race_session nfsu_race_events
    nfsu_track_slice nfsu_stock_frame nfsu_light_glows
    PRIVATE nfsu_posix_file_system)
nfsu_enable_warnings(nfsu_race_run)
add_library(nfsu_race_hud src/race_hud.cpp src/drift_hud_animation.cpp src/race_lap_hud.cpp
    src/race_lap_hud_presentation.cpp src/race_minimap_hud.cpp)
target_link_libraries(nfsu_race_hud PUBLIC nfsu_race_session nfsu_core
    nfsu_screen_text nfsu_minimap)
nfsu_enable_warnings(nfsu_race_hud)
add_library(nfsu_minimap src/minimap.cpp)
target_link_libraries(nfsu_minimap PUBLIC nfsu_race_events nfsu_sha256 nfsu_assets)
nfsu_enable_warnings(nfsu_minimap)
if(NINTENDO_SWITCH)
    set_target_properties(nfsu_event0_setup nfsu_race_events nfsu_light_glows nfsu_race_run
        nfsu_race_hud nfsu_minimap PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
endif()

if(NFSU_BUILD_TESTS AND NOT NINTENDO_SWITCH)
    add_executable(nfsu_start_crowd_check tools/start_crowd_check.cpp)
    target_link_libraries(nfsu_start_crowd_check PRIVATE nfsu_race_run nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_start_crowd_check)
    add_executable(nfsu_race_skid_tests tests/race_skid_tests.cpp)
    target_link_libraries(nfsu_race_skid_tests PRIVATE nfsu_race_run nfsu_arg_path)
    nfsu_enable_warnings(nfsu_race_skid_tests)
    add_test(NAME nfsu_race_skid_tests COMMAND nfsu_race_skid_tests)
    add_executable(nfsu_car_shadow_projection_tests tests/car_shadow_projection_tests.cpp)
    target_link_libraries(nfsu_car_shadow_projection_tests PRIVATE nfsu_race_run)
    nfsu_enable_warnings(nfsu_car_shadow_projection_tests)
    add_test(NAME nfsu_car_shadow_projection_tests COMMAND nfsu_car_shadow_projection_tests)
endif()
