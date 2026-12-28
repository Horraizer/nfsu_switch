#pragma once
#include "nfsu/frontend_glow_fast.h"
#include <cstring>

namespace nfsu {
// Only the FE tunnel and its mirror receiver have this main-view state.
// No geometric shade, angular alpha, environment lighting or animated UVs.
// Keep sprite, cutout and non-neutral draws on their original shaders.
inline bool frontend_room_fast(const RecordedDrawView& view, const DrawFrameUniform& frame) {
    const auto& d = view.definition;
    const auto& m = view.material;
    const auto& f = frame.options;
    if (f[0] != 0 || f[1] != 1 || f[2] != 8 || f[3] != 0 ||
        d.frontend_sprite_view || d.texture_resource == kNoHandle ||
        d.pipeline.alpha_test != shader_manifest::CompareOp::always ||
        !d.program || std::strcmp(d.program->name, "car_textured") ||
        m.fallback[3] != 1 || m.uv_animation[3] != 0 ||
        m.alpha[0] != 1 || m.alpha[1] != 0 || m.alpha[2] != 0 || m.alpha[3] != 0 ||
        m.environment_range[3] != 0) return false;
    for (unsigned i = 0; i < 3; ++i)
        if (m.environment_min[i] != 0 || m.environment_range[i] != 0) return false;
    return true;
}

// Validate the live material. Different passes may reuse a draw definition.
inline bool frontend_sprite_fast(const RecordedDrawView& view, const DrawFrameUniform& frame) {
    const auto& d = view.definition;
    const auto& m = view.material;
    const auto& f = frame.options;
    if (f[0] != 0 || f[1] != 1 || f[2] != 8 || f[3] != 0 ||
        d.texture_resource == kNoHandle || !d.program ||
        std::strcmp(d.program->name, "car_textured") ||
        d.pipeline.alpha_test != shader_manifest::CompareOp::always) return false;
    // Lamp controller exits before any UV or environment adjustment.
    if (m.alpha[3] == 8) return true;
    if (m.uv_animation[3] != 0 || (m.fallback[3] != 0 && m.fallback[3] != 1 &&
        m.fallback[3] != 3)) return false;
    if (m.environment_range[3] == 1) return frontend_glow_fast(view, frame);
    // Flat garage shadow. The projected race shadow stores height samples
    // in these fields and needs its own program.
    if (m.alpha[3] != 4 || m.fallback[3] != 0 || m.environment_range[3] != 0 ||
        m.environment_min[3] != 0 || m.alpha[1] != 0 || m.alpha[2] != 0 ||
        !(m.alpha[0] >= 0 && m.alpha[0] <= 1)) return false;
    for (unsigned i = 0; i < 3; ++i)
        if (m.environment_min[i] != 0 || m.environment_range[i] != 0) return false;
    return true;
}
} // namespace nfsu
