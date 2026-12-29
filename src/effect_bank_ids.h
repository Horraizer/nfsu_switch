#pragma once

#include "nfsu/sha256.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nfsu::audio::effect_banks {

// Exact identities for the PC originals and the outputs of the local console
// vehicle_audio and menu_audio converters. The paired collision banks must
// belong to one row. Standalone loaders only require the bank they use.
struct Edition {
    const char* impact;
    const char* scrape;
    const char* environment;
    std::size_t menu_bytes;
    unsigned menu_samples;
    const char* menu;
};

inline constexpr Edition editions[] = {
    { // PC 1.4 USA
        "C1EE8237C292E2934E296CAF10E7A78B25BDAE8326C517D1AA034379362CC6D5",
        "F8064C70C59BB0B6E61596DE7F1A6856EA4AC48ACE3A48D50849C2B4E9FECB50",
        "159A35D09F62AF5E13A5DE1BB8BCA3559ED822E10E6932356A42C93E7F1FFAF3",
        115832, 12, "21E64EFA6B5AB6CC4E490BC1BA7D3C0594CC8202BB3D7C1EF7922A25328FD3AF"
    },
    { // PS2 SLUS_208.11, including all six additional menu slots
        "BA02FC0C3E6ED9EFC012CEA80BE61CF0D1272014B1489888A28054E7AD91BFA9",
        "5CD00F756741D2961928FC37C7EBDC39240301A42D3BC5A2BC2833D04E40DA15",
        "54E2978E35EE21A437B5F2FBD0BEE250260917F18F44E0A7F1F522DC241C94C4",
        391672, 18, "4A9B50407D2CF590481FBC309FAAAB6A1A0D8C67031A1CAAD9A7CF1CAA1D8417"
    },
    { // GameCube GNDE69
        "7607A7F642B4626503B8E61B11FD784EAABE1A71B0E7F2815764A64480AE08C2",
        "938F06852B19A9BC009D5E3B87B44455A0B24FD401FD46777516C695ABC34986",
        "9ED997B47B2650F4D55E2653CB38D627550FF0A77003F3353BFF138F65E4C8FB",
        303224, 12, "38C1B042B1D5FCC928F565E036E2C46E9D26A1EAB5F0C4AFCB6DFB3AAF6B4E0D"
    },
    { // Original Xbox 45410047
        "C08AE3A10C5512D4026705165E63B38529FC31342FDE9480A9ECA3DE9630AD55",
        "24C1612D914B7596159EB57FDC5857B52A7A54B01BE4D4BDCC45197404641019",
        "3299199675EAD2EFA1A693D0AB8426A127DA2A9ED1367C9868B48B88B7E0B9EE",
        453240, 12, "D22471379E46A05572FC1B0F03FDF5EAD39D46C6CFA62A1207C0D19C87085677"
    },
};

inline const Edition* identify(const std::vector<std::uint8_t>& bytes,
                               const char* Edition::*field) {
    const auto hash = sha256_hex(sha256(bytes.data(), bytes.size()));
    for (const auto& edition : editions)
        if (hash == edition.*field) return &edition;
    return nullptr;
}

} // namespace nfsu::audio::effect_banks
