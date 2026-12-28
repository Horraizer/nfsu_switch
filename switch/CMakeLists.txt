# The Nintendo Switch targets. This directory is configured only through
# cmake/switch-toolchain.cmake, in place of the desktop build; see the branch
# in the top-level CMakeLists.txt and docs/SWITCH_BUILD.md.

# The minimal application (issue #45). devkitPro's platform file adds libnx
# to every link, and nx_create_nro packages the ELF with the libnx default
# icon and the NACP generated here. It is the proof that the toolchain
# works, not a feature.
add_executable(nfsu_switch_app
    main.cpp
)

target_compile_features(nfsu_switch_app PRIVATE cxx_std_17)
nfsu_enable_warnings(nfsu_switch_app)

nx_generate_nacp(
    OUTPUT nfsu_switch_app.nacp
    NAME "nfsu_switch"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_app
    NACP nfsu_switch_app.nacp)

# The stock 240SX drawn by the CPU reference renderer on the console (issue
# #141), painted with the runtime body skin and orbited with the left stick
# (issue #148). It links the car-path libraries the top-level CMakeLists.txt
# declares for both configures (cmake/car_libraries.cmake), so its scene,
# skin, camera, frame and hash come from the same sources, compiled with the
# same options, as the desktop's. It reads six files from the SD card, shows
# the frame through a libnx framebuffer and reports on stdout, which nxlink
# carries to the PC; it writes no file.
add_executable(nfsu_switch_car
    car_main.cpp
)

target_link_libraries(nfsu_switch_car
    PRIVATE nfsu_stock_frame nfsu_stock_view nfsu_screen_text)
# gnu++17, as the libraries it links are compiled on the console; the
# comment at the end of cmake/car_libraries.cmake says why it is named.
set_target_properties(nfsu_switch_car PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_car)

nx_generate_nacp(
    OUTPUT nfsu_switch_car.nacp
    NAME "nfsu_switch_car"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_car
    NACP nfsu_switch_car.nacp)

# The offline shader pipeline (issue #49). Every stage source a manifest
# names is compiled once by uam into a .dksh blob, with the TGSI uam writes
# beside it, and every manifest is then checked against the blobs of its two
# stages; a finding fails the build. Nothing compiles a shader at run time:
# deko3d has no shader compiler, and nothing here links one.
# docs/SHADER_PIPELINE.md.
include(${PROJECT_SOURCE_DIR}/cmake/shader_manifest.cmake)

# cmake/switch-toolchain.cmake has already refused an SDK without uam; this
# is for a configure made with devkitPro's own toolchain file instead.
if(NOT NX_UAM_EXE)
    message(FATAL_ERROR
        "uam, the offline deko3d shader compiler, was not found. Configure with "
        "-DCMAKE_TOOLCHAIN_FILE=cmake/switch-toolchain.cmake, which names every "
        "missing SDK piece and where it looked (docs/SWITCH_BUILD.md).")
endif()

file(GLOB NFSU_SHADER_MANIFESTS CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/shaders/*.manifest)
set(NFSU_SHADER_CHECKER ${PROJECT_SOURCE_DIR}/cmake/shader_manifest.cmake)
set(NFSU_SHADER_DERIVATIVES ${PROJECT_SOURCE_DIR}/tools/uam_derivatives.py)
set(NFSU_SHADER_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
set(NFSU_SHADER_COMPILED "")
set(NFSU_SHADER_STAMPS "")
set(NFSU_SHADER_PROGRAMS "")

foreach(manifest IN LISTS NFSU_SHADER_MANIFESTS)
    nfsu_shader_manifest_stages(${manifest} program vertex_source fragment_source)
    set(check_arguments "")
    set(check_inputs "")
    set(check_derivatives "")
    foreach(stage IN ITEMS vertex fragment)
        set(source ${${stage}_source})
        get_filename_component(stem ${source} NAME)
        string(REGEX REPLACE "[.]glsl$" "" stem ${stem})
        set(dksh ${NFSU_SHADER_OUTPUT}/${stem}.dksh)
        set(tgsi ${NFSU_SHADER_OUTPUT}/${stem}.tgsi)
        if(NOT stem IN_LIST NFSU_SHADER_COMPILED)
            list(APPEND NFSU_SHADER_COMPILED ${stem})
            if(stage STREQUAL "vertex")
                set(uam_stage vert)
            else()
                set(uam_stage frag)
            endif()
            add_custom_command(
                OUTPUT ${dksh} ${tgsi}
                COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_SHADER_OUTPUT}
                COMMAND ${NX_UAM_EXE} -s ${uam_stage} -o ${dksh}.raw -t ${tgsi} ${source}
                COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES}
                    ${dksh}.raw ${tgsi} ${dksh}
                BYPRODUCTS ${dksh}.raw
                DEPENDS ${source} ${NX_UAM_EXE} ${NFSU_SHADER_DERIVATIVES}
                COMMENT "Compiling ${stem}.glsl with uam"
                VERBATIM)
        endif()
        string(TOUPPER ${stage} stage_upper)
        list(APPEND check_arguments
            -D${stage_upper}_DKSH=${dksh} -D${stage_upper}_TGSI=${tgsi})
        list(APPEND check_inputs ${dksh} ${tgsi})
        list(APPEND check_derivatives COMMAND ${Python3_EXECUTABLE}
            ${NFSU_SHADER_DERIVATIVES} --check ${dksh} ${tgsi})
    endforeach()

    # The stamp is removed before the check and written only when it finds
    # nothing, so a failed check runs again on the next build.
    set(stamp ${NFSU_SHADER_OUTPUT}/${program}.checked)
    add_custom_command(
        OUTPUT ${stamp}
        COMMAND ${CMAKE_COMMAND} -E rm -f ${stamp}
        ${check_derivatives}
        COMMAND ${CMAKE_COMMAND} -DMODE=blob -DMANIFEST=${manifest}
                ${check_arguments} -DSTAMP=${stamp} -P ${NFSU_SHADER_CHECKER}
        DEPENDS ${manifest} ${check_inputs} ${NFSU_SHADER_CHECKER} ${NFSU_SHADER_DERIVATIVES}
        COMMENT "Checking ${program} against its compiled shaders"
        VERBATIM)
    list(APPEND NFSU_SHADER_STAMPS ${stamp})
    list(APPEND NFSU_SHADER_PROGRAMS ${program})
    set(NFSU_SHADER_CHECK_${program} -DMANIFEST=${manifest} ${check_arguments})
endforeach()

add_custom_target(nfsu_switch_shaders ALL DEPENDS ${NFSU_SHADER_STAMPS})
# Separate diagnostic stages; no production manifest or native build change.
set(NFSU_FRONTEND_PROBE_STAGES frontend_probe.vert frontend_probe.frag frontend_probe_textured.frag)
set(NFSU_FRONTEND_PROBE_BLOBS "")
foreach(stage IN LISTS NFSU_FRONTEND_PROBE_STAGES)
    if(stage MATCHES "[.]vert$")
        set(kind vert)
    else()
        set(kind frag)
    endif()
    set(blob ${NFSU_SHADER_OUTPUT}/${stage}.dksh)
    add_custom_command(OUTPUT ${blob} ${NFSU_SHADER_OUTPUT}/${stage}.tgsi
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_SHADER_OUTPUT}
        COMMAND ${NX_UAM_EXE} -s ${kind} -o ${blob} -t ${NFSU_SHADER_OUTPUT}/${stage}.tgsi
            ${CMAKE_CURRENT_SOURCE_DIR}/diagnostic_shaders/${stage}.glsl
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/diagnostic_shaders/${stage}.glsl ${NX_UAM_EXE}
        VERBATIM)
    list(APPEND NFSU_FRONTEND_PROBE_BLOBS ${blob})
endforeach()
if(NFSU_BUILD_TESTS)
    add_custom_target(nfsu_switch_frontend_probe_shaders ALL DEPENDS ${NFSU_FRONTEND_PROBE_BLOBS})
endif()

# This stage may discard only read-only, alpha-blended particle fragments.
set(race_particle ${NFSU_SHADER_OUTPUT}/race_particle.frag)
add_custom_command(OUTPUT ${race_particle}.dksh ${race_particle}.tgsi
    COMMAND ${NX_UAM_EXE} -s frag -o ${race_particle}.raw -t ${race_particle}.tgsi
        ${PROJECT_SOURCE_DIR}/shaders/race_particle.frag.glsl
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} ${race_particle}.raw ${race_particle}.tgsi ${race_particle}.dksh
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check ${race_particle}.dksh ${race_particle}.tgsi
    BYPRODUCTS ${race_particle}.raw
    DEPENDS ${PROJECT_SOURCE_DIR}/shaders/race_particle.frag.glsl ${NX_UAM_EXE} ${NFSU_SHADER_DERIVATIVES}
    VERBATIM)
add_custom_target(nfsu_switch_particle_shader ALL DEPENDS ${race_particle}.dksh)

# Verified constant-color particle streams keep their original geometry/UVs.
set(NFSU_PARTICLE_FLAT_BLOBS "")
foreach(stage IN ITEMS race_particle_flat.vert race_particle_flat.frag)
    get_filename_component(kind ${stage} LAST_EXT)
    string(SUBSTRING ${kind} 1 -1 kind)
    set(flat_stage ${NFSU_SHADER_OUTPUT}/${stage})
    add_custom_command(OUTPUT ${flat_stage}.dksh ${flat_stage}.tgsi
        COMMAND ${NX_UAM_EXE} -s ${kind} -o ${flat_stage}.raw -t ${flat_stage}.tgsi ${PROJECT_SOURCE_DIR}/shaders/${stage}.glsl
        COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} ${flat_stage}.raw ${flat_stage}.tgsi ${flat_stage}.dksh
        COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check ${flat_stage}.dksh ${flat_stage}.tgsi
        BYPRODUCTS ${flat_stage}.raw
        DEPENDS ${PROJECT_SOURCE_DIR}/shaders/${stage}.glsl ${NX_UAM_EXE} ${NFSU_SHADER_DERIVATIVES} VERBATIM)
    list(APPEND NFSU_PARTICLE_FLAT_BLOBS ${flat_stage}.dksh)
endforeach()
add_custom_target(nfsu_switch_particle_flat_shaders ALL DEPENDS ${NFSU_PARTICLE_FLAT_BLOBS})



# Production fullscreen postprocess stages, distinct from diagnostic probes.
set(NFSU_POSTPROCESS_STAGES fxaa.vert fxaa.frag speed_blur.vert speed_blur.frag speed_blur_reduce.frag speed_blur_copy.frag streak_fade.frag streak_copy.frag)
set(NFSU_POSTPROCESS_BLOBS "")
foreach(stage IN LISTS NFSU_POSTPROCESS_STAGES)
    if(stage MATCHES "[.]vert$")
        set(kind vert)
    else()
        set(kind frag)
    endif()
    set(blob ${NFSU_SHADER_OUTPUT}/${stage}.dksh)
    add_custom_command(OUTPUT ${blob} ${NFSU_SHADER_OUTPUT}/${stage}.tgsi
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_SHADER_OUTPUT}
        COMMAND ${NX_UAM_EXE} -s ${kind} -o ${blob} -t ${NFSU_SHADER_OUTPUT}/${stage}.tgsi
            ${CMAKE_CURRENT_SOURCE_DIR}/postprocess_shaders/${stage}.glsl
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/postprocess_shaders/${stage}.glsl ${NX_UAM_EXE}
        VERBATIM)
    list(APPEND NFSU_POSTPROCESS_BLOBS ${blob})
endforeach()
add_custom_target(nfsu_switch_postprocess_shaders ALL DEPENDS ${NFSU_POSTPROCESS_BLOBS})

# Water instances select one of sixteen disjoint scissors. Everything else
# in the vertex stage, including the original projection, is shared.
set(NFSU_HEAVY_WATER_STAGES water_accumulate.frag water_seed.frag water_resolve.frag smoke_depth.frag smoke_resolve.frag)
foreach(stage IN LISTS NFSU_HEAVY_WATER_STAGES)
    set(blob ${NFSU_SHADER_OUTPUT}/${stage}.dksh)
    add_custom_command(OUTPUT ${blob}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_SHADER_OUTPUT}
        COMMAND ${NX_UAM_EXE} -s frag -o ${blob} ${PROJECT_SOURCE_DIR}/shaders/${stage}.glsl
        DEPENDS ${PROJECT_SOURCE_DIR}/shaders/${stage}.glsl ${NX_UAM_EXE} VERBATIM)
endforeach()

set(span_source ${PROJECT_SOURCE_DIR}/shaders/race_particle_flat.vert.glsl)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${span_source})
file(READ ${span_source} span_glsl)
string(REPLACE "#version 460" "#version 460\n#extension GL_ARB_shader_viewport_layer_array : require" span_glsl "${span_glsl}")
string(REPLACE "void main()\n{" "void main()\n{\n    gl_ViewportIndex=gl_InstanceID;" span_glsl "${span_glsl}")
if(NOT span_glsl MATCHES "gl_ViewportIndex=gl_InstanceID;")
    message(FATAL_ERROR "Water span viewport assignment missing")
endif()
set(span_shader ${NFSU_SHADER_OUTPUT}/water_spans.vert)
file(GENERATE OUTPUT ${span_shader}.glsl CONTENT "${span_glsl}")
add_custom_command(OUTPUT ${span_shader}.dksh
    COMMAND ${NX_UAM_EXE} -s vert -o ${span_shader}.dksh ${span_shader}.glsl
    DEPENDS ${span_shader}.glsl ${NX_UAM_EXE} VERBATIM)

if(NFSU_BUILD_TESTS)
    foreach(stage IN LISTS NFSU_POSTPROCESS_STAGES)
        add_test(NAME nfsu_switch_derivatives_${stage}
            COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check
                ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${NFSU_SHADER_OUTPUT}/${stage}.tgsi)
    endforeach()
    add_test(NAME nfsu_uam_derivatives_tests
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/uam_derivatives_tests.py)
    foreach(stage IN ITEMS placed.vert placed_headlight.vert car_shadow.vert car_shadow.frag textured.frag textured_opaque.frag race_particle.frag race_particle_flat.vert race_particle_flat.frag frontend_ui.vert frontend_ui.frag fallback.frag car_shaded.vert car_shaded.frag frontend_car.vert frontend_car.frag sky.vert sky.frag)
        add_test(NAME nfsu_switch_derivatives_${stage}
            COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check
                ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${NFSU_SHADER_OUTPUT}/${stage}.tgsi)
    endforeach()
    # Appended to below, once per program; never set anywhere before this,
    # so without this a stray -DNFSU_SWITCH_TESTS from the invoking
    # environment would reach set_tests_properties along with the real
    # names (review comment 2856, N4).
    set(NFSU_SWITCH_TESTS "")
    # The build step's check again, as a test over the blobs the build
    # wrote, so ctest over this tree reports it by program.
    foreach(program IN LISTS NFSU_SHADER_PROGRAMS)
        add_test(NAME nfsu_switch_shader_${program}
            COMMAND ${CMAKE_COMMAND} -DMODE=blob ${NFSU_SHADER_CHECK_${program}}
                    -P ${NFSU_SHADER_CHECKER})
        list(APPEND NFSU_SWITCH_TESTS nfsu_switch_shader_${program})
    endforeach()

    # The compiled-shader check made to fail: each case compiles copies of
    # the stages with one declaration changed, and the check must name it.
    add_test(NAME nfsu_switch_shader_blob_guards
        COMMAND ${CMAKE_COMMAND} -DUAM=${NX_UAM_EXE}
                -DCHECKER=${NFSU_SHADER_CHECKER}
                -DSHADERS=${PROJECT_SOURCE_DIR}/shaders
                -P ${PROJECT_SOURCE_DIR}/tests/shader_blob_guards.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    # What elf2nro wrote: the NRO header, the asset section and the NACP in
    # it, and the AArch64 ELF it was made from.
    add_test(NAME nfsu_switch_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_app.nro
                -DELF=$<TARGET_FILE:nfsu_switch_app>
                -DTITLE=nfsu_switch
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)

    # The same for the stock-car application.
    add_test(NAME nfsu_switch_car_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_car.nro
                -DELF=$<TARGET_FILE:nfsu_switch_car>
                -DTITLE=nfsu_switch_car
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)

    set_tests_properties(${NFSU_SWITCH_TESTS}
        nfsu_switch_shader_blob_guards nfsu_switch_nro nfsu_switch_car_nro
        PROPERTIES TIMEOUT 60)
endif()

# The asset check of issue #47: whether the SD card holds the retail files
# the first lap needs, shown on screen. It links the manifest and the check
# cmake/asset_libraries.cmake declares for both configures, the console's
# file system service beside them and the screen font, and nothing that
# renders. It reads the config file and the files the set names, for
# reading only, and writes no file. Appended as one block, so that nothing
# above is reordered. docs/SWITCH_ASSETS.md.
add_executable(nfsu_switch_assets
    assets_main.cpp
)

target_link_libraries(nfsu_switch_assets
    PRIVATE nfsu_assets nfsu_posix_file_system nfsu_screen_text)
# gnu++17, as the libraries it links are compiled on the console.
set_target_properties(nfsu_switch_assets PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_assets)

nx_generate_nacp(
    OUTPUT nfsu_switch_assets.nacp
    NAME "nfsu_switch_assets"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_assets
    NACP nfsu_switch_assets.nacp)

# Switch-only hardware code is an application, not a neutral library. The
# recorder/ledger remain in the classified neutral nfsu_draw_commands and
# nfsu_gpu_upload targets. Only checked offline blobs enter this RomFS.
add_executable(nfsu_switch_deko3d deko_main.cpp deko_renderer.cpp)
target_link_libraries(nfsu_switch_deko3d PRIVATE
    nfsu_draw_commands nfsu_stock_frame nfsu_screen_text deko3d)
set_target_properties(nfsu_switch_deko3d PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_deko3d)

set(NFSU_DEKO_ROMFS ${CMAKE_CURRENT_BINARY_DIR}/deko_romfs)
set(NFSU_DEKO_BLOBS "")
foreach(stage IN ITEMS placed.vert placed_headlight.vert car_shadow.vert car_shadow.frag textured.frag textured_opaque.frag race_particle.frag race_particle_flat.vert race_particle_flat.frag frontend_ui.vert frontend_ui.frag fallback.frag car_shaded.vert car_shaded.frag frontend_car.vert frontend_car.frag sky.vert sky.frag)
    set(blob ${NFSU_DEKO_ROMFS}/shaders/${stage}.dksh)
    add_custom_command(OUTPUT ${blob}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_DEKO_ROMFS}/shaders
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${blob}
        DEPENDS ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${NFSU_SHADER_STAMPS}
        VERBATIM)
    list(APPEND NFSU_DEKO_BLOBS ${blob})
endforeach()
add_custom_target(nfsu_switch_deko_romfs DEPENDS ${NFSU_DEKO_BLOBS})
# nx_create_nro runs in this binary directory. Relative asset folders keep
# the Windows native RomFS directory scanner independent of checkout encoding.
# Copy/dependency paths below remain full CMake-managed paths.
set_target_properties(nfsu_switch_deko_romfs PROPERTIES
    DKP_ASSET_FOLDER deko_romfs DKP_ASSET_FILES "${NFSU_DEKO_BLOBS}")
nx_generate_nacp(OUTPUT nfsu_switch_deko3d.nacp NAME "nfsu_switch_deko3d"
    AUTHOR "nfsu_switch contributors" VERSION "0.1.0")
nx_create_nro(nfsu_switch_deko3d NACP nfsu_switch_deko3d.nacp
    ROMFS nfsu_switch_deko_romfs)

if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_switch_deko3d_nro
        COMMAND ${CMAKE_COMMAND}
            -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_deko3d.nro
            -DELF=$<TARGET_FILE:nfsu_switch_deko3d>
            -DTITLE=nfsu_switch_deko3d -DSHADERS=${NFSU_SHADER_OUTPUT}
            -P ${PROJECT_SOURCE_DIR}/tests/switch_deko_romfs_check.cmake)
    set_tests_properties(nfsu_switch_deko3d_nro PROPERTIES TIMEOUT 60)
endif()

if(NFSU_BUILD_TESTS)
    # What elf2nro wrote, as for the other two applications.
    add_test(NAME nfsu_switch_assets_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_assets.nro
                -DELF=$<TARGET_FILE:nfsu_switch_assets>
                -DTITLE=nfsu_switch_assets
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)
    set_tests_properties(nfsu_switch_assets_nro PROPERTIES TIMEOUT 60)
endif()

# The vehicle model on the console (issue #58): runs every built-in scripted
# input sequence of docs/VEHICLE.md through nfsu_vehicle - declared for both
# configures in cmake/vehicle_libraries.cmake - and reports each telemetry
# hash and whether "mixed" is the one pinned on the desktop. Appended as one
# block so that nothing above is reordered; nfsu_vehicle's fused
# multiply-add census is in the census block above.
add_executable(nfsu_switch_vehicle
    vehicle_main.cpp
)

target_link_libraries(nfsu_switch_vehicle PRIVATE nfsu_vehicle)
# gnu++17, as the libraries it links are compiled on the console; the
# comment at the end of cmake/car_libraries.cmake says why it is named.
set_target_properties(nfsu_switch_vehicle PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_vehicle)

nx_generate_nacp(
    OUTPUT nfsu_switch_vehicle.nacp
    NAME "nfsu_switch_vehicle"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_vehicle
    NACP nfsu_switch_vehicle.nacp)

if(NFSU_BUILD_TESTS)
    # The NRO and its ELF, as for the other two applications.
    add_test(NAME nfsu_switch_vehicle_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_vehicle.nro
                -DELF=$<TARGET_FILE:nfsu_switch_vehicle>
                -DTITLE=nfsu_switch_vehicle
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)

    set_tests_properties(nfsu_switch_vehicle_nro PROPERTIES TIMEOUT 60)
endif()

# The driving controls and chase camera of issue #59 inherit the global
# floating-point policy; the whole-tree census covers their objects.
# The application that runs them on the console: the built-in demonstration
# with its hash against the desktop pin, then the pad driving the same
# session live on the text console. It reads no file and writes none.
add_executable(nfsu_switch_drive
    drive_main.cpp
)

target_link_libraries(nfsu_switch_drive PRIVATE nfsu_drive_session nfsu_stock_view)
# gnu++17, as the libraries it links are compiled on the console; the
# comment at the end of cmake/car_libraries.cmake says why it is named.
set_target_properties(nfsu_switch_drive PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_drive)

nx_generate_nacp(
    OUTPUT nfsu_switch_drive.nacp
    NAME "nfsu_switch_drive"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_drive
    NACP nfsu_switch_drive.nacp)

if(NFSU_BUILD_TESTS)
    # The NRO and its ELF, as for the other applications.
    add_test(NAME nfsu_switch_drive_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_drive.nro
                -DELF=$<TARGET_FILE:nfsu_switch_drive>
                -DTITLE=nfsu_switch_drive
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)
    set_tests_properties(nfsu_switch_drive_nro PROPERTIES TIMEOUT 60)
endif()

# Same deko3d draw path, offscreen readback and on-screen CPU comparison.
# No game asset is packaged; only the already-checked offline shaders.
add_executable(nfsu_switch_compare compare_main.cpp deko_renderer.cpp)
target_link_libraries(nfsu_switch_compare PRIVATE
    nfsu_draw_commands nfsu_stock_frame nfsu_screen_text nfsu_frame_compare
    nfsu_race_hud nfsu_stock_view deko3d)
set_target_properties(nfsu_switch_compare PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_compare)
nx_generate_nacp(OUTPUT nfsu_switch_compare.nacp NAME "nfsu_switch_compare"
    AUTHOR "nfsu_switch contributors" VERSION "0.1.0")
nx_create_nro(nfsu_switch_compare NACP nfsu_switch_compare.nacp
    ROMFS nfsu_switch_deko_romfs)
if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_switch_compare_reference_options
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/compare_main.cpp
            -P ${PROJECT_SOURCE_DIR}/tests/switch_compare_reference_options.cmake)
    add_test(NAME nfsu_switch_compare_nro
        COMMAND ${CMAKE_COMMAND}
            -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_compare.nro
            -DELF=$<TARGET_FILE:nfsu_switch_compare>
            -DTITLE=nfsu_switch_compare -DSHADERS=${NFSU_SHADER_OUTPUT}
            -P ${PROJECT_SOURCE_DIR}/tests/switch_deko_romfs_check.cmake)
    set_tests_properties(nfsu_switch_compare_reference_options
        nfsu_switch_compare_nro PROPERTIES TIMEOUT 60)
endif()

# The vehicle on the track on the console (issue #60): runs every built-in
# scenario of docs/VEHICLE_TRACK.md through nfsu_vehicle_track - declared
# for both configures in cmake/vehicle_track_libraries.cmake, with the
# track contact queries it steps on - over the proving ground, and over
# event 1's circuit when its TRACKB file is on the card, and reports each
# telemetry hash and whether it is the one pinned on the desktop. Appended
# as one block so that nothing above is reordered.
add_executable(nfsu_switch_vehicle_track
    vehicle_track_main.cpp
)

target_link_libraries(nfsu_switch_vehicle_track PRIVATE nfsu_vehicle_track)
# gnu++17, as the libraries it links are compiled on the console; the
# comment at the end of cmake/car_libraries.cmake says why it is named.
set_target_properties(nfsu_switch_vehicle_track PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_vehicle_track)

nx_generate_nacp(
    OUTPUT nfsu_switch_vehicle_track.nacp
    NAME "nfsu_switch_vehicle_track"
    AUTHOR "nfsu_switch contributors"
    VERSION "0.1.0")

nx_create_nro(nfsu_switch_vehicle_track
    NACP nfsu_switch_vehicle_track.nacp)

if(NFSU_BUILD_TESTS)
    # The NRO and its ELF, as for the other applications.
    add_test(NAME nfsu_switch_vehicle_track_nro
        COMMAND ${CMAKE_COMMAND}
                -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_vehicle_track.nro
                -DELF=$<TARGET_FILE:nfsu_switch_vehicle_track>
                -DTITLE=nfsu_switch_vehicle_track
                -P ${PROJECT_SOURCE_DIR}/tests/switch_nro_check.cmake)

    set_tests_properties(nfsu_switch_vehicle_track_nro
        PROPERTIES TIMEOUT 60)
endif()

# Event-1 bounded track slice (#54). The RomFS contains only checked shaders.
add_executable(nfsu_switch_track track_main.cpp deko_renderer.cpp)
set(NFSU_TRACK_BUILD_TAG "local" CACHE STRING "Track diagnostic build label for hardware photos")
if(NOT NFSU_TRACK_BUILD_TAG MATCHES "^[A-Za-z0-9._-]+$")
    message(FATAL_ERROR "NFSU_TRACK_BUILD_TAG must be an ASCII identifier")
endif()
target_compile_definitions(nfsu_switch_track PRIVATE NFSU_TRACK_BUILD_TAG="${NFSU_TRACK_BUILD_TAG}")
target_link_libraries(nfsu_switch_track PRIVATE nfsu_track_slice
    nfsu_posix_file_system nfsu_screen_text deko3d)
set_target_properties(nfsu_switch_track PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_track)
nx_generate_nacp(OUTPUT nfsu_switch_track.nacp NAME "nfsu_switch_track"
    AUTHOR "nfsu_switch contributors" VERSION "0.1.0")
nx_create_nro(nfsu_switch_track NACP nfsu_switch_track.nacp
    ROMFS nfsu_switch_deko_romfs)
if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_switch_track_nro
        COMMAND ${CMAKE_COMMAND}
            -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_track.nro
            -DELF=$<TARGET_FILE:nfsu_switch_track>
            -DTITLE=nfsu_switch_track -DSHADERS=${NFSU_SHADER_OUTPUT}
            -P ${PROJECT_SOURCE_DIR}/tests/switch_deko_romfs_check.cmake)
    set_tests_properties(nfsu_switch_track_nro PROPERTIES TIMEOUT 60)
endif()

# Event 1: checked shaders plus authored controller input, never game assets.
set(NFSU_RACE_BUILD_TAG "" CACHE STRING "Race photo label; empty uses track tag or Git HEAD")
# Accept the existing track build command, and repair legacy cached 'local'.
# Reconfigure after changing HEAD when using the automatic Git label.
if(NFSU_RACE_BUILD_TAG STREQUAL "" OR NFSU_RACE_BUILD_TAG STREQUAL "local")
    if(NOT NFSU_TRACK_BUILD_TAG STREQUAL "local")
        set(NFSU_RACE_BUILD_TAG "${NFSU_TRACK_BUILD_TAG}")
    else()
        find_package(Git REQUIRED)
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            OUTPUT_VARIABLE NFSU_RACE_BUILD_TAG OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE NFSU_RACE_TAG_RESULT)
        if(NOT NFSU_RACE_TAG_RESULT EQUAL 0)
            message(FATAL_ERROR "Source exports require -DNFSU_RACE_BUILD_TAG=<build-id>")
        endif()
    endif()
endif()
message(STATUS "Race photo build tag: ${NFSU_RACE_BUILD_TAG}")
if(NOT NFSU_RACE_BUILD_TAG MATCHES "^[A-Za-z0-9._-]+$")
    message(FATAL_ERROR "NFSU_RACE_BUILD_TAG must be an ASCII identifier")
endif()
# Opt-in hardware diagnostic: SDK argument checks plus immediate callback log.
option(NFSU_SWITCH_FRONTEND_PREFLIGHT "Run isolated first-mesh GPU diagnostic stages" OFF)
option(NFSU_SWITCH_SPEED_BLUR_PROBE "Compare full RGBA pass pixels from one active NOS frame" OFF)
option(NFSU_SWITCH_SPIKE_PROBE "Trace per-frame racing spikes" OFF)
option(NFSU_SWITCH_GRID_PROBE "Include the starting grid in the per-frame spike trace" OFF)
option(NFSU_SWITCH_DRAG_START_TRACE "Require an event 4 startup journal" OFF)
foreach(flag IN ITEMS NFSU_SWITCH_SPIKE_PROBE NFSU_SWITCH_GRID_PROBE NFSU_SWITCH_DRAG_START_TRACE)
    if(${flag})
        target_compile_definitions(nfsu_switch_race PRIVATE ${flag}=1)
    endif()
endforeach()
option(NFSU_SWITCH_CAMPAIGN_SWEEP "Start the resumable hardware campaign smoke on launch" OFF)
option(NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP "Exercise finish, results and saves in the campaign sweep" OFF)
option(NFSU_SWITCH_DEKO_DEBUG "Use deko3d debug validation for the race application" OFF)
set(NFSU_SWITCH_RACE_DEKO_LIBRARY deko3d)
if(NFSU_SWITCH_DEKO_DEBUG)
    set(NFSU_SWITCH_RACE_DEKO_LIBRARY deko3dd)
endif()
add_executable(nfsu_switch_race race_main.cpp lan_main.cpp deko_renderer.cpp)
if(NFSU_SWITCH_CAMPAIGN_SWEEP)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_SWITCH_CAMPAIGN_SWEEP=1)
endif()
if(NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP)
    if(NOT NFSU_SWITCH_CAMPAIGN_SWEEP)
        message(FATAL_ERROR "Campaign finish sweep requires NFSU_SWITCH_CAMPAIGN_SWEEP")
    endif()
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP=1)
endif()
option(NFSU_RACE_FPS_OVERLAY "Enable diagnostic FPS overlay by default" OFF)
if(NFSU_RACE_FPS_OVERLAY)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_RACE_FPS_OVERLAY=1)
endif()
option(NFSU_RACE_FXAA "Enable pre-HUD race FXAA for hardware comparison" OFF)
option(NFSU_RACE_MSAA2 "Enable race MSAA 2x without FXAA for hardware comparison" OFF)
option(NFSU_RACE_MSAA8 "Enable race MSAA 8x without FXAA for hardware comparison" OFF)
if((NFSU_RACE_FXAA AND (NFSU_RACE_MSAA2 OR NFSU_RACE_MSAA8)) OR
   (NFSU_RACE_MSAA2 AND NFSU_RACE_MSAA8))
    message(FATAL_ERROR "Select only one race AA mode: FXAA, MSAA2 or MSAA8")
endif()
if(NFSU_RACE_MSAA8)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_RACE_MSAA8=1)
endif()
if(NFSU_RACE_MSAA2)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_RACE_MSAA2=1)
endif()
if(NFSU_RACE_FXAA)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_RACE_FXAA=1)
endif()
target_link_libraries(nfsu_switch_race PRIVATE nfsu_race_run nfsu_race_hud nfsu_assets nfsu_posix_file_system nfsu_screen_text nfsu_stock_view nfsu_race_audio nfsu_frontend nfsu_frontend_music nfsu_intro_movie nfsu_lan_scene ${NFSU_SWITCH_RACE_DEKO_LIBRARY})
if(NFSU_SWITCH_DEKO_DEBUG)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_DEKO_DEBUG_DIAGNOSTICS=1)
endif()
if(NFSU_SWITCH_SPEED_BLUR_PROBE)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_SPEED_BLUR_PROBE=1)
endif()
if(NFSU_SWITCH_FRONTEND_PREFLIGHT)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_FRONTEND_PREFLIGHT=1)
endif()
option(NFSU_SPLIT_DIAGNOSTICS "Record detailed split-screen profiling to SD" OFF)
if(NFSU_SPLIT_DIAGNOSTICS)
    target_compile_definitions(nfsu_switch_race PRIVATE NFSU_SPLIT_DIAGNOSTICS=1)
endif()
target_compile_definitions(nfsu_switch_race PRIVATE NFSU_RACE_BUILD_TAG="${NFSU_RACE_BUILD_TAG}" NFSU_RACE_WORLD_SHADER=1)
set_target_properties(nfsu_switch_race PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_race)
# Keep the probe contract in the full SDK test build. Only a preflight
# NRO should depend on those stages or see them in its staging directory.
if(NFSU_SWITCH_FRONTEND_PREFLIGHT)
    set(race_folder race_romfs_preflight)
else()
    set(race_folder race_romfs_gameplay)
endif()
set(NFSU_RACE_ROMFS ${CMAKE_CURRENT_BINARY_DIR}/${race_folder})
set(NFSU_RACE_ASSETS "")
# Keep material layouts, environment sampling and lamp projection in sync
# with the generic shaders. Compile just the selected main function.
function(nfsu_fast_fragment stage)
    set(src ${PROJECT_SOURCE_DIR}/shaders/${stage}.glsl)
    if(ARGC GREATER 1)
        set(common ${PROJECT_SOURCE_DIR}/shaders/${ARGV1}.frag.glsl)
        set(entry ${PROJECT_SOURCE_DIR}/shaders/${stage}.inc)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${common} ${entry})
        file(READ ${common} original)
        string(FIND "${original}" "${ARGV2}" boundary)
        if(boundary LESS 0)
            message(FATAL_ERROR "Missing fragment specialization boundary in ${common}")
        endif()
        string(SUBSTRING "${original}" 0 ${boundary} prefix)
        file(READ ${entry} body)
        set(src ${CMAKE_CURRENT_BINARY_DIR}/${stage}.glsl)
        file(GENERATE OUTPUT ${src} CONTENT "${prefix}${body}")
    endif()
    add_custom_command(OUTPUT ${NFSU_SHADER_OUTPUT}/${stage}.dksh
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_SHADER_OUTPUT}
        COMMAND ${NX_UAM_EXE} -s frag -o ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${src}
        DEPENDS ${src} ${NX_UAM_EXE} VERBATIM)
    set(NFSU_FAST_STAGES ${NFSU_FAST_STAGES} ${stage} PARENT_SCOPE)
endfunction()
set(NFSU_FAST_STAGES "")
nfsu_fast_fragment(frontend_room.frag)
nfsu_fast_fragment(frontend_sprite.frag)
nfsu_fast_fragment(frontend_body.frag frontend_car "void main()")
nfsu_fast_fragment(race_body.frag car_shaded "// Rounded modulation")
nfsu_fast_fragment(race_glow.frag textured_opaque "// Renderer-only marker fallback.w=3")
nfsu_fast_fragment(race_diffuse.frag textured_opaque "// The Switch build selects")
nfsu_fast_fragment(race_receiver.frag textured_opaque "// The Switch build selects")
set(race_world_source ${PROJECT_SOURCE_DIR}/shaders/textured_opaque.frag.glsl)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${race_world_source})
file(READ ${race_world_source} race_world_glsl)
string(FIND "${race_world_glsl}" "\nvoid main()" race_world_generic_main)
if(race_world_generic_main LESS 0)
    message(FATAL_ERROR "Missing generic textured shader entry point")
endif()
string(SUBSTRING "${race_world_glsl}" 0 ${race_world_generic_main} race_world_glsl)
# Use the same HUD equation as the generic 1024u branch, without its
# unrelated material dispatch. Only race targets package this variant.
string(REPLACE "void raceHudMain()" "void main()" race_hud_glsl "${race_world_glsl}")
set(race_hud ${NFSU_SHADER_OUTPUT}/race_hud.frag)
file(GENERATE OUTPUT ${race_hud}.glsl CONTENT "${race_hud_glsl}\n")
add_custom_command(OUTPUT ${race_hud}.dksh
    COMMAND ${NX_UAM_EXE} -s frag -o ${race_hud}.dksh ${race_hud}.glsl
    DEPENDS ${race_hud}.glsl ${NX_UAM_EXE} VERBATIM)
list(APPEND NFSU_FAST_STAGES race_hud.frag)
string(REPLACE "void raceWorldMain()" "void main()" race_world_glsl "${race_world_glsl}")
set(race_world ${NFSU_SHADER_OUTPUT}/race_world.frag)
file(GENERATE OUTPUT ${race_world}.glsl CONTENT "${race_world_glsl}\n")
add_custom_command(OUTPUT ${race_world}.dksh ${race_world}.tgsi
    COMMAND ${NX_UAM_EXE} -s frag -o ${race_world}.raw -t ${race_world}.tgsi ${race_world}.glsl
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} ${race_world}.raw ${race_world}.tgsi ${race_world}.dksh
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check ${race_world}.dksh ${race_world}.tgsi
    COMMAND ${CMAKE_COMMAND} -DMODE=blob -DMANIFEST=${PROJECT_SOURCE_DIR}/shaders/track_linear_textured.manifest
        -DVERTEX_DKSH=${NFSU_SHADER_OUTPUT}/placed_headlight.vert.dksh -DVERTEX_TGSI=${NFSU_SHADER_OUTPUT}/placed_headlight.vert.tgsi
        -DFRAGMENT_DKSH=${race_world}.dksh -DFRAGMENT_TGSI=${race_world}.tgsi -P ${NFSU_SHADER_CHECKER}
    BYPRODUCTS ${race_world}.raw
    DEPENDS ${race_world}.glsl ${NFSU_SHADER_OUTPUT}/placed_headlight.vert.dksh ${NFSU_SHADER_STAMPS}
        ${NFSU_SHADER_CHECKER} ${NFSU_SHADER_DERIVATIVES} ${NX_UAM_EXE} VERBATIM)
# Narrow world variant for unblended, static-UV, alpha-tested foliage.
string(FIND "${race_world_glsl}" "void main() {" foliage_main)
if(foliage_main LESS 0)
    message(FATAL_ERROR "race world main not found")
endif()
string(SUBSTRING "${race_world_glsl}" 0 ${foliage_main} foliage_glsl)
set(foliage_shader ${NFSU_SHADER_OUTPUT}/leaf_kill.frag)
file(GENERATE OUTPUT ${foliage_shader}.glsl CONTENT "${foliage_glsl}void main() {
    vec2 uv=inTexcoord;
    if(frame.options.x!=0u)uv.y=1.0-uv.y;
    vec4 sampled=texture(baseTexture,uv);
    uint a=uint(sampled.a*255.0+0.5);
    if(a<=170u) discard;
    shadeWorldDiffuse(sampled,a);
}
")
add_custom_command(OUTPUT ${foliage_shader}.dksh ${foliage_shader}.tgsi
    COMMAND ${NX_UAM_EXE} -s frag -o ${foliage_shader}.raw -t ${foliage_shader}.tgsi ${foliage_shader}.glsl
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} ${foliage_shader}.raw ${foliage_shader}.tgsi ${foliage_shader}.dksh
    COMMAND ${Python3_EXECUTABLE} ${NFSU_SHADER_DERIVATIVES} --check ${foliage_shader}.dksh ${foliage_shader}.tgsi
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_cutout_shader.py
        ${race_world}.dksh ${foliage_shader}.dksh ${foliage_shader}.tgsi
    BYPRODUCTS ${foliage_shader}.raw
    DEPENDS ${foliage_shader}.glsl ${race_world}.dksh ${PROJECT_SOURCE_DIR}/tools/check_cutout_shader.py
        ${NFSU_SHADER_DERIVATIVES} ${NX_UAM_EXE} VERBATIM)
set(NFSU_RACE_STAGES placed.vert placed_headlight.vert car_shadow.vert car_shadow.frag textured.frag textured_opaque.frag race_particle.frag race_particle_flat.vert race_particle_flat.frag water_spans.vert ${NFSU_HEAVY_WATER_STAGES} race_world.frag leaf_kill.frag ${NFSU_FAST_STAGES} frontend_ui.vert frontend_ui.frag fallback.frag car_shaded.vert car_shaded.frag frontend_car.vert frontend_car.frag sky.vert sky.frag ${NFSU_POSTPROCESS_STAGES})
if(NFSU_SWITCH_FRONTEND_PREFLIGHT)
    list(APPEND NFSU_RACE_STAGES ${NFSU_FRONTEND_PROBE_STAGES})
endif()
foreach(stage IN LISTS NFSU_RACE_STAGES)
    set(blob ${NFSU_RACE_ROMFS}/shaders/${stage}.dksh)
    add_custom_command(OUTPUT ${blob}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_RACE_ROMFS}/shaders
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${blob}
        DEPENDS ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${NFSU_SHADER_STAMPS} VERBATIM)
    list(APPEND NFSU_RACE_ASSETS ${blob})
endforeach()
set(NFSU_RACE_INPUT ${PROJECT_SOURCE_DIR}/tests/recordings/event1.txt)
add_custom_command(OUTPUT ${NFSU_RACE_ROMFS}/event1.txt
    COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_RACE_ROMFS}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NFSU_RACE_INPUT} ${NFSU_RACE_ROMFS}/event1.txt
    DEPENDS ${NFSU_RACE_INPUT} VERBATIM)
list(APPEND NFSU_RACE_ASSETS ${NFSU_RACE_ROMFS}/event1.txt)
set(NFSU_PERFORMANCE_INPUT ${PROJECT_SOURCE_DIR}/tests/recordings/performance1.txt)
add_custom_command(OUTPUT ${NFSU_RACE_ROMFS}/performance1.txt
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NFSU_PERFORMANCE_INPUT} ${NFSU_RACE_ROMFS}/performance1.txt
    DEPENDS ${NFSU_PERFORMANCE_INPUT} ${NFSU_RACE_ROMFS}/event1.txt VERBATIM)
list(APPEND NFSU_RACE_ASSETS ${NFSU_RACE_ROMFS}/performance1.txt)
add_custom_target(nfsu_switch_race_romfs DEPENDS ${NFSU_RACE_ASSETS})
set_target_properties(nfsu_switch_race_romfs PROPERTIES
    DKP_ASSET_FOLDER ${race_folder} DKP_ASSET_FILES "${NFSU_RACE_ASSETS}")
# libnx NACP display_version is a NUL-terminated 16-byte field.
string(SUBSTRING "${NFSU_RACE_BUILD_TAG}" 0 15 race_display_version)
nx_generate_nacp(OUTPUT nfsu_switch_race.nacp NAME "nfsu_switch_race"
    AUTHOR "nfsu_switch contributors" VERSION "${race_display_version}")
nx_create_nro(nfsu_switch_race NACP nfsu_switch_race.nacp ROMFS nfsu_switch_race_romfs)

# Standalone engineering room. No career menu or save changes are involved.
add_executable(nfsu_switch_lan lan_main.cpp deko_renderer.cpp)
target_link_libraries(nfsu_switch_lan PRIVATE nfsu_lan_scene nfsu_stock_view nfsu_race_audio nfsu_frontend_music nfsu_screen_text ${NFSU_SWITCH_RACE_DEKO_LIBRARY})
target_compile_definitions(nfsu_switch_lan PRIVATE NFSU_RACE_BUILD_TAG="lan-room-r5" NFSU_LAN_STANDALONE=1)
if(NFSU_RACE_FXAA)
    target_compile_definitions(nfsu_switch_lan PRIVATE NFSU_RACE_FXAA=1)
elseif(NFSU_RACE_MSAA2)
    target_compile_definitions(nfsu_switch_lan PRIVATE NFSU_RACE_MSAA2=1)
elseif(NFSU_RACE_MSAA8)
    target_compile_definitions(nfsu_switch_lan PRIVATE NFSU_RACE_MSAA8=1)
endif()
set_target_properties(nfsu_switch_lan PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_lan)
nx_generate_nacp(OUTPUT nfsu_switch_lan.nacp NAME "nfsu_switch_lan"
    AUTHOR "nfsu_switch contributors" VERSION "0.1.0")
nx_create_nro(nfsu_switch_lan NACP nfsu_switch_lan.nacp ROMFS nfsu_switch_race_romfs)
add_executable(nfsu_switch_texture_compare ${PROJECT_SOURCE_DIR}/src/texture_filter_compare_main.cpp
    ${PROJECT_SOURCE_DIR}/src/track_render.cpp deko_renderer.cpp)
target_include_directories(nfsu_switch_texture_compare PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nfsu_switch_texture_compare PRIVATE nfsu_race_run nfsu_posix_file_system nfsu_frame_compare nfsu_screen_text deko3d)
target_compile_definitions(nfsu_switch_texture_compare PRIVATE NFSU_RACE_BUILD_TAG="${NFSU_RACE_BUILD_TAG}")
set_target_properties(nfsu_switch_texture_compare PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
nfsu_enable_warnings(nfsu_switch_texture_compare)
nx_generate_nacp(OUTPUT nfsu_switch_texture_compare.nacp NAME "nfsu_texture_compare"
    AUTHOR "nfsu_switch contributors" VERSION "0.1.0")
set(NFSU_TEXTURE_ROMFS ${CMAKE_CURRENT_BINARY_DIR}/texture_romfs)
set(NFSU_TEXTURE_ASSETS "")
foreach(stage IN ITEMS placed.vert placed_headlight.vert car_shadow.vert car_shadow.frag textured.frag textured_opaque.frag race_particle.frag race_particle_flat.vert race_particle_flat.frag frontend_ui.vert frontend_ui.frag fallback.frag car_shaded.vert car_shaded.frag frontend_car.vert frontend_car.frag sky.vert sky.frag)
    set(blob ${NFSU_TEXTURE_ROMFS}/shaders/${stage}.dksh)
    add_custom_command(OUTPUT ${blob}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_TEXTURE_ROMFS}/shaders
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${blob}
        DEPENDS ${NFSU_SHADER_OUTPUT}/${stage}.dksh ${NFSU_SHADER_STAMPS} VERBATIM)
    list(APPEND NFSU_TEXTURE_ASSETS ${blob})
endforeach()
set(NFSU_TEXTURE_INPUT ${PROJECT_SOURCE_DIR}/tests/recordings/texture_filter_v2.txt)
add_custom_command(OUTPUT ${NFSU_TEXTURE_ROMFS}/texture_filter_v2.txt
    COMMAND ${CMAKE_COMMAND} -E make_directory ${NFSU_TEXTURE_ROMFS}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NFSU_TEXTURE_INPUT} ${NFSU_TEXTURE_ROMFS}/texture_filter_v2.txt
    DEPENDS ${NFSU_TEXTURE_INPUT} VERBATIM)
list(APPEND NFSU_TEXTURE_ASSETS ${NFSU_TEXTURE_ROMFS}/texture_filter_v2.txt)
add_custom_target(nfsu_switch_texture_romfs DEPENDS ${NFSU_TEXTURE_ASSETS})
set_target_properties(nfsu_switch_texture_romfs PROPERTIES
    DKP_ASSET_FOLDER texture_romfs DKP_ASSET_FILES "${NFSU_TEXTURE_ASSETS}")
nx_create_nro(nfsu_switch_texture_compare NACP nfsu_switch_texture_compare.nacp ROMFS nfsu_switch_texture_romfs)
if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_switch_texture_compare_nro COMMAND ${CMAKE_COMMAND}
        -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_texture_compare.nro
        -DELF=$<TARGET_FILE:nfsu_switch_texture_compare> -DTITLE=nfsu_texture_compare
        -DSHADERS=${NFSU_SHADER_OUTPUT} -DREPLAY=${NFSU_TEXTURE_INPUT}
        -DREFERENCES=${PROJECT_SOURCE_DIR}/include/nfsu/texture_filter_reference.h
        -DBUILD_TAG=${NFSU_RACE_BUILD_TAG}
        -P ${PROJECT_SOURCE_DIR}/tests/switch_texture_filter_romfs_check.cmake)
    set_tests_properties(nfsu_switch_texture_compare_nro PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_race_nro COMMAND ${CMAKE_COMMAND}
        -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_race.nro
        -DELF=$<TARGET_FILE:nfsu_switch_race> -DTITLE=nfsu_switch_race
        -DSHADERS=${NFSU_SHADER_OUTPUT} -DREPLAY=${NFSU_RACE_INPUT}
        -DPERFORMANCE_REPLAY=${NFSU_PERFORMANCE_INPUT}
        -DBUILD_TAG=${NFSU_RACE_BUILD_TAG}
        -P ${PROJECT_SOURCE_DIR}/tests/switch_race_romfs_check.cmake)
    set_tests_properties(nfsu_switch_race_nro PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_lan_nro COMMAND ${CMAKE_COMMAND}
        -DNRO=${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_lan.nro
        -DELF=$<TARGET_FILE:nfsu_switch_lan> -DTITLE=nfsu_switch_lan
        -DSHADERS=${NFSU_SHADER_OUTPUT} -DREPLAY=${NFSU_RACE_INPUT}
        -DPERFORMANCE_REPLAY=${NFSU_PERFORMANCE_INPUT}
        -DBUILD_TAG=lan-room-r5
        -P ${PROJECT_SOURCE_DIR}/tests/switch_race_romfs_check.cmake)
    set_tests_properties(nfsu_switch_lan_nro PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_race_embedded_shaders
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_embedded_shaders_tests.py
            --nro ${CMAKE_CURRENT_BINARY_DIR}/nfsu_switch_race.nro
            --replay ${NFSU_RACE_INPUT} --performance-replay ${NFSU_PERFORMANCE_INPUT}
            --stages ${NFSU_RACE_STAGES} --preflight $<BOOL:${NFSU_SWITCH_FRONTEND_PREFLIGHT}>
            --shaders ${NFSU_SHADER_OUTPUT}
            --source ${CMAKE_CURRENT_SOURCE_DIR}/race_main.cpp
            --renderer ${CMAKE_CURRENT_SOURCE_DIR}/deko_renderer.cpp)
    set_tests_properties(nfsu_switch_race_embedded_shaders PROPERTIES TIMEOUT 60)

    # Never stage a diagnostic NRO, including settings inherited from a
    # reused SDK build tree. The engineering targets remain independent.
    set(race_overrides "")
    foreach(flag IN ITEMS NFSU_SWITCH_FRONTEND_PREFLIGHT NFSU_SWITCH_SPEED_BLUR_PROBE
            NFSU_SWITCH_CAMPAIGN_SWEEP NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP
            NFSU_SWITCH_SPIKE_PROBE NFSU_SWITCH_GRID_PROBE NFSU_SWITCH_DRAG_START_TRACE
            NFSU_SWITCH_DEKO_DEBUG NFSU_SPLIT_DIAGNOSTICS NFSU_RACE_FPS_OVERLAY
            NFSU_RACE_FXAA NFSU_RACE_MSAA2 NFSU_RACE_MSAA8)
        if(${flag})
            string(APPEND race_overrides " ${flag}")
        endif()
    endforeach()
    if(race_overrides STREQUAL "")
        # The cache alone cannot see -D switches injected by CXXFLAGS,
        # toolchain flags or response files. Check the actual preprocessing
        # environment of every race translation unit before creating its NRO.
        target_compile_options(nfsu_switch_race PRIVATE
            -include "${CMAKE_CURRENT_SOURCE_DIR}/gameplay_flags.h")
        set(flags_probe "${CMAKE_CURRENT_BINARY_DIR}/release_flags_probe.cpp")
        file(GENERATE OUTPUT "${flags_probe}" CONTENT "// Probe the actual gameplay compile options.\n")
        add_test(NAME nfsu_switch_release_flags COMMAND ${CMAKE_COMMAND}
            "-DCXX=${CMAKE_CXX_COMPILER}" "-DSOURCE=${flags_probe}"
            "-DFLAGS=${CMAKE_CXX_FLAGS} $<$<CONFIG:Release>:${CMAKE_CXX_FLAGS_RELEASE}>"
            "-DOPTIONS=$<TARGET_PROPERTY:nfsu_switch_race,COMPILE_OPTIONS>"
            -P "${PROJECT_SOURCE_DIR}/tests/switch_release_flags.cmake")
    endif()
    add_custom_target(nfsu_switch_release
        COMMAND ${CMAKE_COMMAND} "-DOVERRIDES=${race_overrides}" "-DCONFIG=$<CONFIG>"
            "-DBUILD_DIR=${CMAKE_BINARY_DIR}" "-DCTEST=${CMAKE_CTEST_COMMAND}"
            -P ${PROJECT_SOURCE_DIR}/cmake/switch_release.cmake
        DEPENDS nfsu_switch_race_nro USES_TERMINAL VERBATIM)

    add_test(NAME nfsu_switch_vertex_locations
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_vertex_locations_tests.py
            --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(nfsu_switch_vertex_locations PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_frontend_pass_diagnostics
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_frontend_pass_diagnostics_tests.py
            --source ${CMAKE_CURRENT_SOURCE_DIR}/deko_renderer.cpp)
    set_tests_properties(nfsu_switch_frontend_pass_diagnostics PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_frontend_glow_source_tests
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/frontend_glow_source_tests.py
            --root ${PROJECT_SOURCE_DIR})
    add_test(NAME nfsu_switch_gpu_sample_contract
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_gpu_sample_tests.py
                --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(nfsu_switch_gpu_sample_contract PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_shadow_height_contract
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/car_shadow_shader_tests.py
            --tgsi ${NFSU_SHADER_OUTPUT}/car_shadow.vert.tgsi)
    set_tests_properties(nfsu_switch_shadow_height_contract PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_frontend_profile_contract
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_frontend_profile_tests.py
            --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(nfsu_switch_frontend_profile_contract PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_frontend_samplers
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_frontend_sampler_tests.py
            --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(nfsu_switch_frontend_samplers PROPERTIES TIMEOUT 60)
    add_test(NAME nfsu_switch_frontend_preflight_contract
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/switch_frontend_preflight_tests.py
            --root ${PROJECT_SOURCE_DIR} --shaders ${NFSU_SHADER_OUTPUT})
    set_tests_properties(nfsu_switch_frontend_preflight_contract PROPERTIES TIMEOUT 60)

endif()

if(NFSU_BUILD_TESTS)
    add_test(NAME nfsu_race_effect_source_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/race_effect_source_tests.py
            --root ${CMAKE_SOURCE_DIR})
endif()
