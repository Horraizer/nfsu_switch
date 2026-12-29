#pragma once

#include "hud_layout.h"
#include "nfsu/minimap.h"
#include "nfsu/texture.h"

namespace nfsu::hud {

// The atlas must consume the same bytes checked against the track manifest.
struct MapPack {
    std::string file;
    std::vector<unsigned char> bytes;
    TexturePackSet packs;
};

bool load_map(const std::filesystem::path& root, MinimapResource& out,
              std::string& error, unsigned track, MapPack& map);

} // namespace nfsu::hud
