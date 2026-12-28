#pragma once
#include "nfsu/stock_frame.h"
#include "nfsu/m3_gtr.h"
#include "nfsu/texture.h"
#include <algorithm>
#include <utility>

namespace nfsu {
// A brake light may share its image with the spoiler, or use separate
// left/right meshes. The painted surround can be in the very same part.
struct RaceStopImage {
    RenderTexture lit;
    std::vector<std::uint32_t> unlit;
};
using RaceStopImages=std::vector<RaceStopImage>;

// Called while the decoded source material is still resident. Only the lit
// counterpart of an actual lens survives the release of the model bank.
inline RaceStopImages take_race_stop_images(StockFrame& frame,const std::string& model,bool m3=false) {
    RaceStopImages result;
    auto& textures=frame.textures.textures;
    auto find=[&](std::uint32_t key)->RenderTexture* {
        for(auto& t:textures)if(t.hash==key&&t.usable())return &t;
        return nullptr;
    };
    auto match=[&](std::uint32_t off,std::uint32_t on,const std::string& stem) {
        const std::uint32_t ids[]={off,bin_hash(stem+"_LEFT"),bin_hash(stem+"_RIGHT"),bin_hash(stem+"_CENTRE")};
        RaceStopImage pair;
        RenderTexture* hot=nullptr;
        for(const auto& t:frame.scene.textures) {
            const auto end=ids+(stem.empty()?1:4);
            if(std::find(ids,end,t.hash)==end)continue;
            if(!hot)hot=find(on);
            if(!hot||hot->storage!=RenderTextureStorage::rgba8)return;
            // Left and right are distinct cold lenses with one shared
            // lit atlas. Their compression and artwork can differ from
            // OFF. Centre and glass maps can be unrelated to that atlas.
            if(t.hash!=off) {
                const auto* cold=find(off);
                if(!cold||cold->width!=t.width||cold->height!=t.height)continue;
                const bool side=(t.hash==ids[1]||t.hash==ids[2])&&stem.find("_GLASS")==std::string::npos;
                if(!side&&cold->payload()!=t.payload())continue;
            }
            if(t.width==hot->width&&t.height==hot->height&&t.payload()==hot->payload())continue;
            pair.unlit.push_back(t.hash);
        }
        if(!pair.unlit.empty()){
            pair.lit=std::move(*hot);
            result.push_back(std::move(pair));
        }
    };
    if(m3)match(kM3BrakeOff,kM3BrakeOn,{});
    else for(const char* kit:{"KIT00","STYLE01","STYLE02","STYLE03","STYLE04"}) {
        const auto root=model+"_"+kit+"_BRAKELIGHT";
        for(const char* suffix:{"","_GLASS"}) {
            const auto stem=root+suffix;
            match(bin_hash(stem+"_OFF"),bin_hash(stem+"_ON"),stem);
        }
    }
    return result;
}
} // namespace nfsu
