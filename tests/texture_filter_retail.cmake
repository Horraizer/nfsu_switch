# Both filters, shading off/on and three fixed native poses.
cmake_minimum_required(VERSION 3.20)
foreach(required PYTHON SCRIPT RACE ROOT WORK RECORDING DIAGNOSTIC_RECORDING COMPARE REFERENCES)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "FAIL: texture_filter_retail requires ${required}")
    endif()
endforeach()
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef run_id)
# The evidence runner rejects outputs inside the game library. Keep its
# restriction intact even when this checkout lives inside that library.
if(DEFINED ENV{NFSU_FILTER_WORK} AND NOT "$ENV{NFSU_FILTER_WORK}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{NFSU_FILTER_WORK}" WORK)
    if(NOT IS_ABSOLUTE "${WORK}")
        message(FATAL_ERROR "NFSU_FILTER_WORK must be absolute")
    endif()
endif()
set(output "${WORK}/texture-filter-${run_id}")
execute_process(COMMAND "${PYTHON}" "${SCRIPT}" "${ROOT}" "${output}"
    --compare "${COMPARE}" --references "${REFERENCES}" --diagnostic-recording "${DIAGNOSTIC_RECORDING}"
    --race "${RACE}" --recording "${RECORDING}" --references-only
    RESULT_VARIABLE result OUTPUT_VARIABLE text ERROR_VARIABLE error)
if(NOT result EQUAL 0 OR NOT error STREQUAL "" OR
   NOT text MATCHES "PASS: twelve native reference images" OR
   NOT text MATCHES "PASS: before/after retail file manifests equal")
    message(FATAL_ERROR "FAIL: texture filter comparison ${result}\n${text}\n${error}")
endif()
message(STATUS "${text}")
file(REMOVE_RECURSE "${output}")
