#pragma once

#include "nfsu/race_particles.h"
#include "nfsu/texture.h"
#include <algorithm>

namespace nfsu::effect_layout {
// The stock headlight in the already parsed GLOBALB also identifies which
// sheet layout the matching INGAMEB uses. No per-texture size guessing.
enum class Layout { regular, ps2, gc, invalid };
constexpr std::uint32_t beam(Layout layout) {
    return layout == Layout::ps2 ? 0x339BA477U :
           layout == Layout::gc ? 0x46CE4E4EU : 0x28EEFA9CU;
}

inline Layout identify(const TexturePackSet& global) {
    Layout result = Layout::invalid;
    for (const auto& pack : global.packs) {
        for (const auto& t : pack.textures) {
            Layout kind;
            if (t.hash == beam(Layout::regular) && t.name == "HEADLIGHTS") kind = Layout::regular;
            else if (t.hash == beam(Layout::ps2) && t.name == "HEADLIGHTSPSX") kind = Layout::ps2;
            else if (t.hash == beam(Layout::gc) && t.name == "HEADLIGHTS2") kind = Layout::gc;
            else continue;
            const unsigned w = kind == Layout::gc ? 64 : 128;
            if (!t.valid || t.width != w || t.height != w/2 || result != Layout::invalid)
                return Layout::invalid;
            result = kind;
        }
    }
    return result;
}

// The shared GPU sheet and software rasterizer both address cells in
// original sheet units. Repeat whole texels during loading to avoid
// cross-cell filtering or a second set of vertex and UV layouts.
inline bool fit(RenderTexture& t, Layout layout, RaceParticleAtlas id) {
    const unsigned i = static_cast<unsigned>(id);
    if (layout == Layout::invalid || i >= kRaceParticleAtlases.size()) return false;
    const auto& dst = kRaceParticleAtlases[i];
    constexpr unsigned gc_scale[] = {2,2,4,2,2,2,8,8,8,8,1,2,2};
    static_assert(sizeof(gc_scale)/sizeof(*gc_scale) == kRaceParticleAtlases.size());
    const unsigned scale = layout == Layout::gc ? gc_scale[i] :
        (layout == Layout::ps2 && id == RaceParticleAtlas::dust ? 2U : 1U);
    if (t.hash != dst.hash || t.width != dst.width/scale || t.height != dst.height/scale ||
        t.storage != RenderTextureStorage::rgba8 || t.mip_count != 1 || !t.usable()) return false;
    if (scale == 1) return true;
    std::vector<unsigned char> pixels(dst.width*dst.height*4U);
    for (unsigned y = 0; y < dst.height; ++y) {
        for (unsigned x = 0; x < dst.width; ++x) {
            const auto index = (y/scale)*t.width + x/scale;
            std::copy_n(t.rgba.data()+4U*index,4,pixels.data()+4U*(y*dst.width+x));
        }
    }
    t.width = dst.width;
    t.height = dst.height;
    t.rgba.swap(pixels);
    return true;
}
} // namespace nfsu::effect_layout
