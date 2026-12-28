#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <array>
#include <utility>
#include <vector>

namespace nfsu {

// Filled during the existing source-order uniform walk, consumed before
// the next camera is recorded. The GPU never references these CPU indices.
struct DekoLightHistory {
    bool frozen=false;
    std::vector<std::uint16_t> draws;
    // Return whether any pass can consume this entry's uniforms. Only
    // marker 5 is removed from the main pass when history is enabled.
    bool select(std::size_t index,float kind,float alpha) {
        if(kind!=5.F)return true;
        if(frozen || !(alpha>0))return false;
        draws.push_back(static_cast<std::uint16_t>(index));
        return true;
    }
};

// One CPU-side selection per fenced slot. Reuse the command list only if
// its bindings and order are unchanged. Placements may move even on a hit.
struct DekoTrackSelection {
    using Draw=std::pair<std::size_t,std::size_t>; // definition slot, instance
    std::vector<Draw> draws;
    std::uint32_t cutoff=0;

    template<class Read,class Upload>
    bool refresh(std::size_t count,std::uint32_t alpha_cutoff,
                 const std::vector<std::size_t>& movable_slots,
                 std::vector<unsigned char>& uploaded,Read read,Upload upload) {
        bool changed=draws.size()!=count || cutoff!=alpha_cutoff;
        cutoff=alpha_cutoff;
        draws.resize(count);
        std::fill(uploaded.begin(),uploaded.end(),0);
        for(std::size_t i=0;i<count;++i) {
            const Draw draw=read(i);
            if(draws[i]!=draw) { draws[i]=draw;changed=true; }
            const auto movable=movable_slots.at(draw.second);
            if(movable<uploaded.size() && !uploaded[movable]) {
                upload(movable,draw.second);
                uploaded[movable]=1;
            }
        }
        return changed;
    }
};

// Keep the selected command sequence intact while submitting depth-writing
// opaque draws before alpha-tested and blended draws. Each partition is stable.
template <class IsOpaque, class Visit>
void deko_visit_opaque_first(std::size_t count, IsOpaque is_opaque, Visit visit) {
    for (unsigned pass = 0; pass < 2; ++pass)
        for (std::size_t i = 0; i < count; ++i)
            if (is_opaque(i) == (pass == 0)) visit(i);
}

// The race renderer's first pass: depth-writing opaque draws. The sky writes
// no depth and follows them, so their depth rejects every sky fragment they
// cover (issue 227). sky_with_opaque is the diagnostic that instead submits
// the sky in this pass at its list position, as the renderer did before.
inline bool deko_draw_in_opaque_pass(bool sky, bool blend, bool alpha_tested,
                                     bool depth_write, bool sky_with_opaque) {
    return sky ? sky_with_opaque : !blend && !alpha_tested && depth_write;
}

// Other actors must already exist behind transparent vehicle glass. Its
// native window layers and decals belong to the same stable tail. Additive
// non-depth-writing effects retain their source position after the glass;
// drawing them early would absorb the lamp glow into the window blend.
inline bool deko_actor_before_glass(bool blend, bool intact_window,
                                    bool window_layer, bool additive_effect=false) {
    return !window_layer && !(blend && (intact_window || additive_effect));
}

// Preserve the source index (uniform address) and order for every cube face.
// View 0 is shared by all faces; views 10..15 belong to one face. Group runs
// once instead of rescanning the entire cube draw list six times per frame.
using DekoCubeRanges = std::array<std::vector<std::pair<std::size_t,std::size_t>>,6>;
template<class View>
void deko_cube_ranges(std::size_t count, View view, DekoCubeRanges& ranges) {
    for (auto& face:ranges) face.clear();
    for (std::size_t first=0;first<count;) {
        const auto tag=view(first);
        auto end=first+1;
        while(end<count && view(end)==tag) ++end;
        if(tag==0) for(auto& face:ranges) face.emplace_back(first,end);
        else if(tag>=10 && tag<16) ranges[tag-10].emplace_back(first,end);
        first=end;
    }
}

// The regular textured shader has no discard. Material alpha tests use the
// fixed-function comparison, while the cutout shader retains the frame's
// diagnostic alpha cutoff. No blend-count assumption enters this selection.
inline bool deko_textured_uses_cutout_shader(bool alpha_tested,
                                            std::uint32_t frame_alpha_cutoff) {
    return alpha_tested || frame_alpha_cutoff != 0;
}

} // namespace nfsu
