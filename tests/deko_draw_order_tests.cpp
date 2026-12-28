#include "nfsu/deko_draw_order.h"
#include "nfsu/deko_gpfifo_budget.h"

#include <array>
#include <algorithm>
#include <cstddef>
#include <iostream>
#include <vector>

int main() {
    {
        nfsu::DekoLightHistory history;
        for(bool paused:{false,true,true,false}) {
            history.frozen=paused;
            history.draws.clear();
            if(history.select(1,5,0) || history.select(2,5,1)==paused ||
               !history.select(3,6,1) || history.select(4,5,-1) ||
               history.select(nfsu::kDekoPreparedDrawCapacity-1,5,.5F)==paused ||
               !history.select(5,0,1))return 1;
            if(paused ? !history.draws.empty() :
               history.draws!=std::vector<std::uint16_t>{2,nfsu::kDekoPreparedDrawCapacity-1})return 1;
        }
    }
    {
        using Selection=nfsu::DekoTrackSelection;
        std::array<Selection,2> slots;
        const std::vector<std::size_t> movable{~std::size_t{0},1,0,2};
        std::vector<unsigned char> uploaded(3);
        std::vector<Selection::Draw> draws{{1,0},{9,1},{4,2},{8,1}};
        std::array<unsigned,4> poses{{10,20,30,40}};
        std::array<std::array<unsigned,3>,2> buffers{};
        const auto refresh=[&](unsigned slot,bool expected,unsigned cutoff,unsigned copies) {
            unsigned reads=0,writes=0;
            const bool changed=slots[slot].refresh(draws.size(),cutoff,movable,uploaded,
                [&](std::size_t i){++reads;return draws.at(i);},
                [&](std::size_t offset,std::size_t instance) {
                    ++writes;buffers[slot].at(offset)=poses.at(instance);
                });
            return changed==expected && reads==draws.size() && writes==copies && slots[slot].draws==draws;
        };
        if(!refresh(0,true,0,2)||!refresh(1,true,0,2))return 1;
        poses[1]=99;
        if(!refresh(0,false,0,2)||buffers[0][1]!=99||buffers[1][1]!=20||buffers[0][2]!=0)return 1;
        if(!refresh(1,false,0,2)||buffers[1][1]!=99)return 1;
        std::swap(draws[0],draws[2]);
        if(!refresh(0,true,0,2)||!refresh(0,true,1,2)||!refresh(0,false,1,2))return 1;
        draws={{5,3}};
        if(!refresh(1,true,0,1)||buffers[1][2]!=40||buffers[0][2]!=0)return 1;
        draws.clear();
        if(!refresh(1,true,0,0)||!refresh(1,false,0,0))return 1;
    }
    // Whole-track template count is independent of selected per-frame draws.
    if (!nfsu::deko_static_package_fits(65536,65536,8192,8192) ||
        !nfsu::deko_static_package_fits(1,4097,1,1) ||
        nfsu::deko_static_package_fits(65537,1,1,1) ||
        nfsu::deko_static_package_fits(1,65537,1,1) ||
        nfsu::deko_static_package_fits(1,1,2,1)) {
        std::cerr << "static package bounds confused persistent templates and visible draws\n";
        return 1;
    }
    if (nfsu::deko_textured_uses_cutout_shader(false, 0) ||
        !nfsu::deko_textured_uses_cutout_shader(true, 0) ||
        !nfsu::deko_textured_uses_cutout_shader(false, 17) ||
        !nfsu::deko_textured_uses_cutout_shader(true, 17)) {
        std::cerr << "textured shader selection lost an alpha path\n";
        return 1;
    }
    // Arguments: sky, blend, alpha tested, depth write, sky with opaque.
    if (!nfsu::deko_draw_in_opaque_pass(false, false, false, true, false) ||
        nfsu::deko_draw_in_opaque_pass(false, true, false, true, false) ||
        nfsu::deko_draw_in_opaque_pass(false, false, true, true, false) ||
        nfsu::deko_draw_in_opaque_pass(false, false, false, false, false) ||
        nfsu::deko_draw_in_opaque_pass(true, false, false, false, false) ||
        nfsu::deko_draw_in_opaque_pass(true, false, false, true, false) ||
        !nfsu::deko_draw_in_opaque_pass(true, true, false, false, true) ||
        !nfsu::deko_draw_in_opaque_pass(false, false, false, true, true) ||
        nfsu::deko_draw_in_opaque_pass(false, true, false, false, true)) {
        std::cerr << "opaque pass admitted or lost a draw\n";
        return 1;
    }
    // Two actors, with their own depth-writing transparent window overlays.
    // The rival body must be present before the first glass blend. Moving
    // only glass late leaves an alpha-zero decal in front of its own glass.
    struct ActorLayer {bool blend,intact_window,window_layer,additive_effect;};
    const ActorLayer layers[]={{false,false,false,false},{true,true,false,false},
        {true,false,true,false},{true,false,true,false},{false,false,false,false},
        {true,true,true,false},{true,false,true,false},{true,false,false,true},
        {false,false,false,false}};
    std::vector<std::size_t> actor_order{0,1,2,3,4,5,6,7,8};
    std::stable_partition(actor_order.begin(),actor_order.end(),[&](auto i) {
        const auto& layer=layers[i];
        return nfsu::deko_actor_before_glass(layer.blend,layer.intact_window,layer.window_layer,layer.additive_effect);
    });
    if(actor_order!=std::vector<std::size_t>{0,4,8,1,2,3,5,6,7} ||
       !nfsu::deko_actor_before_glass(true,false,false,false) ||
       !nfsu::deko_actor_before_glass(false,true,false,true)) {
        std::cerr<<"actor glass/decal order lost rival visibility or transparent banner depth\n";
        return 1;
    }
    constexpr std::array<bool, 8> opaque{{false, true, false, true, true, false, true, false}};
    std::vector<std::size_t> order;
    nfsu::deko_visit_opaque_first(opaque.size(),
        [&](std::size_t i) { return opaque[i]; },
        [&](std::size_t i) { order.push_back(i); });
    if (order != std::vector<std::size_t>{1, 3, 4, 6, 0, 2, 5, 7}) {
        std::cerr << "opaque-first order lost or permuted a selected draw\n";
        return 1;
    }
    for (std::size_t count : {std::size_t{0}, std::size_t{1}, std::size_t{64}, std::size_t{65}, std::size_t{2047}}) {
        order.clear();
        nfsu::deko_visit_opaque_first(count,
            [](std::size_t i) { return i % 3 == 0; },
            [&](std::size_t i) { order.push_back(i); });
        if (order.size() != count) return 1;
        std::vector<bool> seen(count);
        bool nonopaque = false;
        for (std::size_t i : order) {
            if (i >= count || seen[i] || (nonopaque && i % 3 == 0)) return 1;
            seen[i] = true;
            if (i % 3 != 0) nonopaque = true;
        }
        const auto chunks = (count + nfsu::kDekoTrackChunkDraws - 1) / nfsu::kDekoTrackChunkDraws;
        if (chunks != nfsu::deko_track_list_calls(static_cast<std::uint32_t>(count))) return 1;
    }
    nfsu::DekoCubeRanges ranges;
    for (const std::vector<unsigned> tags : {
            std::vector<unsigned>{}, {0}, {10,10,11,12,12,13,14,15},
            {10,0,11,9,15,0,10,99,14}, {15,14,13,12,11,10,0}}) {
        nfsu::deko_cube_ranges(tags.size(),[&](std::size_t i){return tags[i];},ranges);
        for(unsigned face=0;face<6;++face) {
            std::vector<std::size_t> reference,selected;
            for(std::size_t i=0;i<tags.size();++i)
                if(!tags[i] || tags[i]==face+10) reference.push_back(i);
            for(const auto& range:ranges[face])
                for(auto i=range.first;i<range.second;++i) selected.push_back(i);
            if(selected!=reference) {
                std::cerr<<"cube range changed shared/private draw order or uniform index\n";
                return 1;
            }
        }
    }
    // Six grouped race faces: one tag scan rather than six full-list scans.
    std::size_t lookups=0;
    nfsu::deko_cube_ranges(3072,[&](std::size_t i){++lookups;return 10+i/512;},ranges);
    if(lookups>3072+6) return 1;
    for(unsigned face=0;face<6;++face)
        if(ranges[face]!=std::vector<std::pair<std::size_t,std::size_t>>{{face*512,(face+1)*512}}) return 1;
    std::cout<<"PASS cube schedule matches six-pass reference; tag lookups="<<lookups<<" old=18432\n";
    return 0;
}
