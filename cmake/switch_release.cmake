# Called by the SDK-only nfsu_switch_release target after building the NRO.
cmake_minimum_required(VERSION 3.21)
if(NOT CONFIG STREQUAL "Release" OR NOT OVERRIDES STREQUAL "")
    message(FATAL_ERROR "Expected a production Release build, got ${CONFIG}${OVERRIDES}")
endif()
set(checks nfsu_switch_release_flags nfsu_switch_race_nro nfsu_switch_race_embedded_shaders)
list(JOIN checks "|" selection)
execute_process(
    COMMAND "${CTEST}" --test-dir "${BUILD_DIR}" --output-on-failure -R "^(${selection})$"
    RESULT_VARIABLE result OUTPUT_VARIABLE report ERROR_VARIABLE errors)
message("${report}${errors}")
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Switch package checks failed")
endif()
# A missing test or skipped test can still return success from CTest.
foreach(check IN LISTS checks)
    if(NOT report MATCHES "Test #[0-9]+: ${check} [ .]+Passed")
        message(FATAL_ERROR "Missing passing SDK test ${check}")
    endif()
endforeach()
set(source "${BUILD_DIR}/switch/nfsu_switch_race.nro")
set(folder "${BUILD_DIR}/release/switch/nfsu-switch")
set(staged "${folder}/NFSU_switch.nro")
file(MAKE_DIRECTORY "${folder}")
file(COPY_FILE "${source}" "${staged}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${source}" "${staged}"
    COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Verified gameplay package ${staged}")
