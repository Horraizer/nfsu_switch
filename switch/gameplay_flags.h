#pragma once

// Force-included only when the race target has no configured overrides.
// Match the #ifdef checks in the game, including definitions set to zero.
#if defined(NFSU_SWITCH_CAMPAIGN_SWEEP) || defined(NFSU_SWITCH_CAMPAIGN_FINISH_SWEEP) || \
    defined(NFSU_SWITCH_SPIKE_PROBE) || defined(NFSU_SWITCH_GRID_PROBE) || \
    defined(NFSU_SWITCH_DRAG_START_TRACE) || \
    defined(NFSU_FRONTEND_PREFLIGHT) || defined(NFSU_SPEED_BLUR_PROBE) || \
    defined(NFSU_DEKO_DEBUG_DIAGNOSTICS) || defined(NFSU_SPLIT_DIAGNOSTICS) || \
    defined(NFSU_RACE_FPS_OVERLAY) || defined(NFSU_RACE_FXAA) || \
    defined(NFSU_RACE_MSAA2) || defined(NFSU_RACE_MSAA8)
#error "unexpected Switch gameplay override: enable diagnostics through the matching CMake option"
#endif
