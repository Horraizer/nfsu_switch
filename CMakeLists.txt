cmake_minimum_required(VERSION 3.20)

# The Nintendo Switch build is opt-in: -DCMAKE_TOOLCHAIN_FILE=
# cmake/switch-toolchain.cmake (docs/SWITCH_BUILD.md). Its SDK is checked
# here, before project() reads that file, so a missing tool is reported by
# name and not by the errors CMake raises after a toolchain file has failed.
if(CMAKE_TOOLCHAIN_FILE MATCHES "switch-toolchain[.]cmake$")
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/switch-sdk.cmake)
    nfsu_switch_sdk_locate(NFSU_SWITCH_SDK_PROBLEM)
    if(NOT NFSU_SWITCH_SDK_PROBLEM STREQUAL "")
        message(FATAL_ERROR "${NFSU_SWITCH_SDK_PROBLEM}")
    endif()
endif()

project(nfsu_switch LANGUAGES CXX)

# One arithmetic policy before any target or subdirectory (issue #175).
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/floating_point.cmake)

option(NFSU_BUILD_TESTS "Build unit tests" ON)

# Host-only offline shader data correction; never linked into a target.
if(NINTENDO_SWITCH OR NFSU_BUILD_TESTS)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
endif()

function(nfsu_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# The car path - the parsers, the stock assembly, the texture decode, the
# CPU reference renderer and the stock-car frame built from them - is
# declared in one file that both configures read, so the Switch build
# compiles those libraries from the same source lists and with the same
# options as the desktop build. cmake/car_libraries.cmake says which they
# are and why each is there.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/car_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/draw_libraries.cmake)
# The zone decoder and the race route (issue #61), for both configures.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/race_libraries.cmake)
# The section streamer (issue #157), for both configures.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/residency_libraries.cmake)
# The retail asset manifest, its check and the console's file system (issue
# #47), for both configures; it links nfsu_sha256 from cmake/car_libraries.cmake.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/asset_libraries.cmake)
# The vehicle model of issue #58, for both configures as well; it links
# nfsu_sha256 from cmake/car_libraries.cmake, so it is included after it.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/vehicle_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/car_contact_libraries.cmake)
# The driving controls and the chase camera of issue #59, for both configures;
# they link nfsu_input and nfsu_render from cmake/car_libraries.cmake and
# nfsu_vehicle from the file above, so they are included after both.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/drive_libraries.cmake)
# The vehicle on the track (issue #60) and the track contact queries it
# steps on (issue #158), for both configures; it links the draw, race and
# vehicle libraries above, so it is included after them.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/vehicle_track_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/race_session_libraries.cmake)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/track_slice_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/race_run_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/audio_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/frontend_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/intro_movie_libraries.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/lan_libraries.cmake)

# The Switch build configures the shared car and draw libraries and switch/,
# and nothing below this point: the desktop programs, the other libraries and every test of
# them are never built for the console, and a desktop configure never enters
# this branch.
if(NINTENDO_SWITCH)
    if(NFSU_BUILD_TESTS)
        enable_testing()
    endif()
    add_subdirectory(switch)
    if(NFSU_BUILD_TESTS)
        include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/switch_fma_census.cmake)
        nfsu_switch_fma_census()
    endif()
    return()
endif()

# One command-line argument turned into a filesystem path. It is the only
# file outside the window backend that calls the Windows API, and it is
# separate from the parsers for that reason: nothing under nfsu_core knows
# what an operating system is. Both programs link it, because both read
# paths out of a narrow argv and both used to terminate on one that the
# active ANSI code page spelled with a byte above 0x7E.
# Desktop acceptance capture for the introductory race's authored grid.
add_executable(nfsu_drift_state_check tools/drift_state_check.cpp)
target_link_libraries(nfsu_drift_state_check PRIVATE nfsu_race_session nfsu_arg_path)
add_executable(nfsu_drift_setup_check tools/drift_setup_check.cpp)
target_link_libraries(nfsu_drift_setup_check PRIVATE nfsu_race_run nfsu_arg_path)
add_executable(nfsu_drift_track_check tools/drift_track_check.cpp)
target_link_libraries(nfsu_drift_track_check PRIVATE nfsu_race_run nfsu_arg_path nfsu_posix_file_system nfsu_race_hud nfsu_image)
add_executable(nfsu_drift_check tools/drift_check.cpp)
target_link_libraries(nfsu_drift_check PRIVATE nfsu_drift)
add_executable(nfsu_race_gap_check tools/race_gap_check.cpp)
target_link_libraries(nfsu_race_gap_check PRIVATE nfsu_race_session nfsu_arg_path)
nfsu_enable_warnings(nfsu_race_gap_check)
add_executable(nfsu_race_powertrain_check tools/race_powertrain_check.cpp)
target_link_libraries(nfsu_race_powertrain_check PRIVATE nfsu_frontend nfsu_track_render nfsu_arg_path nfsu_posix_file_system nfsu_race_hud)
nfsu_enable_warnings(nfsu_race_powertrain_check)
add_executable(nfsu_traffic_check tools/traffic_check.cpp)
target_link_libraries(nfsu_traffic_check PRIVATE nfsu_race_session nfsu_car_assets nfsu_frontend)
nfsu_enable_warnings(nfsu_traffic_check)
add_executable(nfsu_traffic_reaction_retail_tests tests/traffic_reaction_retail_tests.cpp)
target_link_libraries(nfsu_traffic_reaction_retail_tests PRIVATE nfsu_race_session nfsu_car_assets nfsu_frontend nfsu_arg_path)
nfsu_enable_warnings(nfsu_traffic_reaction_retail_tests)
add_executable(nfsu_traffic_height_retail_tests tests/traffic_height_retail_tests.cpp)
target_link_libraries(nfsu_traffic_height_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_arg_path nfsu_posix_file_system)
nfsu_enable_warnings(nfsu_traffic_height_retail_tests)
add_executable(nfsu_traffic_pedal_check tools/traffic_pedal_check.cpp)
target_link_libraries(nfsu_traffic_pedal_check PRIVATE nfsu_race_run nfsu_frontend nfsu_arg_path nfsu_posix_file_system)
nfsu_enable_warnings(nfsu_traffic_pedal_check)
add_executable(nfsu_traffic_lights_tests tests/traffic_lights_tests.cpp)
target_link_libraries(nfsu_traffic_lights_tests PRIVATE nfsu_light_glows)
nfsu_enable_warnings(nfsu_traffic_lights_tests)
add_executable(nfsu_traffic_lights_retail_tests tests/traffic_lights_retail_tests.cpp)
target_link_libraries(nfsu_traffic_lights_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_arg_path nfsu_posix_file_system)
nfsu_enable_warnings(nfsu_traffic_lights_retail_tests)
add_executable(nfsu_quick_rival_probe tools/quick_rival_probe.cpp)
target_link_libraries(nfsu_quick_rival_probe PRIVATE nfsu_frontend nfsu_arg_path)
nfsu_enable_warnings(nfsu_quick_rival_probe)
add_executable(nfsu_intro_grid_viewer tools/intro_grid_viewer.cpp)
target_link_libraries(nfsu_intro_grid_viewer PRIVATE nfsu_frontend nfsu_track_render nfsu_arg_path nfsu_posix_file_system nfsu_race_hud)
nfsu_enable_warnings(nfsu_intro_grid_viewer)
add_executable(nfsu_frontend_art_sources tools/frontend_art_sources.cpp)
target_link_libraries(nfsu_frontend_art_sources PRIVATE nfsu_core nfsu_arg_path nfsu_race_events nfsu_image)
nfsu_enable_warnings(nfsu_frontend_art_sources)
add_executable(nfsu_ug0_three_driver_probe tools/ug0_three_driver_probe.cpp)
target_link_libraries(nfsu_ug0_three_driver_probe PRIVATE nfsu_frontend)
nfsu_enable_warnings(nfsu_ug0_three_driver_probe)

add_executable(nfsu_steering_probe tools/steering_probe.cpp)
target_link_libraries(nfsu_steering_probe PRIVATE nfsu_vehicle)
nfsu_enable_warnings(nfsu_steering_probe)
add_executable(nfsu_low_support_probe tools/low_support_probe.cpp)
target_link_libraries(nfsu_low_support_probe PRIVATE nfsu_vehicle)
nfsu_enable_warnings(nfsu_low_support_probe)


add_library(nfsu_arg_path
    src/arg_path.cpp
)

target_include_directories(nfsu_arg_path
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(nfsu_arg_path PUBLIC cxx_std_17)
nfsu_enable_warnings(nfsu_arg_path)



# nfsu_track_zones, the visibility zones of one track, was declared here
# until issue #61 moved it, as it was, into cmake/race_libraries.cmake: the
# race route links it, and the console builds the race route.


# The CPU reference renderer's track backend: one PreparedTrackScene and one
# TrackDrawList drawn with the same Rasterizer, camera and clipper the car
# path uses, plus the automatic framing camera a region needs and the world
# bounds it is fitted to. It is declared after nfsu_render and
# nfsu_track_draw_list because it is a consumer of both and adds no third
# source of truth: src/render.cpp is not modified by the commit that adds
# this target, which is what keeps the car path's reference frames identical
# by construction. See docs/TRACK_RENDER.md.
#
# Floating-point contraction is disabled for the same reason nfsu_render
# disables it: every frame this library produces is compared byte for byte
# against another build, and a fused multiply-add in the placement or the
# framing would move a vertex by an ulp and a coverage boundary with it.
add_library(nfsu_track_render
    src/track_render.cpp
)

target_link_libraries(nfsu_track_render PUBLIC nfsu_render nfsu_track_draw_list nfsu_track_reflections)
nfsu_enable_warnings(nfsu_track_render)

# The desktop track slice's cost accounting: the four stages' own reports
# rearranged into one named, stage-tagged counter table, and the budget
# check a gate runs over it. It is declared after nfsu_track_render because
# it reads that layer's RenderStats and TrackRenderStats, and it adds no
# fifth source of truth: every counter it exposes is a field some other
# layer already computed.
#
# It inherits the global floating-point policy but does no floating-point
# arithmetic itself. Every
# counter it touches is an integer count or an integer byte total, so there
# is nothing here for contraction to move, exactly as for
# nfsu_track_draw_list. It also reads no clock - see the header for why a
# wall-clock number is not a counter this project pins.
add_library(nfsu_track_budget
    src/track_budget.cpp
)

target_link_libraries(nfsu_track_budget PUBLIC nfsu_track_render)
nfsu_enable_warnings(nfsu_track_budget)

# The read-only inspection layer over that scene: where every placed
# instance came from, what it draws, and why it is or is not on screen.
# It renders nothing and decodes nothing, and it links nfsu_track_render
# rather than duplicating two of its rules - track_placed_vertex, the one
# placement composition, and frame_track_bounds, the view-independent
# sphere fit the free camera's default is read out of.
#
# Floating-point contraction is disabled for the reason
# nfsu_track_visibility disables it, not the reason nfsu_render does:
# every verdict this library reports is a strict comparison - a plane
# distance against zero, a screen-size level against kTrackMinDrawLevel,
# a camera value against a range - so a fused multiply-add would move a
# boundary and with it a printed answer. See docs/TRACK_PROBE.md.
add_library(nfsu_track_probe
    src/track_probe.cpp
)

target_link_libraries(nfsu_track_probe PUBLIC nfsu_track_render)
nfsu_enable_warnings(nfsu_track_probe)

# nfsu_race_route, the route of one race over a TRACKB bundle (issue #61),
# is declared in cmake/race_libraries.cmake, which both configures read.

# The read-only inspector. It is declared after every library it uses.
add_executable(nfsu_probe
    src/main.cpp
)

# nfsu_track_render is what `track-render` needs, and it is the only thing
# in this list that writes a file. It carries nfsu_render and
# nfsu_track_draw_list with it, so the two are not named again.
target_link_libraries(nfsu_probe
    PRIVATE nfsu_core nfsu_texture_export nfsu_track nfsu_track_visibility
            nfsu_track_zones
            nfsu_track_draw_list nfsu_track_render nfsu_track_budget
            nfsu_track_probe nfsu_race_events
            nfsu_texture_decode nfsu_skin_inputs nfsu_stock_scene
            nfsu_arg_path)
# `track-whole` (issue #156) is the one command that needs the whole-track
# layer; it is linked on its own line so the list above stays as it was.
target_link_libraries(nfsu_probe PRIVATE nfsu_track_stream)
# `race-route` (issue #61) needs the race route layer, linked on its own line
# for the same reason.
target_link_libraries(nfsu_probe PRIVATE nfsu_race_route)
nfsu_enable_warnings(nfsu_probe)

# nfsu_body_skin, nfsu_skin_inputs, nfsu_runtime_skin and nfsu_inspect were
# declared here until issue #148 moved them, as they were, into
# cmake/car_libraries.cmake: the Switch application composes the body skin
# and orbits its camera with them, so the console builds them too.

# The desktop window that drives nfsu_inspect. Exactly one backend is
# compiled: the Win32 one, which needs nothing but user32 and gdi32, or a
# stub that fails closed everywhere else. This is the only file in the
# project that talks to a windowing API. src/inspect_window_common.cpp is
# the arithmetic every backend shares and calls no operating system, so it
# is always compiled.
if(WIN32)
    set(NFSU_INSPECT_WINDOW_SOURCE src/inspect_window_win32.cpp)
else()
    set(NFSU_INSPECT_WINDOW_SOURCE src/inspect_window_none.cpp)
endif()

add_library(nfsu_inspect_window
    src/inspect_window_common.cpp
    ${NFSU_INSPECT_WINDOW_SOURCE}
)

target_link_libraries(nfsu_inspect_window PUBLIC nfsu_inspect)
if(WIN32)
    target_link_libraries(nfsu_inspect_window PRIVATE user32 gdi32)
endif()
nfsu_enable_warnings(nfsu_inspect_window)

add_executable(nfsu_viewer
    src/viewer_main.cpp
)

# nfsu_stock_scene is what --stock-car needs: the part database, the car
# type table and the placement the stock-car profile is built from. The
# renderer consumes the instances that profile produces, so the viewer is
# the first program that links both.
target_link_libraries(nfsu_viewer
    PRIVATE nfsu_render nfsu_texture_decode nfsu_runtime_skin nfsu_inspect_window
            nfsu_stock_scene nfsu_arg_path)
nfsu_enable_warnings(nfsu_viewer)

if(NFSU_BUILD_TESTS)
    include(CTest)

    add_test(NAME nfsu_fresh_test_targets COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/fresh-test-targets
        -DGENERATOR=${CMAKE_GENERATOR}
        -DCXX=${CMAKE_CXX_COMPILER}
        -DPYTHON=${Python3_EXECUTABLE}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/fresh_test_targets.cmake)

    add_executable(nfsu_chunk_tests
        tests/chunk_tests.cpp
    )

    target_link_libraries(nfsu_chunk_tests PRIVATE nfsu_core)
    nfsu_enable_warnings(nfsu_chunk_tests)
    add_test(NAME nfsu_chunk_tests COMMAND nfsu_chunk_tests)

    # The narrow-argument-to-path conversion, against stated code pages
    # rather than the one the machine running the test happens to use, and
    # once against the real filesystem so that a conversion that produces
    # the right characters and still cannot open a file is not mistaken for
    # a working one.
    add_executable(nfsu_arg_path_tests
        tests/arg_path_tests.cpp
    )

    target_link_libraries(nfsu_arg_path_tests PRIVATE nfsu_arg_path)
    nfsu_enable_warnings(nfsu_arg_path_tests)
    add_test(NAME nfsu_arg_path_tests COMMAND nfsu_arg_path_tests)

    add_executable(nfsu_geometry_tests
        tests/geometry_tests.cpp
    )

    target_link_libraries(nfsu_geometry_tests PRIVATE nfsu_core)
    nfsu_enable_warnings(nfsu_geometry_tests)
    add_test(NAME nfsu_geometry_tests COMMAND nfsu_geometry_tests)

    add_executable(nfsu_texture_tests
        tests/texture_tests.cpp
    )

    target_link_libraries(nfsu_texture_tests PRIVATE nfsu_core nfsu_texture_export nfsu_scene)
    nfsu_enable_warnings(nfsu_texture_tests)
    add_test(NAME nfsu_texture_tests COMMAND nfsu_texture_tests)

    add_executable(nfsu_car_paint_view_tests tests/car_paint_view_tests.cpp)
    target_link_libraries(nfsu_car_paint_view_tests PRIVATE nfsu_render)
    nfsu_enable_warnings(nfsu_car_paint_view_tests)
    add_test(NAME nfsu_car_paint_view_tests COMMAND nfsu_car_paint_view_tests)

    add_executable(nfsu_render_tests
        tests/render_tests.cpp
    )

    target_link_libraries(nfsu_render_tests PRIVATE nfsu_render nfsu_texture_decode)
    nfsu_enable_warnings(nfsu_render_tests)
    add_test(NAME nfsu_render_tests COMMAND nfsu_render_tests
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    add_executable(nfsu_scene_tests
        tests/scene_tests.cpp
    )

    target_link_libraries(nfsu_scene_tests PRIVATE nfsu_render)
    nfsu_enable_warnings(nfsu_scene_tests)
    add_test(NAME nfsu_scene_tests COMMAND nfsu_scene_tests)

    add_executable(nfsu_car_parts_tests
        tests/car_parts_tests.cpp
    )

    target_link_libraries(nfsu_car_parts_tests PRIVATE nfsu_core)
    nfsu_enable_warnings(nfsu_car_parts_tests)
    add_test(NAME nfsu_car_parts_tests COMMAND nfsu_car_parts_tests)

    add_executable(nfsu_stock_scene_tests
        tests/stock_scene_tests.cpp
    )

    target_link_libraries(nfsu_stock_scene_tests PRIVATE nfsu_stock_scene nfsu_draw_commands nfsu_render)
    nfsu_enable_warnings(nfsu_stock_scene_tests)
    add_test(NAME nfsu_stock_scene_tests COMMAND nfsu_stock_scene_tests)

    add_executable(nfsu_track_tests
        tests/track_tests.cpp
    )

    target_link_libraries(nfsu_track_tests PRIVATE nfsu_track nfsu_texture_decode)
    nfsu_enable_warnings(nfsu_track_tests)
    add_test(NAME nfsu_track_tests COMMAND nfsu_track_tests)

    add_executable(nfsu_track_collision_tests
        tests/track_collision_tests.cpp
    )

    target_link_libraries(nfsu_track_collision_tests PRIVATE nfsu_track)
    nfsu_enable_warnings(nfsu_track_collision_tests)
    add_test(NAME nfsu_track_collision_tests COMMAND nfsu_track_collision_tests)

    add_executable(nfsu_track_object_tests
        tests/track_object_tests.cpp
    )

    target_link_libraries(nfsu_track_object_tests PRIVATE nfsu_track)
    nfsu_enable_warnings(nfsu_track_object_tests)
    add_test(NAME nfsu_track_object_tests COMMAND nfsu_track_object_tests)

    add_executable(nfsu_track_visibility_tests
        tests/track_visibility_tests.cpp
    )

    target_link_libraries(nfsu_track_visibility_tests PRIVATE nfsu_track_visibility)
    nfsu_enable_warnings(nfsu_track_visibility_tests)
    add_test(NAME nfsu_track_visibility_tests COMMAND nfsu_track_visibility_tests)

    add_executable(nfsu_track_zone_tests
        tests/track_zone_tests.cpp
    )

    target_link_libraries(nfsu_track_zone_tests PRIVATE nfsu_track_zones)
    nfsu_enable_warnings(nfsu_track_zone_tests)
    add_test(NAME nfsu_track_zone_tests COMMAND nfsu_track_zone_tests)

    add_executable(nfsu_track_draw_list_tests
        tests/track_draw_list_tests.cpp
    )

    target_link_libraries(nfsu_track_draw_list_tests
        PRIVATE nfsu_track_draw_list)
    nfsu_enable_warnings(nfsu_track_draw_list_tests)
    add_test(NAME nfsu_track_draw_list_tests COMMAND nfsu_track_draw_list_tests)

    # The track backend of the CPU reference renderer: the placement, the
    # automatic framing camera, and the frame one draw list produces. Its
    # fixtures go through the real parsers over byte images at absolute
    # offsets, so the vertex field order, the int16 instance matrix and the
    # material tiling rule are exercised rather than assumed.
    add_executable(nfsu_track_render_tests
        tests/track_render_tests.cpp
    )

    target_link_libraries(nfsu_track_render_tests PRIVATE nfsu_track_render nfsu_draw_commands)
    nfsu_enable_warnings(nfsu_track_render_tests)
    add_test(NAME nfsu_track_render_tests COMMAND nfsu_track_render_tests)

    # The cost table, the four gatherers and the budget check. It builds no
    # byte fixture and parses nothing: every function under test reads a
    # report struct and writes counters, so the inputs are hand-set reports
    # with a different value in every field, which is what makes a gatherer
    # reading the wrong source field produce the wrong number rather than
    # the right one by luck. The integration - that these counters equal
    # what the pipeline really costs - is the retail acceptance of
    # docs/TRACK_BUDGET.md, which needs the installation and is therefore
    # not a CTest entry.
    add_executable(nfsu_track_budget_tests
        tests/track_budget_tests.cpp
    )

    target_link_libraries(nfsu_track_budget_tests PRIVATE nfsu_track_budget)
    nfsu_enable_warnings(nfsu_track_budget_tests)
    add_test(NAME nfsu_track_budget_tests COMMAND nfsu_track_budget_tests)

    # The inspection layer: the free camera and its two moves, the
    # residency reason, the bounding-tree provenance and the three gate
    # verdicts. Its fixtures go through the real parsers over byte images
    # at absolute offsets, like the render tests beside it, and every
    # visibility answer it asserts is also compared against the one
    # cull_track_region reaches for the same frustum.
    add_executable(nfsu_track_probe_tests
        tests/track_probe_tests.cpp
    )

    target_link_libraries(nfsu_track_probe_tests PRIVATE nfsu_arg_path nfsu_track_probe)
    nfsu_enable_warnings(nfsu_track_probe_tests)
    add_test(NAME nfsu_track_probe_tests COMMAND nfsu_track_probe_tests)
    add_executable(nfsu_part_placement_tests
        tests/part_placement_tests.cpp
    )

    target_link_libraries(nfsu_part_placement_tests PRIVATE nfsu_core)
    nfsu_enable_warnings(nfsu_part_placement_tests)
    add_test(NAME nfsu_part_placement_tests COMMAND nfsu_part_placement_tests)

    # The track and event tables over synthetic chunk images: every decoded
    # field at its offset, every refusal at the offset it names, the
    # availability rule of 0x005A0FC0, and the JDLZ load path through a
    # literal-only blob. It also writes the fixture the race-events guards
    # drive the probe over.
    add_executable(nfsu_traffic_model_tests tests/traffic_model_tests.cpp)
    target_link_libraries(nfsu_traffic_model_tests PRIVATE nfsu_frontend nfsu_arg_path)
    nfsu_enable_warnings(nfsu_traffic_model_tests)

    add_executable(nfsu_race_event_tests
        tests/race_event_tests.cpp
    )

    target_link_libraries(nfsu_race_event_tests PRIVATE nfsu_arg_path nfsu_race_events)
    nfsu_enable_warnings(nfsu_race_event_tests)
    add_test(NAME nfsu_race_event_tests COMMAND nfsu_race_event_tests)

    # The whole-track layer over synthetic multi-section streams: a TRACKB
    # image carrying a streaming table and a zone container, and a stream
    # of several sections at their own offsets, parsed by the real parsers.
    # It also writes the fixture the track-whole guards drive the probe over.
    add_executable(nfsu_track_stream_tests
        tests/track_stream_tests.cpp
    )

    target_link_libraries(nfsu_track_stream_tests PRIVATE nfsu_arg_path nfsu_track_stream)
    nfsu_enable_warnings(nfsu_track_stream_tests)
    add_test(NAME nfsu_track_stream_tests COMMAND nfsu_track_stream_tests)
    set_tests_properties(nfsu_track_stream_tests PROPERTIES TIMEOUT 60)

    # The race route over synthetic TRACKB images: every decoded field at
    # its offset, every refusal, the spline and its arc length, the
    # coordinate, the boundaries, lap counting, the start/finish crossing, a
    # missed boundary, a reverse crossing, a path grazing a boundary and the
    # wrong way. It also writes the fixture the race-route guards drive the
    # probe over.
    add_executable(nfsu_race_route_tests
        tests/race_route_tests.cpp
    )

    target_link_libraries(nfsu_race_route_tests PRIVATE nfsu_arg_path nfsu_race_route nfsu_sha256)
    nfsu_enable_warnings(nfsu_race_route_tests)
    add_test(NAME nfsu_race_route_tests COMMAND nfsu_race_route_tests)
    set_tests_properties(nfsu_race_route_tests PROPERTIES TIMEOUT 60)

    add_executable(nfsu_body_skin_tests
        tests/body_skin_tests.cpp
    )

    target_link_libraries(nfsu_body_skin_tests PRIVATE nfsu_body_skin)
    nfsu_enable_warnings(nfsu_body_skin_tests)
    add_test(NAME nfsu_body_skin_tests COMMAND nfsu_body_skin_tests)

    add_executable(nfsu_skin_inputs_tests
        tests/skin_inputs_tests.cpp
    )

    target_link_libraries(nfsu_skin_inputs_tests PRIVATE nfsu_skin_inputs)
    nfsu_enable_warnings(nfsu_skin_inputs_tests)
    add_test(NAME nfsu_skin_inputs_tests COMMAND nfsu_skin_inputs_tests)

    add_executable(nfsu_runtime_skin_tests
        tests/runtime_skin_tests.cpp
    )

    target_link_libraries(nfsu_runtime_skin_tests
        PRIVATE nfsu_runtime_skin nfsu_texture_decode)
    nfsu_enable_warnings(nfsu_runtime_skin_tests)
    add_test(NAME nfsu_runtime_skin_tests COMMAND nfsu_runtime_skin_tests)

    # The inspection state, headlessly: the id table against frames the CPU
    # renderer actually produced, the camera under hostile input, the
    # commands, picking, the diagnostic views and the overlay text. It links
    # the window backend too, but only to check that it refuses what it
    # should; no test opens a window, which would wait for a person.
    add_executable(nfsu_inspect_tests
        tests/inspect_tests.cpp
    )

    target_link_libraries(nfsu_inspect_tests PRIVATE nfsu_inspect_window)
    nfsu_enable_warnings(nfsu_inspect_tests)
    add_test(NAME nfsu_inspect_tests COMMAND nfsu_inspect_tests)

    # The viewer refuses a --skin-dump that names the screenshot before it
    # reads an input or writes a byte, so the refusal can be exercised with
    # no input files at all. Two spellings of one path that does not exist
    # is the case that used to get through: the dump is written before the
    # render, so it would be published at the screenshot's path and the run
    # would then fail. The dot-relative spelling is the half that behaves
    # the same everywhere; the case-alias half depends on the filesystem and
    # is checked in nfsu_render_tests against a measured answer.
    add_test(NAME nfsu_viewer_dump_alias
        COMMAND nfsu_viewer missing_geometry.bin missing_textures.bin
                nfsu_dump_alias_probe.tga --skin-car PROBE
                --skin-dump ./nfsu_dump_alias_probe.tga
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    # PASS_REGULAR_EXPRESSION makes CTest ignore the exit code, so the
    # message alone would also pass for a viewer that printed the refusal
    # and then carried on. FAIL_REGULAR_EXPRESSION is checked first and
    # holds the other half: these are what the run prints once it gets past
    # the guard and starts reading the inputs that do not exist.
    set_tests_properties(nfsu_viewer_dump_alias PROPERTIES
        PASS_REGULAR_EXPRESSION "--skin-dump must differ from the output file"
        FAIL_REGULAR_EXPRESSION "failed to read file size;no valid meshes")

    # The two stock-car usage guards, both decided before any file is
    # opened, so they need no inputs at all. A --stock-* option without
    # --stock-car would otherwise be silently ignored, and a mesh selector
    # with --stock-car would ask for two profiles in one frame. The
    # FAIL_REGULAR_EXPRESSION half is what a run prints once it gets past
    # the guard and starts reading the inputs that do not exist, so a
    # viewer that printed the refusal and carried on would still fail.
    add_test(NAME nfsu_viewer_stock_needs_car
        COMMAND nfsu_viewer missing_geometry.bin missing_textures.bin
                nfsu_stock_guard_probe.tga --place-wheels
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_viewer_stock_needs_car PROPERTIES
        PASS_REGULAR_EXPRESSION "--place-wheels need --stock-car NAME"
        FAIL_REGULAR_EXPRESSION "failed to read file size;no valid meshes")

    add_test(NAME nfsu_viewer_stock_excludes_selectors
        COMMAND nfsu_viewer missing_geometry.bin missing_textures.bin
                nfsu_stock_guard_probe.tga --stock-car 240SX
                --stock-parts missing_globalb.bun --mesh-index 0
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_viewer_stock_excludes_selectors PROPERTIES
        PASS_REGULAR_EXPRESSION "cannot be combined with --mesh-index"
        FAIL_REGULAR_EXPRESSION "failed to read file size;no valid meshes")

    # The two `track-render` output guards, both decided before any input is
    # opened, so they need no inputs at all. They are the only tests that run
    # that command's body: like every other nfsu_probe command, the rest of it
    # is exercised only by the read-only retail acceptance in
    # docs/TRACK_RENDER.md. What they pin is the half that must never regress
    # quietly - the command writes a file, and a missing or replaced output is
    # data loss rather than a wrong number.
    #
    # The FAIL_REGULAR_EXPRESSION half is what a run prints once it is past
    # the guard and reading the inputs that are not there, so a command that
    # printed the refusal and carried on would still fail.
    add_test(NAME nfsu_probe_track_render_needs_out
        COMMAND nfsu_probe track-render missing_stream.bun 0 16 0 16
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_probe_track_render_needs_out PROPERTIES
        PASS_REGULAR_EXPRESSION "--out <FILE> is required"
        FAIL_REGULAR_EXPRESSION "failed to read file size")

    # $<TARGET_FILE:nfsu_probe> is passed as the output path on purpose: it
    # is a file that certainly exists next to the working directory, so the
    # refusal is about the target already being there and not about a path
    # the test had to create.
    add_test(NAME nfsu_probe_track_render_keeps_its_output
        COMMAND nfsu_probe track-render missing_stream.bun 0 16 0 16
                --out $<TARGET_FILE:nfsu_probe>
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_probe_track_render_keeps_its_output PROPERTIES
        PASS_REGULAR_EXPRESSION "already exists; this command never replaces a file"
        FAIL_REGULAR_EXPRESSION "failed to read file size")

    # What track-render refuses, what it writes and what it exits with, over
    # 36 cases that need no input files. It is a script rather than more
    # add_test entries because PASS_REGULAR_EXPRESSION makes CTest ignore the
    # exit status, and the status is half of what is pinned here: the command
    # survivor that mattered most turned a failing run into exit 0, which
    # changes no printed byte. tests/track_render_guards.cmake says why it
    # exists and what each case is for.
    add_test(NAME nfsu_probe_track_render_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_render_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # The same for track-budget, for the same reason and with one more: this
    # command's exit 4 and exit 3 differ in a single printed line and mean
    # opposite things about a budget, so a property that ignored the status
    # would leave the verdict itself untested.
    # tests/track_budget_guards.cmake says what each case is for and names
    # the one exit no case there can reach.
    add_test(NAME nfsu_probe_track_budget_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_budget_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # The same treatment for `track-probe`, which is the command the render
    # guards' own header argues every probe command deserves: 123 cases, each
    # asserting the exact exit status and the diagnostic. track-probe writes
    # no file, so the output rules of the render script have no counterpart
    # here and the exit status carries the whole machine-readable contract.
    #
    # 80 of them need no input files, which is what tests/track_render_
    # guards.cmake can do. The other 43 drive the command over a fixture
    # nfsu_track_probe_tests writes on request - the same bytes its own
    # cases parse, at the same absolute offsets - because the listing limit,
    # the per-instance block and every total that is non-zero only over a
    # real region are unreachable without one. That is the gap the render
    # guards document and could not close, and it is why TESTS is passed in
    # beside PROBE.
    add_test(NAME nfsu_probe_track_probe_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_track_probe_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_probe_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # What `race-events` refuses and exits with when it has no input at all,
    # and what it prints and exits with over the three fixture files
    # nfsu_race_event_tests writes on request: the whole listing, the
    # Underground order lines, and the refusal of a race that names a track
    # the track table does not hold. tests/race_events_guards.cmake says
    # what each case is for.
    add_test(NAME nfsu_probe_race_events_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_race_event_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_events_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # What `track-whole` refuses, prints and exits with: every refusal with
    # no input at all, and the whole listing over the synthetic stream
    # nfsu_track_stream_tests writes on request. tests/track_whole_guards.cmake
    # says what each case is for.
    add_test(NAME nfsu_probe_track_whole_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_track_stream_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_whole_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_probe_track_whole_guards PROPERTIES TIMEOUT 60)

    # What `race-route` refuses and exits with, and what it prints over a
    # synthetic TRACKB bundle nfsu_race_route_tests writes on request beside
    # the race-events fixture pair: the route listing, a replayed path file,
    # the built-in drives, every malformed path line refused, and three
    # bundles of absurd numbers refused rather than replayed forever.
    # tests/race_route_guards.cmake says what each case is for.
    add_test(NAME nfsu_probe_race_route_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_race_route_tests>
                -DEVENT_TESTS=$<TARGET_FILE:nfsu_race_event_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_route_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_probe_race_route_guards PROPERTIES TIMEOUT 60)
    # nfsu_probe registers a command in one place, and print_usage() composes
    # the usage line out of the name main() dispatches on. This reads the
    # command inventory back out of three independent places - the kCommands
    # table in the source, the built program's usage text, and the README's
    # run lines - and requires all three to be the same set, so a command
    # added to one of them alone is named as missing from the others. It then
    # checks the shape of main(), because a command dispatched from anywhere
    # else is missing from all three inventories at once and leaves them
    # agreeing. That second half catches the accident it was built for - a
    # handler merged into main() after the dispatch loop - and is not an
    # adversarial barrier; tests/usage_commands.cmake names the shapes that
    # get past it.
    add_test(NAME nfsu_probe_usage_commands
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp
                -DREADME=${CMAKE_CURRENT_SOURCE_DIR}/README.md
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/usage_commands.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # What both programs do with a path argument that is not plain ASCII:
    # the exit status, the diagnostic, and the absence of the terminate
    # that issue #87 reported. A unit test cannot reach any of those three,
    # because the defect was an exception escaping main().
    add_test(NAME nfsu_path_arguments
        COMMAND ${CMAKE_COMMAND} -DVIEWER=$<TARGET_FILE:nfsu_viewer>
                -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DMAIN_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp
                -DVIEWER_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/src/viewer_main.cpp
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/path_arguments.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # A hung test is killed and reported as a failure.
    set_tests_properties(
        nfsu_arg_path_tests nfsu_path_arguments
        nfsu_chunk_tests nfsu_geometry_tests nfsu_texture_tests
        nfsu_render_tests nfsu_scene_tests nfsu_car_parts_tests
        nfsu_track_tests nfsu_track_object_tests
        nfsu_track_visibility_tests nfsu_track_zone_tests
        nfsu_track_draw_list_tests nfsu_track_render_tests
        nfsu_track_budget_tests nfsu_track_probe_tests
        nfsu_part_placement_tests nfsu_race_event_tests nfsu_body_skin_tests
        nfsu_stock_scene_tests
        nfsu_skin_inputs_tests nfsu_runtime_skin_tests nfsu_inspect_tests
        nfsu_viewer_dump_alias nfsu_viewer_stock_needs_car
        nfsu_viewer_stock_excludes_selectors nfsu_probe_usage_commands
        nfsu_probe_track_render_needs_out
        nfsu_probe_track_render_keeps_its_output
        nfsu_probe_track_render_guards
        nfsu_probe_track_budget_guards
        nfsu_probe_track_probe_guards
        nfsu_probe_race_events_guards
        PROPERTIES TIMEOUT 60)
endif()

# ---------------------------------------------------------------------------
# The platform services boundary and controller input
# ---------------------------------------------------------------------------
#
# docs/PLATFORM_SERVICES.md and docs/INPUT.md. Appended below everything
# above rather than interleaved with it: the libraries above are unchanged
# except where a call here adds a source or a link to one of them, and each
# of those calls says why.
#
# The controller model, nfsu_input, and the camera it drives,
# nfsu_input_camera, were declared in this block until issue #148 moved
# them, as they were and with nfsu_inspect's floating-point options, into
# cmake/car_libraries.cmake, which the console builds too.

# The six service interfaces - filesystem, input, timing, logging, lifecycle
# and display - and the code written against them alone. It links nfsu_input
# because the input service reports controllers as its frames.
add_library(nfsu_platform
    src/platform.cpp
)

target_link_libraries(nfsu_platform PUBLIC nfsu_input)
nfsu_enable_warnings(nfsu_platform)

# Deterministic implementations of the six, which the tests drive. They read
# no clock, no environment and no file.
add_library(nfsu_platform_fakes
    src/platform_fakes.cpp
)

target_link_libraries(nfsu_platform_fakes PUBLIC nfsu_platform)
nfsu_enable_warnings(nfsu_platform_fakes)

# The desktop timing and logging services: the steady clock and a stream.
# Platform code, because it reads the machine's clock; the window's three
# services are the Win32 backend, and the filesystem one is nfsu_arg_path.
add_library(nfsu_platform_desktop
    src/platform_desktop.cpp
)

target_link_libraries(nfsu_platform_desktop PUBLIC nfsu_platform)
nfsu_enable_warnings(nfsu_platform_desktop)

# Read-only desktop research executable; not part of the race application.
add_executable(nfsu_frame_budget_probe tools/frame_budget_probe.cpp)
target_link_libraries(nfsu_frame_budget_probe PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_platform_desktop)
add_executable(nfsu_texture_filter_compare src/texture_filter_compare_main.cpp)
target_link_libraries(nfsu_texture_filter_compare PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_frame_compare nfsu_track_render nfsu_arg_path)
nfsu_enable_warnings(nfsu_texture_filter_compare)
if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_texture_filter_output_guards
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/texture_filter_output_guards.py
                --compare $<TARGET_FILE:nfsu_texture_filter_compare>
                --work ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(nfsu_texture_filter_output_guards PROPERTIES TIMEOUT 60)
endif()
nfsu_enable_warnings(nfsu_frame_budget_probe)
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # The probe replaces new/delete; DLL allocator calls cannot interpose them.
    target_link_options(nfsu_frame_budget_probe PRIVATE -static-libstdc++ -static-libgcc)
endif()

# Read-only issue #227 sky fragment accounting; not part of the race application.
add_executable(nfsu_sky_fragment_probe tools/sky_fragment_probe.cpp)
target_link_libraries(nfsu_sky_fragment_probe PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_platform_desktop)
nfsu_enable_warnings(nfsu_sky_fragment_probe)
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(nfsu_sky_fragment_probe PRIVATE -static-libstdc++ -static-libgcc)
endif()

# The argument conversion is the desktop filesystem service: its three free
# functions now go through the FileSystemService it implements, and the
# argument loop they share moved into nfsu_platform unchanged.
target_link_libraries(nfsu_arg_path PUBLIC nfsu_platform)

# The inspection session: everything the window procedure decided that is
# not a window, now compiled on every platform beside the arithmetic in
# src/inspect_window_common.cpp, and the frame loop a console backend runs.
# The window backend chosen above implements three of the services it is
# driven through.
target_sources(nfsu_inspect_window PRIVATE src/inspect_session.cpp)
target_link_libraries(nfsu_inspect_window PUBLIC nfsu_platform nfsu_input_camera)

# Which libraries promise to call no operating system. The neutrality gate
# below reads every source of each of these and fails, by file, line and
# symbol, on a platform header, a platform call, a platform macro test or a
# clock read. The list is taken from the comments above and in
# cmake/car_libraries.cmake, not invented:
# nfsu_core knows no operating system (nfsu_arg_path's comment), nfsu_scene
# is backend-neutral, nfsu_track's parsers use only nfsu_core, the track
# layers above them decode and open nothing, nfsu_stock_scene reads no
# files, nfsu_body_skin depends on nothing but the standard library and the
# two skin layers above it parse and draw nothing of their own, and
# nfsu_inspect opens no window and calls no operating system. nfsu_image is
# a TGA encoder over a std::ostream. nfsu_inspect_window is in it for its
# neutral files; its one window backend is exempted by name below.
# nfsu_memory depends on nothing but the standard library (its own comment
# above), and nfsu_gpu_upload calls no deko3d function and reads only the
# scene and draw-list types below it, so both joined this list when they
# merged in from main. nfsu_track_budget does no floating-point arithmetic and
# reads no clock (its own comment above); it links nfsu_track_render and
# calls no operating system function of its own. The three libraries issue
# #141 added for the Switch application are neutral by their comments in
# cmake/car_libraries.cmake: nfsu_sha256 and nfsu_screen_text use nothing but
# the standard library, and nfsu_stock_frame reads its inputs with
# std::ifstream, as nfsu_core's loaders do, and reads no clock - the
# application times it from outside. nfsu_race_events (issue #155) decodes
# two tables with nothing but the standard library and nfsu_core's JDLZ
# decoder, and its loaders read with std::ifstream as nfsu_core's do.
# nfsu_stock_view, which issue #148 added, is the control table and camera
# session of that application over nfsu_input_camera and nfsu_render; it
# reads no clock either, because a controller frame carries its own time.
# nfsu_car_assets (issue #315, cmake/car_libraries.cmake) resolves a car
# type name through nfsu_core's table loader - std::ifstream, no clock - and
# nothing else.
set(NFSU_NEUTRAL_LIBRARIES
    nfsu_lan nfsu_lan_scene
    nfsu_track_reflections nfsu_drift
    nfsu_image nfsu_core nfsu_scene nfsu_track nfsu_track_visibility
    nfsu_track_zones nfsu_track_draw_list nfsu_track_render nfsu_track_probe
    nfsu_track_budget nfsu_race_events
    nfsu_stock_scene
    nfsu_texture_decode nfsu_body_skin nfsu_skin_inputs nfsu_runtime_skin
    nfsu_inspect nfsu_inspect_window nfsu_input nfsu_platform
    nfsu_platform_fakes nfsu_input_camera nfsu_memory nfsu_gpu_upload nfsu_draw_commands
    nfsu_sha256 nfsu_car_assets nfsu_stock_frame nfsu_screen_text nfsu_stock_view
    nfsu_frame_compare nfsu_audio nfsu_audio_playback nfsu_frontend_sfx nfsu_race_audio nfsu_frontend)
# nfsu_race_route (issue #61) decodes a TRACKB bundle with nothing but the
# standard library, nfsu_core's JDLZ decoder and nfsu_track_zones' polygon
# test, reads with std::ifstream as nfsu_core's loaders do, and reads no
# clock: a replay step carries its own duration.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_race_route)

# The libraries that are platform code on purpose, and are not read:
# nfsu_arg_path decodes arguments with the Windows API, nfsu_render's frame
# writer creates and publishes files with CreateFileW or open() and link(),
# nfsu_texture_export's export helpers (issue #139, split out of nfsu_core)
# call fs::remove, fs::rename and fs::create_directories to write, roll back
# and clean up the files a texture export asks for, and nfsu_platform_desktop
# reads the steady clock. nfsu_det_sqrt (issue #165, cmake/car_libraries.cmake)
# calls no operating system either, but its source picks an intrinsic header
# and an inline-asm path by architecture - <emmintrin.h> is neither a C or
# C++ standard header nor this project's - which the include rule below
# cannot tell apart from a platform header, and is not asked to: the rule is
# deliberately an allowlist rather than a denylist of platform headers (see
# its own comment below), so anything outside the allowed standard headers
# and this project's own is platform code by that rule alone. docs/
# PLATFORM_SERVICES.md says what would move each one behind a service.
# nfsu_audio_output owns waveOut or audout and its callback thread. Audio
# device lifetime and buffer submission are platform services separate from
# the existing input/file/render facade in include/nfsu/platform.h.
# Startup media streaming/player owns file streams and cooperative real-time
# device-clock polling/sleep pacing through audio::Output. It is application
# playback rather than a deterministic simulation service in platform.h.
# Frontend music owns device-clock pacing and cooperative fade/drain waits.
# nfsu_career_save owns save-slot directory creation and filesystem writes.
# LanSocket owns Winsock/BSD lifecycle and datagrams. platform.h has no
# network service; this scoped adapter is the OS boundary for pure LAN policy.
set(NFSU_PLATFORM_LIBRARIES nfsu_lan_socket nfsu_career_save nfsu_arg_path nfsu_render nfsu_texture_export nfsu_platform_desktop nfsu_det_sqrt nfsu_audio_output nfsu_intro_movie nfsu_frontend_music)

# Sources of a neutral library that are platform code on purpose: the one
# window backend. src/texture.cpp used to be exempted here too, whole, for
# its texture-export helpers (remove_created, rollback_created_files,
# export_textures), which genuinely touch the filesystem - fs::remove,
# fs::rename, fs::create_directories - to clean up and write the files a
# caller asked for. Issue #139 moved those helpers into
# src/texture_export.cpp and the nfsu_texture_export library above
# (NFSU_PLATFORM_LIBRARIES), so src/texture.cpp holds only the texture
# decoder now and the gate reads it again.
set(NFSU_PLATFORM_SOURCES src/inspect_window_win32.cpp)

# Neutral as well: nfsu_track_stream (issue #156) reads its files with
# std::ifstream, as nfsu_core's loaders do, and reads no clock; its own
# comment above says so.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_track_stream)

# Every library target and each neutral one's sources, written for the gate
# once the whole directory has been read, so that a library added anywhere
# in this file - above this block or below it - is in the list the gate
# classifies. A library in neither list fails the gate by name.
function(nfsu_write_neutrality_manifest)
    get_directory_property(targets DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                           BUILDSYSTEM_TARGETS)
    set(manifest "")
    foreach(target IN LISTS targets)
        get_target_property(type ${target} TYPE)
        if(type MATCHES "LIBRARY$")
            string(APPEND manifest "library ${target}\n")
        endif()
    endforeach()
    foreach(target IN LISTS NFSU_NEUTRAL_LIBRARIES)
        string(APPEND manifest
               "neutral ${target} $<JOIN:$<TARGET_PROPERTY:${target},SOURCES>,|>\n")
    endforeach()
    foreach(target IN LISTS NFSU_PLATFORM_LIBRARIES)
        string(APPEND manifest "platform ${target}\n")
    endforeach()
    foreach(source IN LISTS NFSU_PLATFORM_SOURCES)
        string(APPEND manifest "exempt ${source}\n")
    endforeach()
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/nfsu_platform_neutrality.txt
         CONTENT "${manifest}")
endfunction()
cmake_language(DEFER CALL nfsu_write_neutrality_manifest)

if(NFSU_BUILD_TESTS)
    # The controller model and its camera, from recorded frames: the dead
    # zone edges, the remapping refusals, connect and disconnect, conflicts,
    # a stick pinned at its extreme, and a scripted session replayed to a
    # camera that is pinned byte for byte.
    add_executable(nfsu_input_tests
        tests/input_tests.cpp
    )

    target_link_libraries(nfsu_input_tests PRIVATE nfsu_input_camera)
    nfsu_enable_warnings(nfsu_input_tests)
    add_test(NAME nfsu_input_tests COMMAND nfsu_input_tests)

    # The session the window procedure used to be, driven through the fakes:
    # drags, clicks, the wheel, keys, resizes, a lost capture and failed
    # renders, then the frame loop with a controller. Also the neutral
    # filesystem helpers and the desktop clock and log.
    add_executable(nfsu_platform_tests
        tests/platform_tests.cpp
    )

    target_link_libraries(nfsu_platform_tests
        PRIVATE nfsu_inspect_window nfsu_platform_fakes nfsu_platform_desktop
                nfsu_arg_path)
    nfsu_enable_warnings(nfsu_platform_tests)
    add_test(NAME nfsu_platform_tests COMMAND nfsu_platform_tests)

    # The neutrality gate. It reads sources, not binaries, so it needs no
    # build to have succeeded; tests/platform_neutrality.cmake says what each
    # rule catches and what none of them can.
    add_test(NAME nfsu_platform_neutrality
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DMANIFEST=${CMAKE_CURRENT_BINARY_DIR}/nfsu_platform_neutrality.txt
                -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/platform_neutrality.cmake)

    set_tests_properties(
        nfsu_input_tests nfsu_platform_tests nfsu_platform_neutrality
        PROPERTIES TIMEOUT 60)
    # The source tokenizer also inspects embedded ASCII asset data. Avoid
    # competing with this batch's CPU-heavy retail replays without relaxing
    # its checks or timeout.
    set_tests_properties(nfsu_platform_neutrality PROPERTIES RUN_SERIAL TRUE)
endif()

# Memory arenas and GPU upload bookkeeping for the Switch renderer, issues #52
# and #50. Appended as one block, after the existing tests, so that the lists
# above are not reordered.
#



if(NFSU_BUILD_TESTS)
    # The arenas alone: exact refusal boundaries, the fragmentation figures
    # against an independent model, and thousands of load and release cycles
    # that must end where they started.
    add_executable(nfsu_memory_arena_tests
        tests/memory_arena_tests.cpp
    )

    target_link_libraries(nfsu_memory_arena_tests PRIVATE nfsu_memory)
    nfsu_enable_warnings(nfsu_memory_arena_tests)
    add_test(NAME nfsu_memory_arena_tests COMMAND nfsu_memory_arena_tests)

    # The tables over scenes built by the real preparation code, the format
    # gate against the real decoder, and the ledger's lifetime rules. It links
    # nfsu_runtime_skin to bind a generated skin the way the viewer does, and
    # nfsu_texture_decode for decode_level.
    add_executable(nfsu_gpu_upload_tests
        tests/gpu_upload_tests.cpp
    )

    target_link_libraries(nfsu_gpu_upload_tests
        PRIVATE nfsu_draw_commands nfsu_track_render nfsu_runtime_skin nfsu_texture_decode)
    nfsu_enable_warnings(nfsu_gpu_upload_tests)
    add_test(NAME nfsu_gpu_upload_tests COMMAND nfsu_gpu_upload_tests)

    add_executable(nfsu_draw_execution_tests tests/draw_execution_tests.cpp)
    target_link_libraries(nfsu_draw_execution_tests PRIVATE nfsu_draw_commands)
    nfsu_enable_warnings(nfsu_draw_execution_tests)
    add_test(NAME nfsu_draw_execution_tests COMMAND nfsu_draw_execution_tests)

    # A hung test is killed and reported as a failure, as above.
    set_tests_properties(nfsu_memory_arena_tests nfsu_gpu_upload_tests
        PROPERTIES TIMEOUT 60)
endif()

# The shader pipeline's checks that need no Switch SDK. The manifests in
# shaders/ state each program's interface; docs/SHADER_PIPELINE.md says what
# every check catches and what none of them can. The check against the
# compiled shaders needs uam and runs in the Switch build, in switch/.
if(NFSU_BUILD_TESTS)

    # The manifests against what no shader carries: the C++ vertex structs
    # the buffers are uploaded from, and the state combinations the CPU
    # reference renderer can give each kind of draw.
    add_executable(nfsu_shader_manifest_tests
        tests/shader_manifest_tests.cpp
        ${NFSU_SHADER_MANIFEST_HEADER}
    )

    target_include_directories(nfsu_shader_manifest_tests
        PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
    target_link_libraries(nfsu_shader_manifest_tests PRIVATE nfsu_track_render)
    nfsu_enable_warnings(nfsu_shader_manifest_tests)
    add_test(NAME nfsu_shader_manifest_tests COMMAND nfsu_shader_manifest_tests)

    # Every manifest against the GLSL of its two stages, and then the same
    # check over copies with one thing changed, each of which must fail with
    # the finding that names it, or pass where uam reads the change the same
    # way.
    add_test(NAME nfsu_shader_source_guards
        COMMAND ${CMAKE_COMMAND}
                -DCHECKER=${CMAKE_CURRENT_SOURCE_DIR}/cmake/shader_manifest.cmake
                -DSHADERS=${CMAKE_CURRENT_SOURCE_DIR}/shaders
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_source_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # The Switch configure's SDK diagnostics, against SDK trees that each
    # lack one piece. It needs no SDK: every case stops before a compiler is
    # looked for.
    add_test(NAME nfsu_switch_toolchain_diagnostics
        COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                "-DGENERATOR=${CMAKE_GENERATOR}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/switch_toolchain_diagnostics.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # tests/switch_nro_check.cmake against a synthetic NRO built from the
    # review's real measurements, and against each header corruption it
    # names, because this machine has no Switch SDK and so never runs the
    # checker against a real build-switch output otherwise. A compiled
    # program, not a CMake script, writes the fixtures: it needs binary
    # content with NUL bytes in it, which CMake's own string(ASCII 0 ...)
    # refuses to produce. It only writes files - no process spawning, and no
    # platform #ifdef - so its own ctest entry is a self-check of the write
    # path (every fixture appears, and a second write refuses to overwrite
    # the first). tests/switch_nro_synthetic_guards.cmake is the CMake
    # script that runs it, then runs the checker against what it wrote and
    # asserts every verdict (review comment 2942, R2): this file used to run
    # the checker itself with the Win32 process-launch API under _WIN32 and
    # the POSIX pair of process-launch calls under #else, and the #else half
    # had never been built anywhere this branch was developed.
    add_executable(nfsu_switch_nro_synthetic_tests
        tests/switch_nro_synthetic_tests.cpp
    )
    target_link_libraries(nfsu_switch_nro_synthetic_tests PRIVATE nfsu_arg_path)
    nfsu_enable_warnings(nfsu_switch_nro_synthetic_tests)
    add_test(NAME nfsu_switch_nro_synthetic_tests
        COMMAND nfsu_switch_nro_synthetic_tests)

    add_test(NAME nfsu_switch_nro_synthetic_guards
        COMMAND ${CMAKE_COMMAND}
                -DWRITER=$<TARGET_FILE:nfsu_switch_nro_synthetic_tests>
                -DCHECKER=${CMAKE_CURRENT_SOURCE_DIR}/tests/switch_nro_check.cmake
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/switch_nro_synthetic_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(
        nfsu_shader_manifest_tests nfsu_shader_source_guards
        nfsu_switch_toolchain_diagnostics nfsu_switch_nro_synthetic_tests
        nfsu_switch_nro_synthetic_guards
        PROPERTIES TIMEOUT 60)
endif()

# The stock-car frame the Switch application shows, and the three libraries
# issue #141 added for it (cmake/car_libraries.cmake), tested here because
# the console cannot run a test. Appended as one block, after the existing
# tests, so that the lists above are not reordered.
if(NFSU_BUILD_TESTS)
    # FIPS 180-2's published examples, the padding boundaries against an
    # independent implementation, and any split of a message across updates.
    add_executable(nfsu_sha256_tests
        tests/sha256_tests.cpp
    )

    target_link_libraries(nfsu_sha256_tests PRIVATE nfsu_sha256)
    nfsu_enable_warnings(nfsu_sha256_tests)
    add_test(NAME nfsu_sha256_tests COMMAND nfsu_sha256_tests)

    # The font table, the pixels one glyph and a scaled glyph put down, the
    # clipping at every edge of an image whose rows are padded, and wrapping.
    add_executable(nfsu_screen_text_tests
        tests/screen_text_tests.cpp
    )

    target_link_libraries(nfsu_screen_text_tests PRIVATE nfsu_screen_text)
    nfsu_enable_warnings(nfsu_screen_text_tests)
    add_test(NAME nfsu_screen_text_tests COMMAND nfsu_screen_text_tests)

    # The application's four calls over six synthetic files in the game's
    # layout: the whole frame, each input missing in turn, each one damaged
    # three ways, the report lines and the encoding against the file
    # write_frame_tga writes. It links nfsu_arg_path for its --frame and
    # --write-fixture modes, which take a path on the command line. Since
    # issue #148 also the painted frame and the console's controller
    # session (nfsu_stock_view): the button mapping, the control table, the
    # default-camera check and a recorded session over the synthetic car.
    add_executable(nfsu_stock_frame_tests
        tests/stock_frame_tests.cpp
    )

    target_link_libraries(nfsu_stock_frame_tests
        PRIVATE nfsu_stock_frame nfsu_stock_view nfsu_arg_path)
    nfsu_enable_warnings(nfsu_stock_frame_tests)
    add_test(NAME nfsu_stock_frame_tests COMMAND nfsu_stock_frame_tests)

    # The same synthetic files rendered by nfsu_viewer with the pinned
    # stock-car command and by the application's path, which must agree on
    # every byte of the frame and every line of the render report; then the
    # same for the painted command (issue #148).
    # tests/stock_frame_viewer_match.cmake says what else it requires.
    add_test(NAME nfsu_stock_frame_viewer_match
        COMMAND ${CMAKE_COMMAND} -DVIEWER=$<TARGET_FILE:nfsu_viewer>
                -DTESTS=$<TARGET_FILE:nfsu_stock_frame_tests>
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/nfsu_stock_frame_viewer_match
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/stock_frame_viewer_match.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # The three retail tuned frame pins, nfsu_tuned_frame_retail, are
    # registered with the other retail checks at the end of this file
    # (issue #233).

    set_tests_properties(
        nfsu_sha256_tests nfsu_screen_text_tests nfsu_stock_frame_tests
        nfsu_stock_frame_viewer_match
        PROPERTIES TIMEOUT 60)
endif()

# ---------------------------------------------------------------------------
# Data-driven car selection over the retail car type table (issue #315)
# ---------------------------------------------------------------------------
#
# Appended as its own block. The unit half (refusals, path derivation, the
# reader's misuse guard) runs in every desktop build; the retail half is
# registered with the other retail checks at the end of this file as
# nfsu_car_selection_retail and drives the whole playable inventory.
if(NFSU_BUILD_TESTS)
    add_executable(nfsu_car_selection_tests
        tests/car_selection_tests.cpp
    )

    target_link_libraries(nfsu_car_selection_tests
        PRIVATE nfsu_stock_frame nfsu_stock_view nfsu_race_session nfsu_race_run
                nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_car_selection_tests)
    add_test(NAME nfsu_car_selection_tests COMMAND nfsu_car_selection_tests)
    set_tests_properties(nfsu_car_selection_tests PROPERTIES TIMEOUT 120)

    add_executable(nfsu_lamp_variants_check tools/lamp_variants_check.cpp)
    target_link_libraries(nfsu_lamp_variants_check PRIVATE
        nfsu_frontend nfsu_race_run nfsu_stock_view nfsu_arg_path)
    nfsu_enable_warnings(nfsu_lamp_variants_check)

    # The free-driving Eddie Skyline: the FE_SKYLINE preset through the menu
    # and dressed-race paths, their mechanical comparison, the stock
    # substitution and unresolved-material regressions, and the Switch race
    # load with the dress beside a live frontend scene. The unit half holds
    # the dress misuse refusals, which run before any file is read.
    add_executable(nfsu_freeride_skyline_tests
        tests/freeride_skyline_tests.cpp
    )

    target_link_libraries(nfsu_freeride_skyline_tests
        PRIVATE nfsu_frontend nfsu_race_run nfsu_race_session nfsu_stock_frame
                nfsu_posix_file_system nfsu_arg_path nfsu_sha256)
    nfsu_enable_warnings(nfsu_freeride_skyline_tests)
    add_test(NAME nfsu_freeride_skyline_tests COMMAND nfsu_freeride_skyline_tests)
    set_tests_properties(nfsu_freeride_skyline_tests PROPERTIES TIMEOUT 180)
endif()

if(NFSU_BUILD_TESTS)
    add_executable(nfsu_draw_commands_retail tests/draw_commands_retail.cpp)
    target_link_libraries(nfsu_draw_commands_retail
        PRIVATE nfsu_draw_commands nfsu_stock_frame nfsu_arg_path)
    nfsu_enable_warnings(nfsu_draw_commands_retail)
endif()

# ---------------------------------------------------------------------------
# Whole-track collision and its contact queries (issue #158)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered. The static collision of a whole race track loaded once, with its
# memory placed against the arena plan of issue #52, and the bounded point
# and segment contact queries issue #60 needs, with the units, normals and
# coordinate conversion that issue asks for. It reads the collision
# nfsu_track already decodes; see docs/TRACK_COLLISION.md, "The whole
# circuit". The library itself, nfsu_track_contact, is declared in
# cmake/vehicle_track_libraries.cmake since issue
# #60, because the vehicle's step on the console queries it; this block
# keeps what only the desktop has.

# Neutral: it decodes nothing of its own, reads files only through
# load_track_collision's std::ifstream, calls no operating system function and
# reads no clock. Appended to the list rather than written into it, for the
# reason this block is appended at all; the manifest is written once the whole
# directory has been read, so it sees this.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_track_contact)

# `track-contact` loads a whole track through it, and places the load in the
# Switch arena plan, which switch_memory_budget() in nfsu_gpu_upload builds.
target_link_libraries(nfsu_probe PRIVATE nfsu_track_contact nfsu_gpu_upload)

if(NFSU_BUILD_TESTS)
    # Synthetic images of four separate sections of track: the triangle table,
    # road and wall, point and segment contacts and their normals, a query
    # inside one section against the same query over that section alone, the
    # refusals and caps, the memory plan and the coordinate map. It links
    # nfsu_arg_path for its --write-fixture mode, which takes paths on the
    # command line.
    add_executable(nfsu_track_contact_tests
        tests/track_contact_tests.cpp
    )

    target_link_libraries(nfsu_track_contact_tests PRIVATE nfsu_track_contact nfsu_arg_path)
    nfsu_enable_warnings(nfsu_track_contact_tests)
    add_test(NAME nfsu_track_contact_tests COMMAND nfsu_track_contact_tests)

    # What `track-contact` refuses, prints and exits with, over the fixture
    # the tests above write on request. A script for the reason
    # tests/track_render_guards.cmake gives: the exit status is half of what
    # is pinned, and PASS_REGULAR_EXPRESSION would ignore it.
    add_test(NAME nfsu_probe_track_contact_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_track_contact_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_contact_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_track_contact_tests nfsu_probe_track_contact_guards
        PROPERTIES TIMEOUT 60)
endif()

# Section residency along a path (issue #157). nfsu_track_residency is
# declared for both configures in cmake/residency_libraries.cmake, with its
# floating-point options; on the desktop it also links nfsu_track_stream,
# whose table lookup and zone test it calls. It reads no file and no clock
# and calls no library mathematics, so it is neutral. See
# docs/TRACK_STREAMING.md.
target_link_libraries(nfsu_track_residency PUBLIC nfsu_track_stream)
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_track_residency)

# `track-stream-path` is the one command that needs it; linked on its own
# line, as nfsu_track_stream is, so the lists above stay as they were.
target_link_libraries(nfsu_probe PRIVATE nfsu_track_residency)

if(NFSU_BUILD_TESTS)
    # The streamer over synthetic zone graphs: entering, leaving and
    # revisiting a zone, the start set, the look-ahead, the three-sample
    # commit, a request that does not fit, the release order and the
    # sequence hash, plus the path format and its sampling.
    add_executable(nfsu_track_residency_tests
        tests/track_residency_tests.cpp
    )

    target_link_libraries(nfsu_track_residency_tests PRIVATE nfsu_track_residency)
    nfsu_enable_warnings(nfsu_track_residency_tests)
    add_test(NAME nfsu_track_residency_tests COMMAND nfsu_track_residency_tests)

    # What `track-stream-path` refuses, prints and exits with: every refusal
    # with no input at all, and whole runs over the synthetic stream
    # nfsu_track_stream_tests writes on request, frames included.
    # tests/track_stream_path_guards.cmake says what each case is for.
    add_test(NAME nfsu_probe_track_stream_path_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_track_stream_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/track_stream_path_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_track_residency_tests
        nfsu_probe_track_stream_path_guards
        PROPERTIES TIMEOUT 120)
endif()

# ---------------------------------------------------------------------------
# Retail assets: the manifest, the check and the console's file system
# (issue #47)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered. Both libraries are declared in cmake/asset_libraries.cmake for
# both configures; this block adds what only the desktop has - the probe's
# link, the classification and the tests. See docs/SWITCH_ASSETS.md.
#
# nfsu_assets is neutral: it reaches files only through the FileSystemService
# it is handed and reads no clock (its own comment in that file).
# nfsu_posix_file_system is platform code on purpose: it calls opendir,
# readdir, closedir and stat, which is what the console's service is.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_assets)
list(APPEND NFSU_PLATFORM_LIBRARIES nfsu_posix_file_system)

# `asset-check` runs the check against a directory through the desktop
# service; linked on its own line so the lists above stay as they were.
target_link_libraries(nfsu_probe PRIVATE nfsu_assets)

if(NFSU_BUILD_TESTS)
    # The manifests against the files the other layers name, the naming
    # rule, every classification over a fake file system and over real
    # directories through both services, the bounds of every read, the
    # config file and the console's whole report. It links nfsu_stock_frame
    # and nfsu_race_events only to compare their file names with the sets.
    add_executable(nfsu_asset_tests
        tests/asset_tests.cpp
    )

    target_link_libraries(nfsu_asset_tests
        PRIVATE nfsu_assets nfsu_platform_fakes nfsu_arg_path nfsu_posix_file_system
                nfsu_stock_frame nfsu_race_events)
    nfsu_enable_warnings(nfsu_asset_tests)
    add_test(NAME nfsu_asset_tests COMMAND nfsu_asset_tests
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # What `asset-check` refuses, prints and exits with, over directories the
    # script writes. A script for the reason tests/track_render_guards.cmake
    # gives: the exit status is half of what is pinned.
    add_test(NAME nfsu_probe_asset_check_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/asset_check_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_asset_tests nfsu_probe_asset_check_guards
        PROPERTIES TIMEOUT 60)
endif()

# ---------------------------------------------------------------------------
# The vehicle model (issue #58)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered: nfsu_vehicle itself is declared in cmake/vehicle_libraries.cmake
# for both configures, and this block adds what only the desktop has - the
# probe's link, the neutrality classification and the tests.
#
# `vehicle-sim` runs the model over a scripted input sequence, and with
# --handling it reads the car's handling out of GLOBALB.BUN through
# nfsu_core's car type table first.
target_link_libraries(nfsu_probe PRIVATE nfsu_vehicle)

# nfsu_vehicle is neutral by its comment in cmake/vehicle_libraries.cmake: it
# reads no file and no clock and calls nothing but the standard library and
# nfsu_sha256. The manifest is written once the whole directory has been
# read, so this append is in the list the gate classifies.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_vehicle nfsu_car_contact)

if(NFSU_BUILD_TESTS)
    # The model against its recovered rules and its approximations: the
    # arithmetic, the record decoder and its refusals, the torque curve and
    # the shift tables, rest, acceleration through the gears, braking,
    # cornering, the grip limit, the top speed, the drivetrain, the script
    # parser's refusals and the pinned telemetry hash. It also writes, on
    # request, the synthetic GLOBALB.BUN the probe guards read. It carries
    # the model's floating-point options because it recomputes the model's
    # own expressions and compares them bit for bit.
    add_executable(nfsu_steering_tests tests/steering_tests.cpp)
    target_link_libraries(nfsu_steering_tests PRIVATE nfsu_race_run)
    nfsu_enable_warnings(nfsu_steering_tests)
    add_test(NAME nfsu_steering_tests COMMAND nfsu_steering_tests)
    add_executable(nfsu_stability_tests tests/stability_tests.cpp)
    target_link_libraries(nfsu_stability_tests PRIVATE nfsu_race_session nfsu_arg_path)
    nfsu_enable_warnings(nfsu_stability_tests)
    add_test(NAME nfsu_stability_tests COMMAND nfsu_stability_tests)
    add_test(NAME nfsu_stability_applicability COMMAND nfsu_stability_tests --applicability-only)

    # Test-only symbol redirection observes each gearbox callback, including
    # initial force preparation. The wrapper forwards all operands unchanged
    # to the original helper; the production vehicle target is unaffected.
    add_library(nfsu_vehicle_gear_phase_observer OBJECT src/vehicle.cpp)
    target_link_libraries(nfsu_vehicle_gear_phase_observer PRIVATE nfsu_vehicle)
    target_compile_definitions(nfsu_vehicle_gear_phase_observer
        PRIVATE player_gear_update=nfsu_test_player_gear_update)
    nfsu_enable_warnings(nfsu_vehicle_gear_phase_observer)
    list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_vehicle_gear_phase_observer)
    add_executable(nfsu_vehicle_gear_phase_tests tests/vehicle_gear_phase_tests.cpp
        $<TARGET_OBJECTS:nfsu_vehicle_gear_phase_observer>)
    target_link_libraries(nfsu_vehicle_gear_phase_tests PRIVATE nfsu_vehicle)
    nfsu_enable_warnings(nfsu_vehicle_gear_phase_tests)
    add_test(NAME nfsu_vehicle_gear_phase_tests COMMAND nfsu_vehicle_gear_phase_tests)
    add_executable(nfsu_vehicle_request_gate_tests tests/vehicle_request_gate_tests.cpp)
    target_link_libraries(nfsu_vehicle_request_gate_tests PRIVATE nfsu_vehicle)
    nfsu_enable_warnings(nfsu_vehicle_request_gate_tests)
    add_test(NAME nfsu_vehicle_request_gate_tests COMMAND nfsu_vehicle_request_gate_tests)

    add_executable(nfsu_vehicle_request_precision_tests tests/vehicle_request_precision_tests.cpp)
    target_link_libraries(nfsu_vehicle_request_precision_tests PRIVATE nfsu_vehicle)
    nfsu_enable_warnings(nfsu_vehicle_request_precision_tests)
    add_test(NAME nfsu_vehicle_request_precision_tests COMMAND nfsu_vehicle_request_precision_tests)
    set_tests_properties(nfsu_vehicle_request_precision_tests PROPERTIES TIMEOUT 10)


    # Runtime oracle instrumentation is confined to this test object.
    add_library(nfsu_vehicle_runtime_observer OBJECT src/vehicle.cpp)
    target_link_libraries(nfsu_vehicle_runtime_observer PRIVATE nfsu_vehicle)
    target_compile_definitions(nfsu_vehicle_runtime_observer PRIVATE
        player_gear_update=nfsu_candidate_gear_update
        player_strut_nominal_force=nfsu_candidate_strut_force
        player_distribute_torque=nfsu_candidate_distribute
        player_rigid_body_add_contact_force=nfsu_candidate_contact_force
        player_wheel_prepare=nfsu_candidate_wheel_prepare
        player_wheel_engine_speed=nfsu_candidate_wheel_speed
        player_low_support_apply=nfsu_candidate_low_support
        player_wheel_limit=nfsu_candidate_wheel_limit
        player_wheel_acceleration=nfsu_candidate_wheel_acceleration
        player_wheel_integrate=nfsu_candidate_wheel_integrate)
    nfsu_enable_warnings(nfsu_vehicle_runtime_observer)
    list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_vehicle_runtime_observer)
    target_sources(nfsu_steering_tests PRIVATE tests/vehicle_runtime_oracles.cpp
        $<TARGET_OBJECTS:nfsu_vehicle_runtime_observer>)
    target_sources(nfsu_stability_tests PRIVATE tests/vehicle_runtime_oracles.cpp
        $<TARGET_OBJECTS:nfsu_vehicle_runtime_observer>)
    add_executable(nfsu_vehicle_tests
        tests/vehicle_tests.cpp tests/vehicle_runtime_oracles.cpp
        $<TARGET_OBJECTS:nfsu_vehicle_runtime_observer>)

    target_link_libraries(nfsu_vehicle_tests PRIVATE nfsu_vehicle nfsu_arg_path)
    nfsu_enable_warnings(nfsu_vehicle_tests)
    add_test(NAME nfsu_vehicle_tests COMMAND nfsu_vehicle_tests)

    add_executable(nfsu_player_powertrain_tests tests/player_powertrain_tests.cpp)
    target_link_libraries(nfsu_player_powertrain_tests PRIVATE nfsu_vehicle)
    nfsu_enable_warnings(nfsu_player_powertrain_tests)
    add_test(NAME nfsu_player_powertrain_tests COMMAND nfsu_player_powertrain_tests)

    # What `vehicle-sim` refuses, prints and exits with, over no input, over
    # script files this test writes, and over the synthetic GLOBALB.BUN
    # nfsu_vehicle_tests writes. tests/vehicle_sim_guards.cmake says what
    # each case is for.
    add_test(NAME nfsu_probe_vehicle_sim_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_vehicle_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/vehicle_sim_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_vehicle_tests nfsu_probe_vehicle_sim_guards
        PROPERTIES TIMEOUT 120)
endif()

# ---------------------------------------------------------------------------
# The vehicle tuning tables (issue #57)
# ---------------------------------------------------------------------------
#
# docs/VEHICLE_TUNING.md: the per-level upgrade tables of a CarTypeInfo
# record, and the rule 0x00575960 folds them into a car instance's setup
# sub-object with. A library of its own, declared here rather than in
# cmake/vehicle_libraries.cmake, because nothing on the console reads it yet:
# this issue recovers the data and does not wire it into the driving model,
# so the Switch configure, which returns above this point, builds nothing
# from it. When the model does read it, this moves into that file.
#
# It links nfsu_vehicle for the record offsets, the handling decoder it
# validates a record with and the two axle blocks it reuses.
# nfsu_vehicle_tuning is declared for both hosts in vehicle_libraries.cmake.

# `vehicle-tuning` decodes the tables of every car type of a GLOBALB.BUN.
target_link_libraries(nfsu_probe PRIVATE nfsu_vehicle_tuning)

# Neutral for the same reason nfsu_vehicle is: it reads no file and no clock
# and calls nothing but the standard library and the libraries above it. The
# caller hands it the record bytes.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_vehicle_tuning)

if(NFSU_BUILD_TESTS)
    # The tables against their recovered writers: the built-in 240SX table's
    # own bytes and their hash, the round trip, the refusals each by its
    # record offset, the box inertia rule, the upgrade application with
    # nothing installed, with every table at level 3 and with the boolean
    # items alone, the level gate, and the derived gear count. It reads no
    # retail file.
    add_executable(nfsu_vehicle_tuning_tests
        tests/vehicle_tuning_tests.cpp
    )

    target_link_libraries(nfsu_vehicle_tuning_tests PRIVATE nfsu_vehicle_tuning)
    nfsu_enable_warnings(nfsu_vehicle_tuning_tests)
    add_test(NAME nfsu_vehicle_tuning_tests COMMAND nfsu_vehicle_tuning_tests)
    set_tests_properties(nfsu_vehicle_tuning_tests PROPERTIES TIMEOUT 120)
endif()

# ---------------------------------------------------------------------------
# The race state machine (issue #62)
# ---------------------------------------------------------------------------
#
# Appended as one block, so that no list above is reordered. nfsu_race_timing
# is declared in cmake/race_libraries.cmake for both configures; this block
# adds what only the desktop has - the classification, the probe's link and
# the tests. See docs/RACE_TIMING.md.
#
# nfsu_race_timing is neutral: it links nfsu_race_route, reads no file and
# no clock, and takes real time only as the microseconds its caller reads
# from the TimingService interface of include/nfsu/platform.h.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_race_timing)
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_ai_driver)

if(NFSU_BUILD_TESTS)
    add_executable(nfsu_ai_powertrain_tests tests/ai_powertrain_tests.cpp)
    target_link_libraries(nfsu_ai_powertrain_tests PRIVATE nfsu_vehicle)
    nfsu_enable_warnings(nfsu_ai_powertrain_tests)
    add_test(NAME nfsu_ai_powertrain_tests COMMAND nfsu_ai_powertrain_tests)
    add_executable(nfsu_traffic_motion_tests tests/traffic_motion_tests.cpp)
    target_link_libraries(nfsu_traffic_motion_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_traffic_motion_tests)
    add_test(NAME nfsu_traffic_motion_tests COMMAND nfsu_traffic_motion_tests)
    add_executable(nfsu_ai_driver_tests tests/ai_driver_tests.cpp)
    target_link_libraries(nfsu_ai_driver_tests PRIVATE nfsu_ai_driver)
    nfsu_enable_warnings(nfsu_ai_driver_tests)
    add_test(NAME nfsu_ai_driver_tests COMMAND nfsu_ai_driver_tests)

add_executable(nfsu_ai_path_tests tests/ai_path_tests.cpp)
target_link_libraries(nfsu_ai_path_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_path_tests)
add_test(NAME nfsu_ai_path_tests COMMAND nfsu_ai_path_tests)
add_executable(nfsu_ai_road_tests tests/ai_road_tests.cpp)
target_link_libraries(nfsu_ai_road_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_road_tests)
add_test(NAME nfsu_ai_road_tests COMMAND nfsu_ai_road_tests)
add_executable(nfsu_ai_action_tests tests/ai_action_tests.cpp)
target_link_libraries(nfsu_ai_action_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_action_tests)
add_test(NAME nfsu_ai_action_tests COMMAND nfsu_ai_action_tests)
add_executable(nfsu_ai_traffic_action_tests tests/ai_traffic_action_tests.cpp)
target_link_libraries(nfsu_ai_traffic_action_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_traffic_action_tests)
add_test(NAME nfsu_ai_traffic_action_tests COMMAND nfsu_ai_traffic_action_tests)
add_test(NAME nfsu_traffic_lights_tests COMMAND nfsu_traffic_lights_tests)
add_executable(nfsu_ai_traffic_avoidance_tests tests/ai_traffic_avoidance_tests.cpp)
target_link_libraries(nfsu_ai_traffic_avoidance_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_traffic_avoidance_tests)
add_test(NAME nfsu_ai_traffic_avoidance_tests COMMAND nfsu_ai_traffic_avoidance_tests)
add_executable(nfsu_ai_traffic_context_tests tests/ai_traffic_context_tests.cpp)
target_link_libraries(nfsu_ai_traffic_context_tests PRIVATE nfsu_ai_driver nfsu_arg_path nfsu_sha256)
nfsu_enable_warnings(nfsu_ai_traffic_context_tests)
add_executable(nfsu_ai_traffic_intersection_tests tests/ai_traffic_intersection_tests.cpp)
target_link_libraries(nfsu_ai_traffic_intersection_tests PRIVATE nfsu_ai_driver nfsu_arg_path nfsu_sha256)
nfsu_enable_warnings(nfsu_ai_traffic_intersection_tests)
add_test(NAME nfsu_ai_traffic_intersection_tests COMMAND nfsu_ai_traffic_intersection_tests)
add_executable(nfsu_ai_neighbor_tests tests/ai_neighbor_tests.cpp)
target_link_libraries(nfsu_ai_neighbor_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_neighbor_tests)
add_test(NAME nfsu_ai_neighbor_tests COMMAND nfsu_ai_neighbor_tests)
add_executable(nfsu_ai_strategy_tests tests/ai_strategy_tests.cpp)
target_link_libraries(nfsu_ai_strategy_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_strategy_tests)
add_test(NAME nfsu_ai_strategy_tests COMMAND nfsu_ai_strategy_tests)
add_executable(nfsu_ai_catchup_tests tests/ai_catchup_tests.cpp)
target_link_libraries(nfsu_ai_catchup_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_catchup_tests)
add_test(NAME nfsu_ai_catchup_tests COMMAND nfsu_ai_catchup_tests)
add_executable(nfsu_ai_recovery_tests tests/ai_recovery_tests.cpp)
target_link_libraries(nfsu_ai_recovery_tests PRIVATE nfsu_ai_driver)
nfsu_enable_warnings(nfsu_ai_recovery_tests)
add_test(NAME nfsu_ai_recovery_tests COMMAND nfsu_ai_recovery_tests)
    add_executable(nfsu_ai_selection_tests tests/ai_selection_tests.cpp)
    target_link_libraries(nfsu_ai_selection_tests PRIVATE nfsu_ai_driver nfsu_core nfsu_sha256 nfsu_arg_path)
    nfsu_enable_warnings(nfsu_ai_selection_tests)
endif()

# `race-timing` is the one command that needs it; linked on its own line so
# the lists above stay as they were.
target_link_libraries(nfsu_probe PRIVATE nfsu_race_timing)

if(NFSU_BUILD_TESTS)
    # The state machine over hand-made routes and progress events and over a
    # synthetic circle driven through nfsu_race_route: every stage change,
    # the countdown's edges, the hundredths rounding against a digest of a
    # transcription of 0x00586690, split, lap and total times at exact step
    # boundaries, the backdate, a restart mid-race, a quit, the wrong way, a
    # reset zone, the results with opponents, the HUD, every refusal, and
    # the step clock driven by the platform's fake timing service.
    add_executable(nfsu_race_timing_tests
        tests/race_timing_tests.cpp
    )

    target_link_libraries(nfsu_race_timing_tests
        PRIVATE nfsu_race_timing nfsu_platform_fakes nfsu_sha256)
    nfsu_enable_warnings(nfsu_race_timing_tests)
    add_test(NAME nfsu_race_timing_tests COMMAND nfsu_race_timing_tests)

    # What `race-timing` refuses, prints and exits with, over the same
    # fixture files the race-route guards drive: the refusals, the forward,
    # backward and skipping drives pinned by SHA-256, a path file and a
    # malformed one. tests/race_timing_guards.cmake says what each case is
    # for.
    add_test(NAME nfsu_probe_race_timing_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DTESTS=$<TARGET_FILE:nfsu_race_route_tests>
                -DEVENT_TESTS=$<TARGET_FILE:nfsu_race_event_tests>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_timing_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_race_timing_tests nfsu_probe_race_timing_guards
        PROPERTIES TIMEOUT 60)
endif()

# ---------------------------------------------------------------------------
# The driving controls and the chase camera (issue #59)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered: the three libraries are declared in cmake/drive_libraries.cmake
# for both configures, and this block adds what only the desktop has - the
# probe's link, the neutrality classification and the tests.
#
# `drive-replay` replays a recorded controller stream through the controls,
# the vehicle model on flat ground and the chase camera, prints the stream's
# hash, and renders the stock car from the chase camera with the CPU
# reference renderer at fixed frames. docs/CONTROLS_CAMERA.md.
target_link_libraries(nfsu_probe PRIVATE nfsu_drive_session nfsu_stock_frame)

# All three are neutral by their comment in cmake/drive_libraries.cmake: they
# read no file, no clock and no environment and call nothing but the standard
# library and the project's own libraries. nfsu_drive_session links
# nfsu_render for its rasterizer, as nfsu_stock_view does, and nfsu_render is
# classified on its own. The manifest is written once the whole directory has
# been read, so these appends are in the list the gate reads.
list(APPEND NFSU_NEUTRAL_LIBRARIES
    nfsu_drive_controls nfsu_chase_camera nfsu_drive_session)

if(NFSU_BUILD_TESTS)
    # The controls, the camera and the session from recorded frames: the
    # config file and its refusals by name, calibration, remapping, digital
    # against analog, the speed-sensitive steering filter, the reverse
    # assist, the recovered camera tables rebuilt to their retail hashes,
    # the angle arithmetic, the target heading, the lag, the camera's
    # smoothing and collision response, the renderer's camera, and the
    # demonstration's pinned hash. It carries the libraries' floating-point
    # options because it recomputes their expressions and compares them bit
    # for bit.
    add_executable(nfsu_drive_tests
        tests/drive_tests.cpp
    )
    target_link_libraries(nfsu_drive_tests PRIVATE nfsu_drive_session nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drive_tests)
    add_test(NAME nfsu_drive_tests COMMAND nfsu_drive_tests)
    add_test(NAME nfsu_race_camera_tests COMMAND nfsu_drive_tests --camera-check)

    add_executable(nfsu_drag_input_tests tests/drag_input_tests.cpp)
    target_include_directories(nfsu_drag_input_tests PRIVATE tests/drag_input_switch_stubs switch)
    target_link_libraries(nfsu_drag_input_tests PRIVATE nfsu_drive_controls nfsu_stock_view)
    nfsu_enable_warnings(nfsu_drag_input_tests)
    add_test(NAME nfsu_drag_input_tests COMMAND nfsu_drag_input_tests)

    add_executable(nfsu_speed_blur_tests tests/speed_blur_tests.cpp)
    target_link_libraries(nfsu_speed_blur_tests PRIVATE nfsu_render)
    nfsu_enable_warnings(nfsu_speed_blur_tests)
    add_test(NAME nfsu_speed_blur_tests COMMAND nfsu_speed_blur_tests)

    # Compile the real Switch gate and image expressions on the host. Watch
    # the renderer so a CPP-only regression cannot leave generated code stale.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/switch/deko_renderer.cpp")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/switch/deko_renderer.cpp" deko_blur_source)
    string(REGEX MATCH "\n[ ]*speed_blur_enabled=([^;]+);" deko_blur_match "${deko_blur_source}")
    set(deko_blur_gate "${CMAKE_MATCH_1}")
    string(REGEX MATCH "dk::ImageView color_view[{]([^}]+)[}];" deko_blur_match "${deko_blur_source}")
    set(deko_blur_render "${CMAKE_MATCH_1}")
    string(REGEX MATCH "full[.]initialize[(]dk::ImageView[{]([^}]+)[}][)];" deko_blur_match "${deko_blur_source}")
    set(deko_blur_sample "${CMAKE_MATCH_1}")
    string(REGEX MATCH "pass[(]3,2,([a-z_]+),scene_target[.]width" deko_blur_match "${deko_blur_source}")
    set(deko_blur_composite "${CMAKE_MATCH_1}")
    if(deko_blur_composite STREQUAL "composite")
        string(REGEX MATCH "dk::ImageView composite[{]([^}]+)[}];" deko_blur_match "${deko_blur_source}")
        set(deko_blur_composite "${CMAKE_MATCH_1}")
    endif()
    foreach(part gate render sample composite)
        if(NOT deko_blur_${part})
            message(FATAL_ERROR "Switch blur ${part} expression missing")
        endif()
    endforeach()
    configure_file(tests/deko_speed_blur_equations.h.in generated/deko_speed_blur_equations.h @ONLY)
    add_executable(nfsu_deko_speed_blur_tests tests/deko_speed_blur_tests.cpp)
    target_include_directories(nfsu_deko_speed_blur_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    nfsu_enable_warnings(nfsu_deko_speed_blur_tests)
    add_test(NAME nfsu_deko_speed_blur_tests COMMAND nfsu_deko_speed_blur_tests)

    add_executable(nfsu_nitrous_tests tests/nitrous_tests.cpp)
    target_link_libraries(nfsu_nitrous_tests PRIVATE nfsu_drive_controls nfsu_sha256)
    nfsu_enable_warnings(nfsu_nitrous_tests)
    add_test(NAME nfsu_nitrous_tests COMMAND nfsu_nitrous_tests)

    # What `drive-replay` refuses, prints and exits with, over files this
    # test writes, and the frames it renders from the synthetic stock-car
    # root nfsu_stock_frame_tests writes. tests/drive_replay_guards.cmake
    # says what each case is for.
    add_test(NAME nfsu_probe_drive_replay_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -DFIXTURE=$<TARGET_FILE:nfsu_stock_frame_tests>
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/nfsu_probe_drive_replay_guards
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/drive_replay_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_drive_tests nfsu_probe_drive_replay_guards
        PROPERTIES TIMEOUT 120)
endif()

# Whole-frame comparison metrics for the console proof of issue #147.
if(NFSU_BUILD_TESTS)
    add_executable(nfsu_frame_compare_tests tests/frame_compare_tests.cpp)
    target_link_libraries(nfsu_frame_compare_tests PRIVATE nfsu_frame_compare)
    nfsu_enable_warnings(nfsu_frame_compare_tests)
    add_test(NAME nfsu_frame_compare_tests COMMAND nfsu_frame_compare_tests)
    add_test(NAME nfsu_uam_derivatives_tests
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/uam_derivatives_tests.py)
endif()

# ---------------------------------------------------------------------------
# The vehicle on the track (issue #60)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered: nfsu_vehicle_track is declared in
# cmake/vehicle_track_libraries.cmake for both configures, and this block
# adds what only the desktop has - the probe's link, the neutrality
# classification and the tests.
#
# `vehicle-track` runs the model with collision on event 1's circuit or on
# the proving ground; it reads the two tables through nfsu_race_events,
# which the probe already links.
target_link_libraries(nfsu_probe PRIVATE nfsu_vehicle_track)

# Neutral by its comment in cmake/vehicle_track_libraries.cmake: it reads a
# TRACKB bundle only through the collision and route loaders, with
# std::ifstream, calls no operating system function and reads no clock.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_vehicle_track)

if(NFSU_BUILD_TESTS)
    # The layer over synthetic geometry: the ground adapter's answers, the
    # hull table's source bytes, road, slope, walls at several angles, a
    # seam, a drop, out of bounds, the resets, the refusals, and the pinned
    # telemetry of every proving-ground scenario. It carries the library's
    # floating-point options because it recomputes some of its expressions.
    add_executable(nfsu_vehicle_track_tests
        tests/vehicle_track_tests.cpp
    )

    target_link_libraries(nfsu_vehicle_track_tests PRIVATE nfsu_vehicle_track nfsu_det_sqrt)
    nfsu_enable_warnings(nfsu_vehicle_track_tests)
    add_test(NAME nfsu_vehicle_track_tests COMMAND nfsu_vehicle_track_tests)

    # What `vehicle-track` refuses, prints and exits with, over no input,
    # over script files this test writes, and over every proving-ground
    # scenario, whose hash it requires. tests/vehicle_track_guards.cmake says
    # what each case is for.
    add_test(NAME nfsu_probe_vehicle_track_guards
        COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:nfsu_probe>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/vehicle_track_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    set_tests_properties(nfsu_vehicle_track_tests nfsu_probe_vehicle_track_guards
        PROPERTIES TIMEOUT 120)
endif()

list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_track_slice)
if(NFSU_BUILD_TESTS)
    add_executable(nfsu_track_loader_peak_tests tests/track_loader_peak_tests.cpp)
    target_link_libraries(nfsu_track_loader_peak_tests PRIVATE nfsu_track_slice nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_track_loader_peak_tests)
    if(MINGW)
        # Windows DLL allocation calls cannot interpose executable new/delete.
        target_link_options(nfsu_track_loader_peak_tests PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    add_test(NAME nfsu_track_loader_peak_tests COMMAND nfsu_track_loader_peak_tests)
    add_executable(nfsu_track_slice_tests tests/track_slice_tests.cpp)
    target_link_libraries(nfsu_track_slice_tests PRIVATE nfsu_track_slice nfsu_posix_file_system nfsu_platform_fakes)
    nfsu_enable_warnings(nfsu_track_slice_tests)
    add_test(NAME nfsu_track_slice_tests COMMAND nfsu_track_slice_tests)
    add_executable(nfsu_sky_fog_retail tests/sky_fog_retail.cpp)
    target_link_libraries(nfsu_sky_fog_retail PRIVATE nfsu_track_slice nfsu_posix_file_system
        nfsu_track_render nfsu_stock_frame)
    nfsu_enable_warnings(nfsu_sky_fog_retail)
endif()

# Race integration is clock-free; only the desktop executable owns I/O and UI.
add_executable(nfsu_engine_audio_check tools/engine_audio_check.cpp)
target_link_libraries(nfsu_engine_audio_check PRIVATE nfsu_race_audio)
nfsu_enable_warnings(nfsu_engine_audio_check)
add_executable(nfsu_race_sound_preview tools/race_sound_preview.cpp)
target_link_libraries(nfsu_race_sound_preview PRIVATE nfsu_race_audio)
nfsu_enable_warnings(nfsu_race_sound_preview)
add_executable(nfsu_effect_audio_probe tools/effect_audio_probe.cpp)
target_link_libraries(nfsu_effect_audio_probe PRIVATE nfsu_race_audio)
nfsu_enable_warnings(nfsu_effect_audio_probe)
add_executable(nfsu_race_engine_audio_check tools/race_engine_audio_check.cpp)
target_link_libraries(nfsu_race_engine_audio_check PRIVATE nfsu_race_audio)
nfsu_enable_warnings(nfsu_race_engine_audio_check)
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_race_session nfsu_event0_setup nfsu_eagl_animation)
add_executable(nfsu_race src/race_main.cpp src/race_window.cpp)
target_link_libraries(nfsu_race PRIVATE nfsu_posix_file_system nfsu_race_session nfsu_race_events
    nfsu_track_residency nfsu_track_render nfsu_stock_frame nfsu_screen_text
    nfsu_race_run nfsu_race_hud nfsu_race_audio nfsu_light_glows)
nfsu_enable_warnings(nfsu_race)
if(WIN32)
    target_link_libraries(nfsu_race PRIVATE user32 gdi32)
endif()
if(NFSU_BUILD_TESTS)
    add_executable(nfsu_race_session_tests tests/race_session_tests.cpp)
    target_link_libraries(nfsu_race_session_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_session_tests)
    add_test(NAME nfsu_race_session_tests COMMAND nfsu_race_session_tests)
    add_executable(nfsu_original_feedback_tests tests/original_feedback_tests.cpp)
    target_link_libraries(nfsu_original_feedback_tests PRIVATE nfsu_race_hud nfsu_stock_frame nfsu_arg_path)
    nfsu_enable_warnings(nfsu_original_feedback_tests)
    add_test(NAME nfsu_original_feedback_tests COMMAND nfsu_original_feedback_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_original_feedback_retail COMMAND nfsu_original_feedback_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_original_feedback_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
    endif()
    add_executable(nfsu_world_motion_tests tests/world_motion_tests.cpp)
    target_link_libraries(nfsu_world_motion_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_world_motion_tests)
    add_test(NAME nfsu_world_motion_tests COMMAND nfsu_world_motion_tests)
    add_executable(nfsu_world_static_visual_retail_tests tests/world_static_visual_retail_tests.cpp)
    target_link_libraries(nfsu_world_static_visual_retail_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_world_static_visual_retail_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_world_static_visual_retail COMMAND nfsu_world_static_visual_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_world_static_visual_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
        add_test(NAME nfsu_world_motion_retail COMMAND nfsu_world_motion_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_world_motion_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
    endif()
    add_executable(nfsu_world_object_contact_tests tests/world_object_contact_tests.cpp)
    target_link_libraries(nfsu_world_object_contact_tests PRIVATE nfsu_race_audio nfsu_arg_path)
    nfsu_enable_warnings(nfsu_world_object_contact_tests)
    add_test(NAME nfsu_world_object_contact_tests COMMAND nfsu_world_object_contact_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_world_object_contact_retail COMMAND nfsu_world_object_contact_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_world_object_contact_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
    endif()
    add_executable(nfsu_race_world_contact_tests tests/race_world_contact_tests.cpp)
    target_link_libraries(nfsu_race_world_contact_tests PRIVATE nfsu_frontend)
    nfsu_enable_warnings(nfsu_race_world_contact_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_race_world_contact_retail COMMAND nfsu_race_world_contact_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_world_contact_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
    endif()
    add_executable(nfsu_race_prop_filter_tests tests/race_prop_filter_tests.cpp)
    target_link_libraries(nfsu_race_prop_filter_tests PRIVATE nfsu_race_run nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_race_prop_filter_tests)
    add_test(NAME nfsu_race_prop_filter_tests COMMAND nfsu_race_prop_filter_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_race_prop_filter_retail COMMAND nfsu_race_prop_filter_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_prop_filter_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
    endif()
    add_executable(nfsu_race_prop_visibility_tests tests/race_prop_visibility_tests.cpp)
    target_link_libraries(nfsu_race_prop_visibility_tests PRIVATE nfsu_lan_scene)
    nfsu_enable_warnings(nfsu_race_prop_visibility_tests)
    if(NFSU_RETAIL_ROOT)
        add_test(NAME nfsu_race_prop_visibility_retail COMMAND nfsu_race_prop_visibility_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_prop_visibility_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
    endif()
    add_executable(nfsu_ai_track_tests tests/ai_track_tests.cpp)
    target_link_libraries(nfsu_ai_track_tests PRIVATE nfsu_vehicle_track)
    nfsu_enable_warnings(nfsu_ai_track_tests)
    add_test(NAME nfsu_ai_track_tests COMMAND nfsu_ai_track_tests)
    add_executable(nfsu_event0_setup_tests tests/event0_setup_tests.cpp)
    target_link_libraries(nfsu_event0_setup_tests PRIVATE nfsu_event0_setup nfsu_arg_path)
    nfsu_enable_warnings(nfsu_event0_setup_tests)
    add_test(NAME nfsu_event0_setup_tests COMMAND nfsu_event0_setup_tests)
    add_executable(nfsu_performance_levels_tests tests/performance_levels_tests.cpp)
    target_link_libraries(nfsu_performance_levels_tests PRIVATE nfsu_race_session nfsu_race_events nfsu_arg_path)
    nfsu_enable_warnings(nfsu_performance_levels_tests)
    add_test(NAME nfsu_performance_levels_tests COMMAND nfsu_performance_levels_tests)
    add_test(NAME nfsu_player_aero_setup_tests COMMAND nfsu_performance_levels_tests --aero-only)
    add_executable(nfsu_performance_replay_tests tests/performance_replay_tests.cpp)
    target_link_libraries(nfsu_performance_replay_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_performance_replay_tests)
    add_executable(nfsu_race_hud_tests tests/race_hud_tests.cpp)
    target_link_libraries(nfsu_race_hud_tests PRIVATE nfsu_race_hud)
    nfsu_enable_warnings(nfsu_race_hud_tests)
    add_test(NAME nfsu_race_hud_tests COMMAND nfsu_race_hud_tests)
    add_test(NAME nfsu_race_standings_tests COMMAND nfsu_race_hud_tests --standings)
    add_executable(nfsu_race_finish_hud_tests tests/race_finish_hud_tests.cpp)
    target_link_libraries(nfsu_race_finish_hud_tests PRIVATE nfsu_race_hud nfsu_image nfsu_arg_path nfsu_frontend)
    nfsu_enable_warnings(nfsu_race_finish_hud_tests)
    add_executable(nfsu_race_boost_tests tests/race_boost_tests.cpp)
    target_link_libraries(nfsu_race_boost_tests PRIVATE nfsu_race_hud nfsu_frontend nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_race_boost_tests)
    add_test(NAME nfsu_race_boost_tests COMMAND nfsu_race_boost_tests)
    add_executable(nfsu_race_style_tests tests/race_style_tests.cpp)
    target_link_libraries(nfsu_race_style_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_style_tests)
    add_executable(nfsu_race_minimap_hud_tests tests/race_minimap_hud_tests.cpp)
    target_link_libraries(nfsu_race_minimap_hud_tests PRIVATE nfsu_race_hud nfsu_image nfsu_arg_path)
    nfsu_enable_warnings(nfsu_race_minimap_hud_tests)
    add_test(NAME nfsu_race_minimap_hud_tests COMMAND nfsu_race_minimap_hud_tests)
    add_executable(nfsu_race_minimap_rear_tests tests/race_minimap_rear_tests.cpp)
    target_link_libraries(nfsu_race_minimap_rear_tests PRIVATE nfsu_race_hud nfsu_lan_scene nfsu_image nfsu_arg_path)
    nfsu_enable_warnings(nfsu_race_minimap_rear_tests)
    add_test(NAME nfsu_race_minimap_rear_tests COMMAND nfsu_race_minimap_rear_tests)
    add_executable(nfsu_minimap_tests tests/minimap_tests.cpp)
    target_link_libraries(nfsu_minimap_tests PRIVATE nfsu_minimap nfsu_arg_path)
    nfsu_enable_warnings(nfsu_minimap_tests)
    add_test(NAME nfsu_minimap_tests COMMAND nfsu_minimap_tests)
    add_test(NAME nfsu_minimap_diff_tests
        COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/minimap_diff_tests.py)
    add_executable(nfsu_race_lap_hud_tests tests/race_lap_hud_tests.cpp)
    target_link_libraries(nfsu_race_lap_hud_tests PRIVATE nfsu_race_hud)
    nfsu_enable_warnings(nfsu_race_lap_hud_tests)
    add_test(NAME nfsu_race_lap_hud_tests COMMAND nfsu_race_lap_hud_tests)
    add_executable(nfsu_race_lap_hud_presentation_tests tests/race_lap_hud_presentation_tests.cpp)
    target_link_libraries(nfsu_race_lap_hud_presentation_tests PRIVATE nfsu_race_hud)
    nfsu_enable_warnings(nfsu_race_lap_hud_presentation_tests)
    add_test(NAME nfsu_race_lap_hud_presentation_tests COMMAND nfsu_race_lap_hud_presentation_tests)
    add_executable(nfsu_race_particles_tests tests/race_particles_tests.cpp)
    target_link_libraries(nfsu_race_particles_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_particles_tests)
    add_test(NAME nfsu_race_particles_tests COMMAND nfsu_race_particles_tests)
    add_executable(nfsu_race_water_motion_tests tests/race_water_motion_tests.cpp)
    target_link_libraries(nfsu_race_water_motion_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_water_motion_tests)
    add_test(NAME nfsu_race_water_motion_tests COMMAND nfsu_race_water_motion_tests)
    add_executable(nfsu_race_particle_flat_tests tests/race_particle_flat_tests.cpp)
    target_include_directories(nfsu_race_particle_flat_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    nfsu_enable_warnings(nfsu_race_particle_flat_tests)
    add_test(NAME nfsu_race_particle_flat_tests COMMAND nfsu_race_particle_flat_tests)
    add_test(NAME nfsu_race_particle_flat_source_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_particle_flat_source_tests.py)
    add_executable(nfsu_race_water_birth_tests tests/race_water_birth_tests.cpp)
    target_link_libraries(nfsu_race_water_birth_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_water_birth_tests)
    add_executable(nfsu_race_water_phase_tests tests/race_water_phase_tests.cpp)
    target_link_libraries(nfsu_race_water_phase_tests PRIVATE nfsu_race_session)
    nfsu_enable_warnings(nfsu_race_water_phase_tests)
    add_executable(nfsu_race_vehicle_particles_tests tests/race_vehicle_particles_tests.cpp)
    target_link_libraries(nfsu_race_vehicle_particles_tests PRIVATE nfsu_race_session nfsu_arg_path)
    nfsu_enable_warnings(nfsu_race_vehicle_particles_tests)
    add_test(NAME nfsu_race_guards
        COMMAND ${CMAKE_COMMAND} -DRACE=$<TARGET_FILE:nfsu_race>
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/race-guards
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_guards.cmake)
endif()

list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_light_glows nfsu_race_run nfsu_race_hud nfsu_minimap)
add_executable(nfsu_audio_dump src/audio_dump_main.cpp)
target_link_libraries(nfsu_audio_dump PRIVATE nfsu_audio nfsu_sha256 nfsu_arg_path)
nfsu_enable_warnings(nfsu_audio_dump)
if(NFSU_BUILD_TESTS)
    add_executable(nfsu_race_frame_stats_tests tests/race_frame_stats_tests.cpp)
    target_include_directories(nfsu_race_frame_stats_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_race_frame_stats_tests)
    add_test(NAME nfsu_race_frame_stats_tests COMMAND nfsu_race_frame_stats_tests)

    add_executable(nfsu_deko_draw_order_tests tests/deko_draw_order_tests.cpp)
    target_include_directories(nfsu_deko_draw_order_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_deko_draw_order_tests)
    add_test(NAME nfsu_deko_draw_order_tests COMMAND nfsu_deko_draw_order_tests)

    # Run the actual UV scalar from both production fragment variants against
    # the original x86 binding/function witness, not a second shader model.
    set(uv_equation "")
    foreach(uv_file textured.frag.glsl textured_opaque.frag.glsl)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${uv_file}")
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${uv_file}" uv_source)
        string(FIND "${uv_source}" "float animatedWorldUvAxis(" uv_first)
        string(FIND "${uv_source}" "// End native UV scalar" uv_last)
        if(uv_first LESS 0 OR uv_last LESS uv_first)
            message(FATAL_ERROR "Missing actual world UV scalar")
        endif()
        math(EXPR uv_length "${uv_last}-${uv_first}")
        string(SUBSTRING "${uv_source}" ${uv_first} ${uv_length} uv_current)
        if(uv_equation AND NOT uv_current STREQUAL uv_equation)
            message(FATAL_ERROR "World UV scalars differ between fragment variants")
        endif()
        set(uv_equation "${uv_current}")
    endforeach()
    string(REPLACE "precise " "" uv_equation "${uv_equation}")
    string(REPLACE "trunc(" "std::trunc(" uv_equation "${uv_equation}")
    string(REGEX REPLACE "([0-9]+[.][0-9]+)" "\\1F" uv_equation "${uv_equation}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/texture_uv_equation.h" "${uv_equation}")
    target_include_directories(nfsu_texture_tests PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

    # Compile the actual GLSL scalar glow equations as C++ for byte parity.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/textured_opaque.frag.glsl")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/textured_opaque.frag.glsl" glow_source)
    set(glow_equations "")
    foreach(name channel alpha)
        string(REGEX MATCH "uint frontend_glow_${name}[^}]+}" equation "${glow_source}")
        if(NOT equation)
            message(FATAL_ERROR "Missing actual frontend glow ${name} equation")
        endif()
        string(REPLACE "uint" "std::uint32_t" equation "${equation}")
        string(REGEX REPLACE "([0-9]+[.][0-9]+)" "\\1F" equation "${equation}")
        string(APPEND glow_equations "${equation}\n")
    endforeach()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/frontend_glow_equations.h" "${glow_equations}")
    add_executable(nfsu_frontend_glow_fast_tests tests/frontend_glow_fast_tests.cpp)
    target_include_directories(nfsu_frontend_glow_fast_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_frontend_glow_fast_tests nfsu_shader_manifest)
    nfsu_enable_warnings(nfsu_frontend_glow_fast_tests)
    add_test(NAME nfsu_frontend_glow_fast_tests COMMAND nfsu_frontend_glow_fast_tests)
    add_test(NAME nfsu_frontend_glow_source_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/frontend_glow_source_tests.py
            --root ${CMAKE_CURRENT_SOURCE_DIR})

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/race_particle.frag.glsl")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/race_particle.frag.glsl" particle_source)
    string(REGEX MATCH "bool particle_sample_is_zero[^}]+}" particle_equation "${particle_source}")
    if(NOT particle_equation)
        message(FATAL_ERROR "Missing actual particle zero-sample equation")
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/particle_zero_equation.h" "${particle_equation}\n")
    add_executable(nfsu_race_particle_tiles_tests tests/race_particle_tiles_tests.cpp)
    target_include_directories(nfsu_race_particle_tiles_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_race_particle_tiles_tests nfsu_shader_manifest)
    nfsu_enable_warnings(nfsu_race_particle_tiles_tests)
    add_test(NAME nfsu_race_particle_tiles_tests COMMAND nfsu_race_particle_tiles_tests)
    add_executable(nfsu_race_particle_shader_tests tests/race_particle_shader_tests.cpp)
    target_include_directories(nfsu_race_particle_shader_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_race_particle_shader_tests nfsu_shader_manifest)
    nfsu_enable_warnings(nfsu_race_particle_shader_tests)
    add_test(NAME nfsu_race_particle_shader_tests COMMAND nfsu_race_particle_shader_tests)
    add_test(NAME nfsu_race_particle_shader_source_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_particle_shader_source_tests.py
            --root ${CMAKE_CURRENT_SOURCE_DIR})

    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/shaders/textured_opaque.frag.glsl" race_effect_source)
    set(race_effect_equations "")
    foreach(name channel alpha)
        string(REGEX MATCH "uint race_effect_${name}[^}]+}" equation "${race_effect_source}")
        if(NOT equation)
            message(FATAL_ERROR "Missing actual race effect ${name} equation")
        endif()
        string(REPLACE "uint" "std::uint32_t" equation "${equation}")
        string(REGEX REPLACE "([0-9]+[.][0-9]+)" "\\1F" equation "${equation}")
        string(APPEND race_effect_equations "${equation}\n")
    endforeach()
    string(REGEX MATCH "float ordinary_world_channel[^}]+}" world_equation "${race_effect_source}")
    if(NOT world_equation)
        message(FATAL_ERROR "Missing actual ordinary world base equation")
    endif()
    string(REGEX REPLACE "([0-9]+[.][0-9]+)" "\\1F" world_equation "${world_equation}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/race_effect_equations.h" "${race_effect_equations}\n${world_equation}\n")
    add_executable(nfsu_deko_draw_bindings_tests tests/deko_draw_bindings_tests.cpp)
    target_include_directories(nfsu_deko_draw_bindings_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_deko_draw_bindings_tests nfsu_shader_manifest)
    nfsu_enable_warnings(nfsu_deko_draw_bindings_tests)
    add_test(NAME nfsu_deko_draw_bindings_tests COMMAND nfsu_deko_draw_bindings_tests)
    add_executable(nfsu_race_effect_fast_tests tests/race_effect_fast_tests.cpp)
    target_include_directories(nfsu_race_effect_fast_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_race_effect_fast_tests nfsu_shader_manifest)
    nfsu_enable_warnings(nfsu_race_effect_fast_tests)
    add_test(NAME nfsu_race_effect_fast_tests COMMAND nfsu_race_effect_fast_tests)

add_test(NAME nfsu_race_effect_source_tests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_effect_source_tests.py
        --root ${CMAKE_CURRENT_SOURCE_DIR})


    add_executable(nfsu_race_effect_retail_tests tests/race_effect_retail_tests.cpp)
    target_include_directories(nfsu_race_effect_retail_tests PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
    target_link_libraries(nfsu_race_effect_retail_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_race_effect_retail_tests)

    add_executable(nfsu_deko_scene_target_tests tests/deko_scene_target_tests.cpp)
    target_include_directories(nfsu_deko_scene_target_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_deko_scene_target_tests)
    add_test(NAME nfsu_deko_scene_target_tests COMMAND nfsu_deko_scene_target_tests)

    add_executable(nfsu_ab_route_tests tests/ab_route_tests.cpp)
    target_include_directories(nfsu_ab_route_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_ab_route_tests)
    add_test(NAME nfsu_ab_route_tests COMMAND nfsu_ab_route_tests)

    add_executable(nfsu_profile_pages_tests tests/profile_pages_tests.cpp)
    target_include_directories(nfsu_profile_pages_tests PRIVATE include ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_dependencies(nfsu_profile_pages_tests nfsu_shader_manifest)
    target_link_libraries(nfsu_profile_pages_tests PRIVATE nfsu_screen_text)
    nfsu_enable_warnings(nfsu_profile_pages_tests)
    add_test(NAME nfsu_profile_pages_tests COMMAND nfsu_profile_pages_tests)

    add_executable(nfsu_audio_tests tests/audio_tests.cpp)
    target_link_libraries(nfsu_audio_tests PRIVATE nfsu_audio)
    nfsu_enable_warnings(nfsu_audio_tests)
    add_test(NAME nfsu_audio_tests COMMAND nfsu_audio_tests)
    set_tests_properties(nfsu_audio_tests PROPERTIES TIMEOUT 10)
    add_executable(nfsu_audio_playback_tests tests/audio_playback_tests.cpp)
    target_link_libraries(nfsu_audio_playback_tests PRIVATE nfsu_audio_playback)
    nfsu_enable_warnings(nfsu_audio_playback_tests)
    add_test(NAME nfsu_audio_playback_tests COMMAND nfsu_audio_playback_tests)
    set_tests_properties(nfsu_audio_playback_tests PROPERTIES TIMEOUT 10)
    add_executable(nfsu_collision_voice_pool_tests tests/collision_voice_pool_tests.cpp)
    target_link_libraries(nfsu_collision_voice_pool_tests PRIVATE nfsu_race_audio)
    nfsu_enable_warnings(nfsu_collision_voice_pool_tests)
    add_test(NAME nfsu_collision_voice_pool_tests COMMAND nfsu_collision_voice_pool_tests)
    add_executable(nfsu_race_audio_tests tests/race_audio_tests.cpp)
    target_link_libraries(nfsu_race_audio_tests PRIVATE nfsu_race_audio)
    nfsu_enable_warnings(nfsu_race_audio_tests)
    add_test(NAME nfsu_race_audio_tests COMMAND nfsu_race_audio_tests)
    set_tests_properties(nfsu_race_audio_tests PROPERTIES TIMEOUT 10)
    add_executable(nfsu_race_audio_cue_tests tests/race_audio_cue_tests.cpp)
    target_link_libraries(nfsu_race_audio_cue_tests PRIVATE nfsu_race_audio)
    nfsu_enable_warnings(nfsu_race_audio_cue_tests)
    add_test(NAME nfsu_race_audio_cue_tests COMMAND nfsu_race_audio_cue_tests)
    set_tests_properties(nfsu_race_audio_cue_tests PROPERTIES TIMEOUT 10)
    # nfsu_audio_retail is registered with the other retail checks at the
    # end of this file (issue #233).
    add_executable(nfsu_race_loader_peak_tests tests/race_loader_peak_tests.cpp)
    target_link_libraries(nfsu_race_loader_peak_tests PRIVATE
        nfsu_race_run nfsu_race_audio nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_race_loader_peak_tests)
    if(MINGW)
        # Count allocations in the executable and its C++ dependencies.
        target_link_options(nfsu_race_loader_peak_tests PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    add_test(NAME nfsu_race_loader_peak_tests COMMAND nfsu_race_loader_peak_tests)
    add_executable(nfsu_career_races_tests tests/career_races_tests.cpp)
    target_link_libraries(nfsu_career_races_tests PRIVATE nfsu_frontend nfsu_race_run nfsu_posix_file_system nfsu_track_render nfsu_race_audio nfsu_intro_movie)
    nfsu_enable_warnings(nfsu_career_races_tests)
    add_executable(nfsu_start_car_wheels_tests tests/start_car_wheels_tests.cpp)
    target_link_libraries(nfsu_start_car_wheels_tests PRIVATE nfsu_frontend nfsu_race_run nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_start_car_wheels_tests)
    add_test(NAME nfsu_start_car_wheels_tests COMMAND nfsu_start_car_wheels_tests)
    add_executable(nfsu_nis_start_ground_retail_tests tests/nis_start_ground_retail_tests.cpp)
    target_link_libraries(nfsu_nis_start_ground_retail_tests PRIVATE nfsu_frontend nfsu_race_run nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_nis_start_ground_retail_tests)
    add_executable(nfsu_career_tests tests/career_tests.cpp)
    add_executable(nfsu_vinyl_garage_tests tests/vinyl_garage_tests.cpp)
    target_link_libraries(nfsu_vinyl_garage_tests PRIVATE nfsu_frontend nfsu_posix_file_system nfsu_track_render)
    nfsu_enable_warnings(nfsu_vinyl_garage_tests)
    add_executable(nfsu_career_magazine_menu_tests tests/career_magazine_menu_tests.cpp)
    target_link_libraries(nfsu_career_magazine_menu_tests PRIVATE nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_career_magazine_menu_tests)
    add_test(NAME nfsu_career_magazine_app_guards
        COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}" -P "${PROJECT_SOURCE_DIR}/tests/career_magazine_app_guards.cmake")
    target_link_libraries(nfsu_career_tests PRIVATE nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_career_tests)
    add_executable(nfsu_frontend_atlas_residency_tests tests/frontend_atlas_residency_tests.cpp)
    target_link_libraries(nfsu_frontend_atlas_residency_tests PRIVATE nfsu_frontend nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_frontend_atlas_residency_tests)
    add_executable(nfsu_frontend_tests tests/frontend_tests.cpp)
    target_link_libraries(nfsu_frontend_tests PRIVATE nfsu_frontend nfsu_frontend_music nfsu_race_run nfsu_posix_file_system)
    nfsu_enable_warnings(nfsu_frontend_tests)
    add_test(NAME nfsu_frontend_tests COMMAND nfsu_frontend_tests)
    add_executable(nfsu_startup_journal_tests tests/startup_journal_tests.cpp)
    target_include_directories(nfsu_startup_journal_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_startup_journal_tests)
    add_test(NAME nfsu_startup_journal_tests COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/startup_journal_tests.py $<TARGET_FILE:nfsu_startup_journal_tests>)
    add_executable(nfsu_frontend_music_transition_tests tests/frontend_music_transition_tests.cpp
        src/frontend_music.cpp src/frontend_sfx.cpp)
    target_link_libraries(nfsu_frontend_music_transition_tests PRIVATE nfsu_audio_playback nfsu_sha256 nfsu_race_audio)
    nfsu_enable_warnings(nfsu_frontend_music_transition_tests)
    add_executable(nfsu_stable_draw_order_tests tests/stable_draw_order_tests.cpp)
    target_include_directories(nfsu_stable_draw_order_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_stable_draw_order_tests)
    add_test(NAME nfsu_stable_draw_order_tests COMMAND nfsu_stable_draw_order_tests)
    add_executable(nfsu_frame_spike_trace_tests tests/frame_spike_trace_tests.cpp)
    target_include_directories(nfsu_frame_spike_trace_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_frame_spike_trace_tests)
    add_test(NAME nfsu_frame_spike_trace_tests COMMAND nfsu_frame_spike_trace_tests)
    add_executable(nfsu_prop_settling_tests tests/prop_settling_tests.cpp)
    target_include_directories(nfsu_prop_settling_tests PRIVATE include)
    nfsu_enable_warnings(nfsu_prop_settling_tests)
    add_test(NAME nfsu_prop_settling_tests COMMAND nfsu_prop_settling_tests)
    add_executable(nfsu_race_run_tests tests/race_run_tests.cpp)
    add_executable(nfsu_circuit1005_tests tests/circuit1005_tests.cpp)
    add_executable(nfsu_circuit_tracks_tests tests/circuit_tracks_tests.cpp)
    add_executable(nfsu_ordinary_world_retail_tests tests/ordinary_world_retail_tests.cpp)
    add_executable(nfsu_route_scenery_retail_tests tests/route_scenery_retail_tests.cpp)
    target_link_libraries(nfsu_route_scenery_retail_tests PRIVATE nfsu_race_run nfsu_lan_scene nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_route_scenery_retail_tests)
    add_executable(nfsu_texture_filter_selection_tests src/texture_filter_compare_main.cpp)
    target_compile_definitions(nfsu_texture_filter_selection_tests PRIVATE NFSU_TEXTURE_FILTER_SELECTION_ONLY)
    target_link_libraries(nfsu_texture_filter_selection_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_frame_compare nfsu_track_render nfsu_arg_path)
    nfsu_enable_warnings(nfsu_texture_filter_selection_tests)
    add_executable(nfsu_rival_action_retail_tests tests/rival_action_retail_tests.cpp)
    add_executable(nfsu_human_grid_road_retail_tests tests/human_grid_road_retail_tests.cpp)
    target_link_libraries(nfsu_human_grid_road_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_human_grid_road_retail_tests)
    target_link_libraries(nfsu_rival_action_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_rival_action_retail_tests)
    add_executable(nfsu_drag_steering_retail_tests tests/drag_steering_retail_tests.cpp)
    target_link_libraries(nfsu_drag_steering_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drag_steering_retail_tests)
    add_executable(nfsu_drag_finish_retail_tests tests/drag_finish_retail_tests.cpp)
    target_link_libraries(nfsu_drag_finish_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_race_audio nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drag_finish_retail_tests)
    add_executable(nfsu_drag_tournament_paths_retail_tests tests/drag_tournament_paths_retail_tests.cpp)
    target_link_libraries(nfsu_drag_tournament_paths_retail_tests PRIVATE nfsu_race_run nfsu_frontend nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drag_tournament_paths_retail_tests)
    target_link_libraries(nfsu_ordinary_world_retail_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_ordinary_world_retail_tests)
    target_link_libraries(nfsu_circuit1005_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_circuit1005_tests)
    add_test(NAME nfsu_circuit1005_tests COMMAND nfsu_circuit1005_tests)
    target_link_libraries(nfsu_circuit_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_circuit_tracks_tests)
    add_test(NAME nfsu_circuit_tracks_tests COMMAND nfsu_circuit_tracks_tests)
    add_executable(nfsu_drift_tracks_tests tests/drift_tracks_tests.cpp)
    target_link_libraries(nfsu_drift_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drift_tracks_tests)
    add_test(NAME nfsu_drift_tracks_tests COMMAND nfsu_drift_tracks_tests)
    add_executable(nfsu_drag_tracks_tests tests/drag_tracks_tests.cpp)
    target_link_libraries(nfsu_drag_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_drag_tracks_tests)
    add_test(NAME nfsu_drag_tracks_tests COMMAND nfsu_drag_tracks_tests)
    add_executable(nfsu_sprint_tracks_tests tests/sprint_tracks_tests.cpp)
    target_link_libraries(nfsu_sprint_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_sprint_tracks_tests)
    add_test(NAME nfsu_sprint_tracks_tests COMMAND nfsu_sprint_tracks_tests)
    add_executable(nfsu_knockout_tracks_tests tests/knockout_tracks_tests.cpp)
    target_link_libraries(nfsu_knockout_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_knockout_tracks_tests)
    add_test(NAME nfsu_knockout_tracks_tests COMMAND nfsu_knockout_tracks_tests)
    add_executable(nfsu_timetrial_tracks_tests tests/timetrial_tracks_tests.cpp)
    target_link_libraries(nfsu_timetrial_tracks_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_arg_path)
    nfsu_enable_warnings(nfsu_timetrial_tracks_tests)
    add_test(NAME nfsu_timetrial_tracks_tests COMMAND nfsu_timetrial_tracks_tests)
    target_link_libraries(nfsu_race_run_tests PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_platform_desktop)
    nfsu_enable_warnings(nfsu_race_run_tests)
    if(MINGW)
        # The test counts operator new/delete pairs. Windows DLL calls do
        # not interpose the executable's operators; keep libstdc++ local.
        target_link_options(nfsu_race_run_tests PRIVATE -static-libstdc++ -static-libgcc)
    endif()
    add_test(NAME nfsu_race_run_tests COMMAND nfsu_race_run_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt)
endif()

# ---------------------------------------------------------------------------
# The shipped racing line and a path-following controller (issue #63)
# ---------------------------------------------------------------------------
#
# Retail line parsing is shared with Switch UG0 in cmake/race_libraries.cmake.
# The old standalone path follower remains desktop-only.
add_library(nfsu_path_follow
    src/path_follow.cpp
)

target_include_directories(nfsu_path_follow
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(nfsu_path_follow PUBLIC cxx_std_17)
nfsu_enable_warnings(nfsu_path_follow)

# Both read no file, no clock and no random device; the caller hands them
# bytes and states.
list(APPEND NFSU_NEUTRAL_LIBRARIES nfsu_racing_line nfsu_path_follow)

if(NFSU_BUILD_TESTS)
    # The route chunk over synthetic payloads: every decoded field at its
    # offset, the lane table and its enable bytes, and each refusal
    # (truncated, oversized, malformed). Given the retail root as its one
    # argument - nfsu_racing_line_retail at the end of this file - it also
    # decodes Tracks/TRACKB1003.lzc read-only and pins the file hash, the
    # route and point counts and a hash over the decoded values.
    add_executable(nfsu_racing_line_tests
        tests/racing_line_tests.cpp
    )

    target_link_libraries(nfsu_racing_line_tests
        PRIVATE nfsu_racing_line nfsu_core nfsu_sha256)
    nfsu_enable_warnings(nfsu_racing_line_tests)
    add_test(NAME nfsu_racing_line_tests COMMAND nfsu_racing_line_tests)
    set_tests_properties(nfsu_racing_line_tests PROPERTIES TIMEOUT 120)

    # The controller: the projection and its sign, the lookahead, the speed
    # window, the refusals, determinism and the seed, and the three recovery
    # cases issue #63 names - a stalled car, one that missed a checkpoint and
    # one a collision displaced.
    add_executable(nfsu_path_follow_tests
        tests/path_follow_tests.cpp
    )

    target_link_libraries(nfsu_path_follow_tests PRIVATE nfsu_path_follow)
    nfsu_enable_warnings(nfsu_path_follow_tests)
    add_test(NAME nfsu_path_follow_tests COMMAND nfsu_path_follow_tests)
    set_tests_properties(nfsu_path_follow_tests PROPERTIES TIMEOUT 60)
endif()


# ---------------------------------------------------------------------------
# Retail checks in CTest (issue #233)
# ---------------------------------------------------------------------------
#
# Appended as one block, after everything above, so that no list above is
# reordered; everything issue #233 registers is here. The Switch configure
# returns near the top of this file and never reaches it.
#
# NFSU_RETAIL_ROOT is the game's installation, taken once at configure time
# and passed to every retail check on its command line - never through the
# environment. Configured without it, CTest runs one test,
# nfsu_retail_skipped, that reports SKIPPED and names the variable, so every
# summary says that the retail half did not run. Configured with it, every
# retail check below is registered with the label retail, and the two long
# whole-path checks with retail-full as well; those two are registered only
# in a Release configure, where a plain ctest runs them.
#
# The read-only rule is a fixture: nfsu_retail_manifest_before lists every
# file and directory under the root (path, size, modification time) before
# the first retail test, and nfsu_retail_manifest_after lists it again after
# the last and fails on any difference. Every retail test requires the
# fixture, so CTest runs the pair around exactly these tests, including when
# they are picked by label. Every file the checks write is under
# ${CMAKE_CURRENT_BINARY_DIR}/nfsu_retail, so two build directories never
# share a name (issue #122); nothing is written under the root. The replay
# check, the tuned frames and the audio check also write into a directory of
# their own process, named with a random suffix. The manifest cannot be: its
# setup and its cleanup are two processes CTest starts separately and passes
# nothing between, so the one name both can find is fixed in the build tree.
# tests/retail_manifest.cmake says what that means for two ctest runs in one
# build directory.
set(NFSU_RETAIL_ROOT "" CACHE PATH
    "The retail game installation the retail CTest checks read (read-only)")

# The executables the retail checks drive take their path arguments through
# nfsu_arg_path, so a build tree or a root outside ASCII - this repository's
# own checkout path is not ASCII - opens as any other (docs/PATH_ARGUMENTS.md).
target_link_libraries(nfsu_race PRIVATE nfsu_arg_path)
if(NFSU_BUILD_TESTS)
    foreach(nfsu_retail_driver
            nfsu_race_run_tests nfsu_race_loader_peak_tests nfsu_race_hud_tests
            nfsu_track_loader_peak_tests nfsu_track_slice_tests
            nfsu_racing_line_tests nfsu_race_audio_tests)
        target_link_libraries(${nfsu_retail_driver} PRIVATE nfsu_arg_path)
    endforeach()
endif()

if(NFSU_BUILD_TESTS)
    if(NFSU_RETAIL_ROOT STREQUAL "")
        add_test(NAME nfsu_retail_skipped
            COMMAND ${CMAKE_COMMAND} -E echo
                "SKIPPED: NFSU_RETAIL_ROOT is not set; configure with -DNFSU_RETAIL_ROOT=<game installation> to run the retail checks")
        set_tests_properties(nfsu_retail_skipped PROPERTIES
            SKIP_REGULAR_EXPRESSION "SKIPPED" LABELS retail)
    else()
        if(NOT IS_DIRECTORY "${NFSU_RETAIL_ROOT}")
            message(FATAL_ERROR "NFSU_RETAIL_ROOT is not a directory: ${NFSU_RETAIL_ROOT}")
        endif()
        set(nfsu_retail_work ${CMAKE_CURRENT_BINARY_DIR}/nfsu_retail)
        if(WIN32)
            add_test(NAME nfsu_desktop_live_steering_retail
                COMMAND ${CMAKE_COMMAND} -DRACE=$<TARGET_FILE:nfsu_race> -DROOT=${NFSU_RETAIL_ROOT}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/desktop_live_steering.cmake)
            set_tests_properties(nfsu_desktop_live_steering_retail PROPERTIES LABELS retail
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 120)
        endif()
        add_test(NAME nfsu_circuit1005_retail COMMAND nfsu_circuit1005_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_ordinary_world_retail COMMAND nfsu_ordinary_world_retail_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_route_scenery_retail COMMAND nfsu_route_scenery_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_route_scenery_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        foreach(selection_step 180 600 6000)
            add_test(NAME nfsu_texture_filter_selection_${selection_step}_retail
                COMMAND nfsu_texture_filter_selection_tests --root "${NFSU_RETAIL_ROOT}"
                    --input "${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/texture_filter_v2.txt" --step ${selection_step})
            set_tests_properties(nfsu_texture_filter_selection_${selection_step}_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 120
                PASS_REGULAR_EXPRESSION "PASS: native-context CPU/GPU instance order"
                FAIL_REGULAR_EXPRESSION "FAIL:")
        endforeach()
        add_test(NAME nfsu_rival_action_ug0_retail COMMAND nfsu_rival_action_retail_tests "${NFSU_RETAIL_ROOT}" 0)
        add_test(NAME nfsu_human_grid_road_retail COMMAND nfsu_human_grid_road_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_human_grid_road_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 120)
        add_test(NAME nfsu_rival_action_event8_retail COMMAND nfsu_rival_action_retail_tests "${NFSU_RETAIL_ROOT}" 8)
        add_test(NAME nfsu_rival_road_clock_retail COMMAND nfsu_rival_action_retail_tests "${NFSU_RETAIL_ROOT}" 69)
        add_test(NAME nfsu_rival_action_event19_retail COMMAND nfsu_rival_action_retail_tests "${NFSU_RETAIL_ROOT}" 19)
        add_test(NAME nfsu_drag_steering_event4_retail COMMAND nfsu_drag_steering_retail_tests "${NFSU_RETAIL_ROOT}" 4 0)
        add_test(NAME nfsu_drag_lane_release_retail COMMAND nfsu_drag_steering_retail_tests "${NFSU_RETAIL_ROOT}" 79 0)
        add_test(NAME nfsu_drag_finish_rsx_retail COMMAND nfsu_drag_finish_retail_tests
            "${NFSU_RETAIL_ROOT}" "${PROJECT_SOURCE_DIR}/tests/recordings/straight_up_rsx_hard.txt")
        set_tests_properties(nfsu_drag_finish_rsx_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 120)
        foreach(round RANGE 0 2)
            add_test(NAME nfsu_drag_steering_event9_round${round}_retail COMMAND nfsu_drag_steering_retail_tests "${NFSU_RETAIL_ROOT}" 9 ${round})
            add_test(NAME nfsu_drag_paths_event9_round${round}_retail COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" ${round})
            add_test(NAME nfsu_drag_traffic_paths_event9_round${round}_retail COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" ${round} traffic)
            set_tests_properties(nfsu_drag_traffic_paths_event9_round${round}_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        endforeach()
        foreach(event IN ITEMS 70 98)
            add_test(NAME nfsu_drag_traffic_fallback_event${event}_retail
                COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" ${event} fallback-start)
            set_tests_properties(nfsu_drag_traffic_fallback_event${event}_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        endforeach()
        add_test(NAME nfsu_drag_traffic_fallback_event80_reverse_retail
            COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" 80 fallback-start 1)
        set_tests_properties(nfsu_drag_traffic_fallback_event80_reverse_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_traffic_start_event12_retail
            COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" 12 ordinary-start)
        add_test(NAME nfsu_traffic_start_event14_reverse_retail
            COMMAND nfsu_drag_tournament_paths_retail_tests "${NFSU_RETAIL_ROOT}" 14 ordinary-start 1)
        set_tests_properties(nfsu_traffic_start_event12_retail nfsu_traffic_start_event14_reverse_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        set_tests_properties(nfsu_drag_paths_event9_round0_retail nfsu_drag_paths_event9_round1_retail
            nfsu_drag_paths_event9_round2_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        set_tests_properties(nfsu_drag_lane_release_retail nfsu_drag_steering_event4_retail nfsu_drag_steering_event9_round0_retail
            nfsu_drag_steering_event9_round1_retail nfsu_drag_steering_event9_round2_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        set_tests_properties(nfsu_rival_action_ug0_retail nfsu_rival_action_event8_retail nfsu_rival_action_event19_retail nfsu_rival_road_clock_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        set_tests_properties(nfsu_ordinary_world_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_circuit1005_drive_retail COMMAND nfsu_circuit1005_tests "${NFSU_RETAIL_ROOT}" --measure)
        add_test(NAME nfsu_circuit1005_recovered_drive_retail COMMAND nfsu_circuit1005_tests "${NFSU_RETAIL_ROOT}" --measure-recovered)
        add_test(NAME nfsu_circuit1005_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" --event8)
        set_tests_properties(nfsu_circuit1005_retail nfsu_circuit1005_drive_retail nfsu_circuit1005_recovered_drive_retail nfsu_circuit1005_loader_peak_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_circuit_tracks_drive_retail COMMAND nfsu_circuit_tracks_tests "${NFSU_RETAIL_ROOT}" --measure)
        add_test(NAME nfsu_circuit1001_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=19")
        add_test(NAME nfsu_circuit1002_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=59")
        add_test(NAME nfsu_circuit1004_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=89")
        add_test(NAME nfsu_circuit1006_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=122")
        add_test(NAME nfsu_circuit1007_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=99")
        add_test(NAME nfsu_circuit1008_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=32")
        add_test(NAME nfsu_drift_tracks_drive_retail COMMAND nfsu_drift_tracks_tests "${NFSU_RETAIL_ROOT}" --measure)
        add_test(NAME nfsu_drift1301_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=3")
        add_test(NAME nfsu_drift1302_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=13")
        add_test(NAME nfsu_drift1303_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=25")
        add_test(NAME nfsu_drift1304_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=28")
        add_test(NAME nfsu_drift1305_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=44")
        add_test(NAME nfsu_drift1306_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=65")
        add_test(NAME nfsu_drift1307_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=90")
        add_test(NAME nfsu_drift1308_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=105")
        set_tests_properties(nfsu_circuit_tracks_drive_retail
            nfsu_circuit1001_loader_peak_retail nfsu_circuit1002_loader_peak_retail
            nfsu_circuit1004_loader_peak_retail nfsu_circuit1006_loader_peak_retail
            nfsu_circuit1007_loader_peak_retail nfsu_circuit1008_loader_peak_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        set_tests_properties(nfsu_drift_tracks_drive_retail
            nfsu_drift1301_loader_peak_retail nfsu_drift1302_loader_peak_retail
            nfsu_drift1303_loader_peak_retail nfsu_drift1304_loader_peak_retail
            nfsu_drift1305_loader_peak_retail nfsu_drift1306_loader_peak_retail
            nfsu_drift1307_loader_peak_retail nfsu_drift1308_loader_peak_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_drag_tracks_retail COMMAND nfsu_drag_tracks_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_drag1201_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=21")
        add_test(NAME nfsu_drag1202_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=11")
        add_test(NAME nfsu_drag1206_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=36")
        add_test(NAME nfsu_drag1207_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=83")
        add_test(NAME nfsu_drag1210_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=4")
        add_test(NAME nfsu_drag1214_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=70")
        set_tests_properties(nfsu_drag_tracks_retail
            nfsu_drag1201_loader_peak_retail nfsu_drag1202_loader_peak_retail
            nfsu_drag1206_loader_peak_retail nfsu_drag1207_loader_peak_retail
            nfsu_drag1210_loader_peak_retail nfsu_drag1214_loader_peak_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_sprint_tracks_retail COMMAND nfsu_sprint_tracks_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_sprint1102_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=2")
        add_test(NAME nfsu_sprint1103_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=12")
        add_test(NAME nfsu_sprint1104_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=23")
        add_test(NAME nfsu_sprint1105_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=54")
        add_test(NAME nfsu_sprint1106_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=27")
        add_test(NAME nfsu_sprint1107_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=74")
        add_test(NAME nfsu_sprint1108_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=78")
        add_test(NAME nfsu_sprint1109_loader_peak_retail COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}" "--event=94")
        set_tests_properties(nfsu_sprint_tracks_retail
            nfsu_sprint1102_loader_peak_retail nfsu_sprint1103_loader_peak_retail
            nfsu_sprint1104_loader_peak_retail nfsu_sprint1105_loader_peak_retail
            nfsu_sprint1106_loader_peak_retail nfsu_sprint1107_loader_peak_retail
            nfsu_sprint1108_loader_peak_retail nfsu_sprint1109_loader_peak_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_knockout_tracks_measure_retail COMMAND nfsu_knockout_tracks_tests "${NFSU_RETAIL_ROOT}" --measure)
        set_tests_properties(nfsu_knockout_tracks_measure_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        add_test(NAME nfsu_timetrial_tracks_measure_retail COMMAND nfsu_timetrial_tracks_tests "${NFSU_RETAIL_ROOT}" --measure)
        set_tests_properties(nfsu_timetrial_tracks_measure_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)

        add_test(NAME nfsu_retail_manifest_before
            COMMAND ${CMAKE_COMMAND} -DMODE=before
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DMANIFEST=${nfsu_retail_work}/manifest-before.txt
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_manifest.cmake)
        add_test(NAME nfsu_retail_manifest_after
            COMMAND ${CMAKE_COMMAND} -DMODE=after
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DMANIFEST=${nfsu_retail_work}/manifest-before.txt
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_manifest.cmake)
        set_tests_properties(nfsu_retail_manifest_before PROPERTIES
            FIXTURES_SETUP nfsu_retail_read_only LABELS retail
            TIMEOUT 600)
        set_tests_properties(nfsu_retail_manifest_after PROPERTIES
            FIXTURES_CLEANUP nfsu_retail_read_only LABELS retail
            TIMEOUT 600)
        add_test(NAME nfsu_race_water_phase_retail COMMAND nfsu_race_water_phase_tests "${NFSU_RETAIL_ROOT}/Global/GLOBALB.BUN")
        set_tests_properties(nfsu_race_water_phase_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        add_test(NAME nfsu_race_water_birth_retail COMMAND nfsu_race_water_birth_tests "${NFSU_RETAIL_ROOT}/Global/GLOBALB.BUN")
        set_tests_properties(nfsu_race_water_birth_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        add_test(NAME nfsu_race_minimap_rear_retail
            COMMAND nfsu_race_minimap_rear_tests --retail "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_minimap_rear_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        add_test(NAME nfsu_minimap_rear_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/minimap_rear_native.py" --root "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_minimap_rear_native_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 30)
        add_test(NAME nfsu_minimap_retail COMMAND nfsu_minimap_tests --retail "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_minimap_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        add_test(NAME nfsu_vehicle_track_circuit_retail
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/vehicle_track_circuit_retail.py
                --probe $<TARGET_FILE:nfsu_probe>
                --root "${NFSU_RETAIL_ROOT}"
                --references ${CMAKE_CURRENT_SOURCE_DIR}/src/vehicle_track_course.cpp)
        set_tests_properties(nfsu_vehicle_track_circuit_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 600)
        add_test(NAME nfsu_stability_retail COMMAND nfsu_stability_tests --root "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_free_drive_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --free-drive)
        set_tests_properties(nfsu_free_drive_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 600)
        add_test(NAME nfsu_quick_rival_visual_retail COMMAND nfsu_quick_rival_probe "${NFSU_RETAIL_ROOT}" --verify)
        set_tests_properties(nfsu_quick_rival_visual_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only)
        add_test(NAME nfsu_quick_race_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --quick-race)
        add_test(NAME nfsu_kr_vinyl_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --kr-vinyl)
        add_test(NAME nfsu_vinyl_garage_retail COMMAND nfsu_vinyl_garage_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_vinyl_garage_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 600)
        add_test(NAME nfsu_bonus_cars_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --bonus-cars)
        set_tests_properties(nfsu_bonus_cars_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 300)
        set_tests_properties(nfsu_kr_vinyl_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 600)
        set_tests_properties(nfsu_quick_race_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 300)
        add_test(NAME nfsu_career_info_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --info verify)
        set_tests_properties(nfsu_career_info_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_career_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_frontend_atlas_residency_retail
            COMMAND nfsu_frontend_atlas_residency_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_frontend_atlas_residency_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_career_magazine_menu_retail COMMAND nfsu_career_magazine_menu_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_career_magazine_camera_return_retail
            COMMAND nfsu_career_magazine_menu_tests "${NFSU_RETAIL_ROOT}" --camera-return)
        add_test(NAME nfsu_career_magazine_menu_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/career_magazine_menu_native.py" --root "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_career_magazine_menu_retail nfsu_career_magazine_camera_return_retail nfsu_career_magazine_menu_native_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 300 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_reward_rims_motion_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --reward-rims-motion)
        add_test(NAME nfsu_reward_rims_motion_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/reward_rims_motion_native.py" --root "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_reward_rims_motion_retail nfsu_reward_rims_motion_native_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_performance_packages_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" --performance-packages)
        set_tests_properties(nfsu_performance_packages_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_performance_packages_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/performance_packages_native.py" --root "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_performance_packages_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_garage_paint_retail COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" unused paint-isolation)
        set_tests_properties(nfsu_garage_paint_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        set_tests_properties(nfsu_career_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only)
        add_test(NAME nfsu_career_trade_retail
            COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/career_trade_retail.py
                --app $<TARGET_FILE:nfsu_career_tests> --root "${NFSU_RETAIL_ROOT}" --work ${nfsu_retail_work})
        set_tests_properties(nfsu_career_trade_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 600)
        add_test(NAME nfsu_career_unique_ui_retail
            COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_FILE:nfsu_career_tests>
                "-DROOT=${NFSU_RETAIL_ROOT}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/nfsu_retail"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/career_unique_ui_retail.cmake)
        set_tests_properties(nfsu_career_unique_ui_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        foreach(career_track IN ITEMS 1003 1102 1210)
            add_test(NAME nfsu_career_road_${career_track}_retail
                COMMAND nfsu_career_races_tests "${NFSU_RETAIL_ROOT}" road-init "${career_track}")
            set_tests_properties(nfsu_career_road_${career_track}_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        endforeach()
        add_test(NAME nfsu_tournament_camera_capacity_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_CAPACITY_SWEEP=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 6 0)
        set_tests_properties(nfsu_tournament_camera_capacity_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_knockout_retirement_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_RETIREMENT_CHECK=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 5 0)
        set_tests_properties(nfsu_knockout_retirement_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        foreach(round RANGE 0 2)
            add_test(NAME nfsu_tournament_start_round${round}_retail
                COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_START_SCENE_CHECK=1 NFSU_CAREER_TEST_ROUND=${round}
                    $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 6 0)
            set_tests_properties(nfsu_tournament_start_round${round}_retail PROPERTIES LABELS retail
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_event19_start_motion_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_START_SCENE_CHECK=1
                NFSU_CAREER_TEST_START_SCENE=2303
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 19 0)
        set_tests_properties(nfsu_event19_start_motion_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        foreach(nfsu_start_view cinematic game skip steering)
            set(nfsu_start_view_env)
            if(nfsu_start_view STREQUAL "game")
                list(APPEND nfsu_start_view_env NFSU_CAREER_START_GAME_CAMERA=1)
            elseif(nfsu_start_view STREQUAL "skip")
                list(APPEND nfsu_start_view_env NFSU_CAREER_START_SKIP=1)
            elseif(nfsu_start_view STREQUAL "steering")
                list(APPEND nfsu_start_view_env NFSU_CAREER_TEST_START_SCENE=2303)
            endif()
            add_test(NAME nfsu_event48_start_wheels_${nfsu_start_view}_retail
                COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_START_SCENE_CHECK=1
                    NFSU_CAREER_START_WHEELS_CHECK=1 NFSU_CAREER_TEST_CAR=RSX ${nfsu_start_view_env}
                    $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 48 0)
            set_tests_properties(nfsu_event48_start_wheels_${nfsu_start_view}_retail PROPERTIES LABELS retail
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_tournament_start_skip_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_START_SCENE_CHECK=1
                NFSU_CAREER_TEST_ROUND=1 NFSU_CAREER_START_SKIP=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 6 0)
        set_tests_properties(nfsu_tournament_start_skip_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_race_start_camera_retail COMMAND nfsu_start_crowd_check "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_nis_start_ground_retail COMMAND nfsu_nis_start_ground_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_nis_start_ground_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_race_finish_hud_retail COMMAND nfsu_race_finish_hud_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_finish_hud_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        set_tests_properties(nfsu_race_start_camera_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        add_test(NAME nfsu_frontend_retail COMMAND nfsu_frontend_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_frontend_music_transition_retail COMMAND nfsu_frontend_music_transition_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_frontend_music_transition_retail PROPERTIES LABELS "retail"
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        set_tests_properties(nfsu_frontend_retail PROPERTIES LABELS "retail"
            FIXTURES_REQUIRED nfsu_retail_read_only)
        add_test(NAME nfsu_event0_setup_retail COMMAND nfsu_event0_setup_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_event0_setup_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        set_tests_properties(nfsu_stability_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        add_test(NAME nfsu_performance_levels_retail COMMAND nfsu_performance_levels_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_performance_levels_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 180)
        # The playable inventory of issue #315: every racer resolved, read,
        # prepared, skinned, rendered, encoded, shadowed, handling-decoded and
        # driven through the real paths the applications use, plus A/B/A
        # reload, absent-pack and invalid-name refusals and the Switch race
        # load path with a selected car. tests/car_selection_tests.cpp.
        add_test(NAME nfsu_car_selection_retail COMMAND nfsu_car_selection_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_car_selection_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 1800)
        add_test(NAME nfsu_lamp_variants_retail
            COMMAND nfsu_lamp_variants_check "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_lamp_variants_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 600)
        # The free-driving Eddie Skyline of the owner request: the FE_SKYLINE
        # preset prepared through both the menu and the dressed race paths and
        # compared mechanically, plus the Switch race load with the dress.
        # tests/freeride_skyline_tests.cpp.
        add_test(NAME nfsu_freeride_skyline_retail
            COMMAND nfsu_freeride_skyline_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_freeride_skyline_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 1800)
        # The desktop viewer's own stock-car path resolves every material
        # texture for the alias-needing cars and stays equivalent to the
        # stock-frame path (issue #315 round 4 F2).
        # tests/viewer_car_materials_retail.cmake.
        add_test(NAME nfsu_viewer_car_materials_retail
            COMMAND ${CMAKE_COMMAND} -DVIEWER=$<TARGET_FILE:nfsu_viewer>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DWORK=${nfsu_retail_work}/viewer_car_materials
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_car_materials_retail.cmake
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        set_tests_properties(nfsu_viewer_car_materials_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 600)
        add_test(NAME nfsu_performance_replay_retail COMMAND nfsu_performance_replay_tests
            "${NFSU_RETAIL_ROOT}" ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/performance1.txt)
        set_tests_properties(nfsu_performance_replay_retail PROPERTIES
            FIXTURES_REQUIRED nfsu_retail_read_only LABELS retail TIMEOUT 600)

        # The replay, the command cache against the reference path, every
        # sampled frame's draws and uploads, the per-step stream and result
        # pins (RaceRun::matches_event1_replay) and the persistent and GPU
        # budgets: docs/SWITCH_RACE.md.
        add_test(NAME nfsu_race_run_retail
            COMMAND nfsu_race_run_tests
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --sample-draws)
        add_test(NAME nfsu_race_run_retail_linear
            COMMAND nfsu_race_run_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --sample-draws --texture-filter linear)
        add_test(NAME nfsu_texture_filter_retail
            COMMAND ${CMAKE_COMMAND}
                -DPYTHON=${Python3_EXECUTABLE}
                -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tools/texture_filter_evidence.py
                -DCOMPARE=$<TARGET_FILE:nfsu_texture_filter_compare>
                -DREFERENCES=${CMAKE_CURRENT_SOURCE_DIR}/include/nfsu/texture_filter_reference.h
                -DDIAGNOSTIC_RECORDING=${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/texture_filter_v2.txt
                -DRACE=$<TARGET_FILE:nfsu_race>
                "-DROOT=${NFSU_RETAIL_ROOT}" -DWORK=${nfsu_retail_work}
                -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/texture_filter_expected.txt
                -DRECORDING=${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/texture_filter_retail.cmake)
        add_test(NAME nfsu_race_run_retail_linear_shading
            COMMAND nfsu_race_run_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --sample-draws --texture-filter linear --car-shading)
        add_test(NAME nfsu_race_run_retail_glows
            COMMAND nfsu_race_run_tests
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --sample-draws --glows)
        # The fixed-pose frames' retained C++ allocations, over the cached and
        # the reference path: docs/SWITCH_PERFORMANCE.md. Its timings are
        # printed, never asserted.
        add_test(NAME nfsu_race_run_retail_profile
            COMMAND nfsu_race_run_tests
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --profile)
        add_test(NAME nfsu_race_run_retail_profile_reference
            COMMAND nfsu_race_run_tests
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                "${NFSU_RETAIL_ROOT}" --profile-reference)
        # tools/race_replay_check.py over this build's nfsu_race: the 16 race
        # frame pins, the result lines, the state file, the 120 Hz trajectory
        # and the regenerated recording: docs/DESKTOP_RACE.md.
        add_test(NAME nfsu_race_replay_check
            COMMAND ${CMAKE_COMMAND}
                    -DPYTHON=${Python3_EXECUTABLE}
                    -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tools/race_replay_check.py
                    -DRACE=$<TARGET_FILE:nfsu_race>
                    -DPROBE=$<TARGET_FILE:nfsu_probe>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DOUT_PARENT=${nfsu_retail_work}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_replay_check.cmake)
        add_test(NAME nfsu_race_particle_frame_guards
            COMMAND ${CMAKE_COMMAND}
                -DRACE_EXE=$<TARGET_FILE:nfsu_race>
                -DREPLAY=${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                -DWORK_ROOT=${nfsu_retail_work}
                "-DROOT=${NFSU_RETAIL_ROOT}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/race_particle_frame_guards.cmake)
        add_test(NAME nfsu_race_replay_check_glows
            COMMAND ${CMAKE_COMMAND}
                    -DPYTHON=${Python3_EXECUTABLE}
                    -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tools/race_replay_check.py
                    -DRACE=$<TARGET_FILE:nfsu_race>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DOUT_PARENT=${nfsu_retail_work}/race-replay-glows
                    -DGLOWS=ON
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_replay_check.cmake)
        add_test(NAME nfsu_race_shading_replay_check
            COMMAND ${CMAKE_COMMAND}
                    -DPYTHON=${Python3_EXECUTABLE}
                    -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tools/race_replay_check.py
                    -DRACE=$<TARGET_FILE:nfsu_race>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DOUT_PARENT=${nfsu_retail_work}/race-replay-shading
                    -DCAR_SHADING=ON
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_replay_check.cmake)
        add_test(NAME nfsu_race_shading_glows_replay_check
            COMMAND ${CMAKE_COMMAND}
                    -DPYTHON=${Python3_EXECUTABLE}
                    -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/tools/race_replay_check.py
                    -DRACE=$<TARGET_FILE:nfsu_race>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DOUT_PARENT=${nfsu_retail_work}/race-replay-shading-glows
                    -DCAR_SHADING=ON
                    -DGLOWS=ON
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_replay_check.cmake)
        # The stock car's recorded draws against the CPU reference trace in
        # both material modes, and the stock frame pins of
        # include/nfsu/stock_frame.h: docs/DRAW_COMMANDS.md.
        add_test(NAME nfsu_draw_commands_retail
            COMMAND nfsu_draw_commands_retail "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_viewer_skin_shading_retail
            COMMAND ${CMAKE_COMMAND} -DVIEWER=$<TARGET_FILE:nfsu_viewer>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DWORK=${nfsu_retail_work}/viewer-skin-shading
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_skin_shading_retail.cmake)
        # The same two frames through the application's calls, compared with
        # the same constants: docs/SWITCH_BUILD.md.
        add_test(NAME nfsu_stock_frame_retail
            COMMAND ${CMAKE_COMMAND} -DTESTS=$<TARGET_FILE:nfsu_stock_frame_tests>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/include/nfsu/stock_frame.h
                    -DPAINTED=0
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_stock_frame.cmake)
        add_test(NAME nfsu_stock_frame_painted_retail
            COMMAND ${CMAKE_COMMAND} -DTESTS=$<TARGET_FILE:nfsu_stock_frame_tests>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DHEADER=${CMAKE_CURRENT_SOURCE_DIR}/include/nfsu/stock_frame.h
                    -DPAINTED=1
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_stock_frame.cmake)
        # The 56 MiB loader ceilings: the whole race load and the track slice
        # load, every allocation counted: docs/SWITCH_RACE.md and
        # docs/SWITCH_TRACK.md.
        add_test(NAME nfsu_race_loader_peak_retail
            COMMAND nfsu_race_loader_peak_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_track_loader_peak_retail
            COMMAND nfsu_track_loader_peak_tests "${NFSU_RETAIL_ROOT}")
        # The event 1 track slice: the spillover and texture pins and the
        # sampled path's frame, contact and draw pins: docs/SWITCH_TRACK.md.
        add_test(NAME nfsu_track_slice_retail
            COMMAND nfsu_track_slice_tests "${NFSU_RETAIL_ROOT}")
        # The shipped racing line of track 1003: docs/RACING_LINE.md.
        add_test(NAME nfsu_ai_selection_retail COMMAND nfsu_ai_selection_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_ai_selection_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        add_test(NAME nfsu_ai_catchup_rank_retail COMMAND nfsu_ai_catchup_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_ai_catchup_rank_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        add_test(NAME nfsu_racing_line_retail
            COMMAND nfsu_racing_line_tests "${NFSU_RETAIL_ROOT}")
        # The bounded index of the race music: docs/RACE_AUDIO.md.
        add_test(NAME nfsu_race_skid_retail COMMAND nfsu_race_skid_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_race_skid_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        add_test(NAME nfsu_race_audio_retail
            COMMAND nfsu_race_audio_tests "${NFSU_RETAIL_ROOT}")
        # Actual executable witnesses for the owner audit. Each retains its
        # declared input/output boundaries; native agreement is not live parity.
        add_test(NAME nfsu_traffic_model_retail COMMAND nfsu_traffic_model_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_model_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        foreach(nfsu_owner_native race_audio_mix audio_position traffic_audio
                traffic_position remote_position remote_script human_engine human_camera_balance human_profiles human_shift_feedback turbo_audio traffic_model traffic_junction)
            add_test(NAME nfsu_${nfsu_owner_native}_native_retail
                COMMAND ${Python3_EXECUTABLE} -B
                    ${PROJECT_SOURCE_DIR}/tools/${nfsu_owner_native}_native.py
                    "${NFSU_RETAIL_ROOT}")
            set_tests_properties(nfsu_${nfsu_owner_native}_native_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
                WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_career_full_retail
            COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/career_full_retail.py
                --app $<TARGET_FILE:nfsu_career_races_tests> --root "${NFSU_RETAIL_ROOT}" --work ${nfsu_retail_work})
        set_tests_properties(nfsu_career_full_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 1800)
        add_test(NAME nfsu_career_critical_flow_retail
            COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/career_full_retail.py
                --app $<TARGET_FILE:nfsu_career_races_tests> --root "${NFSU_RETAIL_ROOT}"
                --work ${nfsu_retail_work} --critical-finish)
        set_tests_properties(nfsu_career_critical_flow_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 420)
        add_test(NAME nfsu_split_screen_retail
            COMMAND $<TARGET_FILE:nfsu_lan_probe> --root "${NFSU_RETAIL_ROOT}" --split-screen)
        set_tests_properties(nfsu_split_screen_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
        add_test(NAME nfsu_lan_camera_retail
            COMMAND nfsu_lan_camera_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_lan_camera_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 90)
        # The software rasterizer makes the complete garage flow expensive
        # in Default. Run it in Release, alongside the full draw checks.
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            add_test(NAME nfsu_career_garage_live_retail
                COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/career_trade_retail.py
                    --app $<TARGET_FILE:nfsu_career_tests> --root "${NFSU_RETAIL_ROOT}"
                    --work ${nfsu_retail_work} --garage)
            set_tests_properties(nfsu_career_garage_live_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        endif()
        add_test(NAME nfsu_career_fixed_native_retail
            COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/original_native_audit.py
                --tool career_fixed_native --root "${NFSU_RETAIL_ROOT}" --work ${nfsu_retail_work}
                --probe $<TARGET_FILE:nfsu_career_races_tests>)
        set_tests_properties(nfsu_career_fixed_native_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 900)
        foreach(nfsu_owner_native ai_driver_wiring race_actor_retirement camera_presentation
                camera_surge career_unique_reward career_tournament career_magazine career_magazine_tasks frontend_magazine_camera nis_start_ground)
            add_test(NAME nfsu_${nfsu_owner_native}_native_retail
                COMMAND ${Python3_EXECUTABLE} -B
                    ${PROJECT_SOURCE_DIR}/tests/original_native_audit.py
                    --tool ${nfsu_owner_native}_native --root "${NFSU_RETAIL_ROOT}"
                    --work ${nfsu_retail_work})
            set_tests_properties(nfsu_${nfsu_owner_native}_native_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
                WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_race_effect_audio_native_retail
            COMMAND ${Python3_EXECUTABLE} -B
                ${PROJECT_SOURCE_DIR}/tests/original_native_audit.py
                --tool race_effect_audio_native_check --root "${NFSU_RETAIL_ROOT}"
                --work ${nfsu_retail_work} --probe $<TARGET_FILE:nfsu_effect_audio_probe>)
        set_tests_properties(nfsu_race_effect_audio_native_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)

        add_test(NAME nfsu_engine_raw_gain_native_retail
            COMMAND ${Python3_EXECUTABLE} -B
                ${PROJECT_SOURCE_DIR}/tests/original_native_audit.py
                --tool engine_audio_native_check --root "${NFSU_RETAIL_ROOT}"
                --work ${nfsu_retail_work} --probe $<TARGET_FILE:nfsu_engine_audio_check>)
        set_tests_properties(nfsu_engine_raw_gain_native_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        add_test(NAME nfsu_race_boost_retail
            COMMAND nfsu_race_boost_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_race_style_retail
            COMMAND nfsu_race_style_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_drift_state_retail
            COMMAND nfsu_drift_state_check
                "${PROJECT_SOURCE_DIR}/tests/recordings/drift-combo-native.txt" "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_drift_hud_retail
            COMMAND nfsu_drift_track_check "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_drift_finish_retail
            COMMAND nfsu_drift_track_check "${NFSU_RETAIL_ROOT}" --finish)
        add_test(NAME nfsu_car_shadow_roster_retail
            COMMAND nfsu_career_tests "${NFSU_RETAIL_ROOT}" "${nfsu_retail_work}" shadow-roster)
        add_test(NAME nfsu_start_car_wheels_retail
            COMMAND nfsu_start_car_wheels_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_start_car_wheels_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        add_test(NAME nfsu_car_shadow_silhouette_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_SHADOW_SILHOUETTE=1
                NFSU_CAREER_SHADOW_WITNESS=1 NFSU_CAREER_TEST_CAR=INTEGRA
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 0 0)
        add_test(NAME nfsu_car_shadow_silhouette_sprint_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_SHADOW_SILHOUETTE=1
                NFSU_CAREER_ZONE_BACKING=1 $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 2 0)
        set_tests_properties(nfsu_car_shadow_silhouette_retail nfsu_car_shadow_silhouette_sprint_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        add_test(NAME nfsu_car_glass_order_retail
            COMMAND nfsu_career_races_tests "${NFSU_RETAIL_ROOT}" --car-glass-order)
        set_tests_properties(nfsu_car_glass_order_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        add_test(NAME nfsu_career_dry_scene_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_DRY_SCENE=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 2 0)
        add_test(NAME nfsu_career_finish_backing_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_ZONE_BACKING=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 2 0)
        add_test(NAME nfsu_freedrive_zone_backing_retail
            COMMAND ${CMAKE_COMMAND} -E env NFSU_CAREER_SCENE_CHECK=1 NFSU_CAREER_ZONE_BACKING=1
                $<TARGET_FILE:nfsu_career_races_tests> "${NFSU_RETAIL_ROOT}" 1 0)
        set_tests_properties(nfsu_drift_finish_retail nfsu_car_shadow_roster_retail nfsu_career_dry_scene_retail nfsu_career_finish_backing_retail nfsu_freedrive_zone_backing_retail PROPERTIES
            LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} TIMEOUT 180)
        add_test(NAME nfsu_drift_popup_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drift_popup_native.py" "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_remote_shift_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/remote_shift_native.py" "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_remote_gain_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/remote_gain_native.py" "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_ai_traffic_intersection_retail COMMAND nfsu_ai_traffic_intersection_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_traffic_intersection_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_intersection_native.py" "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_path_query_selection_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/path_query_selection_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_path_query_selection_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_remote_turbo_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/remote_turbo_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_remote_turbo_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_contact_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_contact_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_contact_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_steering_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_steering_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_steering_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_ai_context_horizon_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/ai_context_horizon_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_ai_context_horizon_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_density_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_density_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_density_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_strategy_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_strategy_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_strategy_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_lane_step_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_lane_step_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_lane_step_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_lane_exhaustion_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_lane_exhaustion_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_lane_exhaustion_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_drag_human_publication_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/drag_human_publication_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_drag_human_publication_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_recovery_paths_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/ai_recovery_path_vectors.py"
                --root "${NFSU_RETAIL_ROOT}" --check-fixture
                --output "${PROJECT_SOURCE_DIR}/tests/ai_recovery_path_native.inc"
                --evidence "${CMAKE_CURRENT_BINARY_DIR}/nfsu_recovery_paths_native.json")
        set_tests_properties(nfsu_recovery_paths_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_recovery_control_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/recovery_control_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_recovery_control_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_collision_position_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/collision_position_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_collision_position_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_career_magazine_lifecycle_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/career_magazine_lifecycle_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_career_magazine_lifecycle_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_collision_admission_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/collision_admission_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_collision_admission_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_collision_voice_pool_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/collision_voice_pool_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_collision_voice_pool_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_collision_bank_random_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/collision_bank_random_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_collision_bank_random_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_world_pair_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/world_pair_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_world_pair_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_world_path_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_world_path_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_world_path_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_human_world_path_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/human_world_path_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_human_world_path_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_motion_prediction_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/motion_prediction_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_motion_prediction_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_lane_permission_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_lane_permission_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_lane_permission_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        foreach(event 5 6)
            add_test(NAME nfsu_traffic_lights_retail_${event}
                COMMAND nfsu_traffic_lights_retail_tests "${NFSU_RETAIL_ROOT}" ${event})
            set_tests_properties(nfsu_traffic_lights_retail_${event} PROPERTIES LABELS retail
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_traffic_lights_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_lights_native.py" --root "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_lights_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_reaction_retail COMMAND nfsu_traffic_reaction_retail_tests "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_reaction_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        foreach(event 0 12 14)
            add_test(NAME nfsu_traffic_height_approach_event${event}_retail
                COMMAND nfsu_traffic_height_retail_tests "${NFSU_RETAIL_ROOT}" ${event} 9000)
            set_tests_properties(nfsu_traffic_height_approach_event${event}_retail PROPERTIES LABELS retail
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180)
        endforeach()
        add_test(NAME nfsu_traffic_avoidance_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_avoidance_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_avoidance_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_stop_action_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_stop_action_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_stop_action_native_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_intersection_geometry_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_intersection_geometry_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_intersection_geometry_native_retail PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nfsu_ai_traffic_intersection_retail nfsu_traffic_intersection_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_ai_traffic_context_retail COMMAND nfsu_ai_traffic_context_tests "${NFSU_RETAIL_ROOT}")
        add_test(NAME nfsu_traffic_context_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_context_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_ai_traffic_context_retail nfsu_traffic_context_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_traffic_owner_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/traffic_owner_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_traffic_owner_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_test(NAME nfsu_human_gain_native_retail
            COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/human_gain_native.py" "${NFSU_RETAIL_ROOT}")
        set_tests_properties(nfsu_human_gain_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nfsu_remote_gain_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nfsu_remote_shift_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nfsu_drift_state_retail nfsu_drift_hud_retail nfsu_drift_popup_native_retail
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 180
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nfsu_race_style_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        set_tests_properties(nfsu_race_boost_retail PROPERTIES LABELS retail
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
        # The event 1 sky: its inventory, the overview and street frame pins
        # and the complete CPU/GPU draw trace (issue #184): docs/SKY_FOG.md.
        add_test(NAME nfsu_sky_fog_retail
            COMMAND ${CMAKE_COMMAND} -DSKY_FOG=$<TARGET_FILE:nfsu_sky_fog_retail>
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -DOUT_PARENT=${nfsu_retail_work}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/retail_sky_fog.cmake)
        # The three tuned 240SX frame pins through nfsu_viewer and the
        # Switch CPU path (issue #229): docs/INSTALLED_PARTS.md.
        add_test(NAME nfsu_tuned_frame_retail
            COMMAND ${CMAKE_COMMAND} -DVIEWER=$<TARGET_FILE:nfsu_viewer>
                    -DTESTS=$<TARGET_FILE:nfsu_stock_frame_tests>
                    -DWORK=${nfsu_retail_work}/tuned-frame
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/tuned_frame_retail.cmake)
        # The tuned race uses the same explicit selection as the viewer:
        # replay pins, every cached/reference draw, and the existing 56 MiB
        # race loader bound. Each command receives the configure-time root.
        foreach(nfsu_tuned_race_mode replay draws loader)
            add_test(NAME nfsu_tuned_race_${nfsu_tuned_race_mode}_retail
                COMMAND ${CMAKE_COMMAND}
                    -DPYTHON=${Python3_EXECUTABLE}
                    -DSOURCE=${PROJECT_SOURCE_DIR}
                    -DWORK=${nfsu_retail_work}/tuned-race
                    -DRACE=$<TARGET_FILE:nfsu_race>
                    -DRUN_TESTS=$<TARGET_FILE:nfsu_race_run_tests>
                    -DLOADER_TESTS=$<TARGET_FILE:nfsu_race_loader_peak_tests>
                    -DMODE=${nfsu_tuned_race_mode}
                    "-DROOT=${NFSU_RETAIL_ROOT}"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/tuned_race_retail.cmake)
        endforeach()
        set_tests_properties(
            nfsu_tuned_race_replay_retail nfsu_tuned_race_draws_retail
            nfsu_tuned_race_loader_retail
            PROPERTIES LABELS "retail;tuned-race"
            FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 3600)
        # The retail files each set of the asset check names, against their
        # pinned sizes and SHA-256s; it exits 0 only when every file matches:
        # docs/SWITCH_ASSETS.md.
        foreach(nfsu_asset_set first-lap stock-car event-1)
            add_test(NAME nfsu_probe_asset_check_retail_${nfsu_asset_set}
                COMMAND nfsu_probe asset-check "${NFSU_RETAIL_ROOT}"
                        --set ${nfsu_asset_set})
        endforeach()
        # The retail PCM pin of tests/audio_retail_expected.txt:
        # docs/AUDIO_FORMATS.md.
        add_test(NAME nfsu_audio_retail
            COMMAND ${CMAKE_COMMAND}
                -DAUDIO_DUMP=$<TARGET_FILE:nfsu_audio_dump>
                -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_retail_expected.txt
                -DWORK=${nfsu_retail_work}
                "-DRETAIL_ROOT=${NFSU_RETAIL_ROOT}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/audio_retail.cmake)
        set_tests_properties(
            nfsu_race_run_retail nfsu_race_run_retail_glows
            nfsu_race_run_retail_linear nfsu_race_run_retail_linear_shading
            nfsu_texture_filter_retail
            nfsu_race_run_retail_profile
            nfsu_race_run_retail_profile_reference nfsu_race_replay_check
            nfsu_race_particle_frame_guards
            nfsu_race_replay_check_glows
            nfsu_race_shading_replay_check nfsu_race_shading_glows_replay_check
            nfsu_draw_commands_retail
            nfsu_viewer_skin_shading_retail nfsu_stock_frame_retail
            nfsu_stock_frame_painted_retail nfsu_race_loader_peak_retail
            nfsu_track_loader_peak_retail nfsu_track_slice_retail
            nfsu_racing_line_retail nfsu_race_audio_retail nfsu_audio_retail
            nfsu_sky_fog_retail nfsu_tuned_frame_retail nfsu_probe_asset_check_retail_first-lap
            nfsu_probe_asset_check_retail_stock-car
            nfsu_probe_asset_check_retail_event-1
            PROPERTIES LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only
            TIMEOUT 1800)

        foreach(vehicle_particle_case bursts wheels lifetime pool cpu_size road road_spawn impact owners walls road_visibility landings bottom_birth bottom_motion)
            add_test(NAME nfsu_vehicle_particles_${vehicle_particle_case}_retail
                COMMAND nfsu_race_vehicle_particles_tests "${NFSU_RETAIL_ROOT}" ${vehicle_particle_case})
            set_tests_properties(nfsu_vehicle_particles_${vehicle_particle_case}_retail PROPERTIES
                LABELS retail FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 60)
        endforeach()

        foreach(filter legacy linear)
            foreach(shading generic shaded)
                set(effect_test "nfsu_race_effect_retail_${filter}_${shading}")
                add_test(NAME ${effect_test} COMMAND nfsu_race_effect_retail_tests
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                    "${NFSU_RETAIL_ROOT}" ${filter} ${shading})
                set_tests_properties(${effect_test} PROPERTIES LABELS retail
                    FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 1800)
            endforeach()
        endforeach()

        # The whole race with every frame's cached commands compared with the
        # reference path, and every sample of the track slice's path.
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            add_test(NAME nfsu_race_run_retail_full_draws
                COMMAND nfsu_race_run_tests
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/recordings/event1.txt
                    "${NFSU_RETAIL_ROOT}" --full-draws --texture-filter linear --car-shading)
            add_test(NAME nfsu_track_slice_retail_full
                COMMAND nfsu_track_slice_tests "${NFSU_RETAIL_ROOT}" --full)
            set_tests_properties(
                nfsu_race_run_retail_full_draws nfsu_track_slice_retail_full
                PROPERTIES LABELS "retail;retail-full"
                FIXTURES_REQUIRED nfsu_retail_read_only TIMEOUT 3600)
        endif()
    endif()
endif()

if(NFSU_BUILD_TESTS)
    add_executable(nfsu_car_contact_tests tests/car_contact_tests.cpp)
    target_link_libraries(nfsu_car_contact_tests PRIVATE nfsu_car_contact)
    nfsu_enable_warnings(nfsu_car_contact_tests)
    add_test(NAME nfsu_car_contact_tests COMMAND nfsu_car_contact_tests)
endif()
