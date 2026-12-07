function(check_live_mode event expected)
    execute_process(COMMAND "${RACE}" --root "${ROOT}" --live-smoke --event "${event}"
        --handling-telemetry ${ARGN}
        RESULT_VARIABLE code OUTPUT_VARIABLE output ERROR_VARIABLE diagnostics)
    if(NOT code STREQUAL "0" OR NOT output MATCHES "steering ${expected}[\r\n]"
       OR NOT output MATCHES "event ${event} track [0-9]+ laps [0-9]+ outcome running steps [1-9]")
        message(FATAL_ERROR "Event ${event} expected ${expected}, exit ${code}\n${output}\n${diagnostics}")
    endif()
endfunction()

check_live_mode(13 recovered1)
check_live_mode(64 recovered1)
check_live_mode(105 recovered1)
check_live_mode(1 recovered0)
check_live_mode(13 recovered0 --steering recovered0)
