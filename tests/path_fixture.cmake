cmake_minimum_required(VERSION 3.20)
# Also runnable before a build with cmake -P tests/path_fixture.cmake.
# Use a real non-ASCII parent. Never create a non-ASCII directory for this
# test. A detached ASCII checkout can inherit a file from the real workspace
# through NFSU_PATH_TEST_FILE. Read it only. The viewer acceptance check
# uses the same existing file and missing inputs, as in the argv[3] sweep.
if(DEFINED ENV{NFSU_PATH_TEST_FILE})
    file(TO_CMAKE_PATH "$ENV{NFSU_PATH_TEST_FILE}" cyrillic_input)
elseif(NOT "${CMAKE_CURRENT_BINARY_DIR}" MATCHES "^[ -~]+$" AND
       EXISTS "${CMAKE_CURRENT_BINARY_DIR}/CMakeCache.txt")
    set(cyrillic_input "${CMAKE_CURRENT_BINARY_DIR}/CMakeCache.txt")
elseif(NOT "${CMAKE_CURRENT_LIST_DIR}" MATCHES "^[ -~]+$")
    set(cyrillic_input "${CMAKE_CURRENT_LIST_DIR}/../AGENTS.md")
else()
    message(FATAL_ERROR "ASCII checkout requires NFSU_PATH_TEST_FILE pointing to an existing nonempty text file under a non-ASCII directory")
endif()
if(NOT IS_ABSOLUTE "${cyrillic_input}" OR NOT EXISTS "${cyrillic_input}" OR
   IS_DIRECTORY "${cyrillic_input}")
    message(FATAL_ERROR "Set NFSU_PATH_TEST_FILE to an existing absolute text file under a non-ASCII workspace path")
endif()
file(REAL_PATH "${cyrillic_input}" cyrillic_input)
get_filename_component(cyrillic_dir "${cyrillic_input}" DIRECTORY)
if("${cyrillic_dir}" MATCHES "^[ -~]+$")
    message(FATAL_ERROR "Set NFSU_PATH_TEST_FILE to a text file below a non-ASCII directory")
endif()
file(SIZE "${cyrillic_input}" input_size)
if(input_size LESS 1)
    message(FATAL_ERROR "Path fixture must be nonempty")
endif()
file(SHA256 "${cyrillic_input}" input_hash)
message(STATUS "Read-only path fixture is available")
