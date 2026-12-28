#include "nfsu/deko_scene_target.h"
#include "nfsu/deko_speed_blur.h"
#include "nfsu/speed_blur.h"
#include "../tools/speed_blur_preview.h"
#include <array>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
struct Source {
    bool race_environment=true, has_borrowed=true;
    bool borrowed() const { return has_borrowed; }
};
#include "deko_speed_blur_equations.h"
void need(bool value,const char* message) {
    if(!value)throw std::runtime_error(message);
}
}

int main() { try {
    unsigned cases=0;
    for(unsigned height:{540U,720U,1080U})for(bool fxaa:{false,true})
        for(unsigned slot:{0U,1U})for(bool option:{false,true})for(bool nos:{false,true}) {
        nfsu::DekoSceneTarget target;
        need(nfsu::plan_deko_scene_target(1280,720,true,height,target),"test target refused");
        Source source;
        const bool enabled=renderer_blur_enabled(true,source,false,false,fxaa,target,option);
        need(enabled==option,"OFF must not allocate blur, ON must work with any AA-free target");
        const auto images=renderer_blur_images(false,fxaa,target,slot);
        const int expected=int((target.upscale||fxaa?101:201)+slot);
        need(images[0]==expected&&images[1]==expected&&images[2]==expected,
             "world, sampled blur source and composite must use the same initialized image");
        nfsu::SpeedBlur blur;
        auto effect=option?blur.frame(nos,0,0,50):nfsu::SpeedBlurFrame{};
        need(effect.alpha==(option?(nos?179:95):0),"actual setting/NOS speed envelope changed");
        constexpr unsigned width=64,height_px=32;
        std::vector<unsigned char> pixels(width*height_px*4,255);
        for(unsigned y=0;y<height_px;++y)for(unsigned x=0;x<width;++x) {
            auto* p=&pixels[(y*width+x)*4];
            p[0]=static_cast<unsigned char>(x*4);p[1]=static_cast<unsigned char>(y*8);
            p[2]=(x/4+y/4)%2?255:0;
        }
        const auto sharp=pixels;
        if(enabled&&effect.active())speed_blur_preview(pixels,width,height_px,effect);
        need(option?pixels!=sharp:pixels==sharp,"active ordinary/NOS effect did not reach world pixels, or OFF modified them");
        ++cases;
    }
    // Simulate one uncovered pixel per view. Poison both backing images
    // and write a P1 pixel that a second full native clear would erase.
    for(bool scaled:{false,true}) {
        std::array<std::array<int,2>,2> scene{{{{-1,-1}},{{-1,-1}}}};
        std::array<int,2> screen{{-1,-1}};
        for(unsigned player=0;player<2;++player) {
            auto& target=scaled?scene[player]:screen;
            if(nfsu::deko_clear_scene_color(true,player,scaled))target.fill(0);
            if(!player)target[0]=42;
            screen[player]=target[player];
        }
        need(screen[0]==42&&screen[1]==0,"split clear erased P1 or left stale P2 pixels");
        need(nfsu::deko_clear_scene_color(false,1,scaled),"single swap slot one was not cleared");
    }
    nfsu::DekoSceneTarget native;
    need(nfsu::plan_deko_scene_target(1280,720,true,720,native),"native target refused");
    Source source;
    need(!renderer_blur_enabled(false,source,false,false,false,native),"readback-only capture gained live blur");
    need(!renderer_blur_enabled(true,source,true,false,false,native),"MSAA exclusion changed");
    need(!renderer_blur_enabled(true,source,false,true,false,native),"split exclusion changed");
    source.race_environment=false;
    need(!renderer_blur_enabled(true,source,false,false,false,native),"frontend gained race effect");
    source.race_environment=true;source.has_borrowed=false;
    need(!renderer_blur_enabled(true,source,false,false,false,native),"unborrowed diagnostics gained race effect");
    std::printf("PASS: %u actual renderer target/setting/NOS cases and5 excluded configurations\n",cases);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;
} }
