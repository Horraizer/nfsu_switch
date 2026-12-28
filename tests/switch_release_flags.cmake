# Use the race target's compile options on a blank file. The guard must
# apply even when a definition comes from outside target_compile_definitions.
cmake_minimum_required(VERSION 3.21)
separate_arguments(global_flags NATIVE_COMMAND "${FLAGS}")
function(probe flag)
    execute_process(COMMAND "${CXX}" ${global_flags} ${OPTIONS} ${flag} -fsyntax-only "${SOURCE}"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(flag STREQUAL "")
        if(NOT result STREQUAL "0")
            message(FATAL_ERROR "Gameplay flag control failed: ${error}")
        endif()
    elseif(result STREQUAL "0" OR NOT error MATCHES "unexpected Switch gameplay override")
        message(FATAL_ERROR "Expected gameplay guard rejection for ${flag}, got ${result}: ${error}")
    endif()
endfunction()

probe("")
foreach(flag IN ITEMS NFSU_SWITCH_CAMPAIGN_SWEEP NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP
        NFSU_SWITCH_SPIKE_PROBE NFSU_SWITCH_GRID_PROBE NFSU_SWITCH_DRAG_START_TRACE
        NFSU_FRONTEND_PREFLIGHT NFSU_SPEED_BLUR_PROBE NFSU_DEKO_DEBUG_DIAGNOSTICS
        NFSU_SPLIT_DIAGNOSTICS NFSU_RACE_FPS_OVERLAY NFSU_RACE_FXAA NFSU_RACE_MSAA2 NFSU_RACE_MSAA8)
    probe("-D${flag}=1")
endforeach()
# The entry point uses #ifdef, so defining the flag as zero is not safe.
probe("-DNFSU_SWITCH_CAMPAIGN_SWEEP=0")
