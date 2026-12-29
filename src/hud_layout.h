#pragma once

#include "nfsu/minimap.h"
#include "nfsu/sha256.h"

#include <cstddef>
#include <string>
#include <vector>

namespace nfsu::hud {

// Bank identities for the builder's normalized US releases. Select one
// layout from INGAMEB before interpreting any offsets or reduced surfaces.
enum class Bank { ingame, dynamic, global, atlas, english };

struct Layout {
    RaceHudEdition edition;
    std::size_t ingame_size, single, drift, drag;
    const char* identity[5];

    const char* digest(Bank bank) const { return identity[static_cast<unsigned>(bank)]; }
};

inline constexpr Layout layouts[] = {
    {RaceHudEdition::ps2, 1048640, 0xe350c, 0xe548c, 0xe168c,
     {"28643C6CF9B7B4A1DB7EB757DAF454A75C3A4E8DDE952318E9B003DFD312818C",
      "E10507AC1F452043C6B75DC8555C4BA2F4F805D671C61BB4FA28AD4322DFDD4D",
      "C21B329A28769429EA902E1701E457BF41B5C254FFD04B24504F6F939C183766",
      "9874A48AC9F23DD6EACA7DF7A414ED6C9A4C94CC20631CCF0D6D2D180E248609",
      "8D763EB34C11E4102E4154F9698A15DC370340FB373BEC07170C2890412AD239"}},
    {RaceHudEdition::gamecube, 810320, 0xa920c, 0xab18c, 0xa738c,
     {"BBE047FE93AD07AD3F75CC0BDE202B48D2DD76CC77B5BA9565CCF859F9C9E9B6",
      "6D8E725A2EA1F579628F1310E01AD45F97F3A3FDC6352272BDE652DD4B358CAC",
      "511DCC2D6D751F313A3A82FCEB6F21EDC5E686FD0CE75E0C085C8B1B953EA6E5",
      "5D10FB1BDAE926D0649E10720EF41D9D39BA72028EB724D620E94160589888D4",
      "8FD01792A4CBA44D5BA9438E198B0C95C3C97F7FAE1F0410A0CDF833597B56A6"}},
    {RaceHudEdition::xbox, 1895488, 0x1b210c, 0x1b408c, 0x1b028c,
     {"997CF465EBAC26A2F801B827C895C27581B5FB24D578C5B5E64C52D551909EA7",
      "48A57B15E84FAF57C2807AF300BF2225246470BEA0C3F30841798445172D6742",
      "8D10EC79C7620FECC0113112E9BCE5C3606FA062EDB4766FAF7E905FE63B78A2",
      "DDE72EA224E26077E3E794A87B3DCC3526A7EAECFF33667B61CDCFDF65FA0F2C",
      "D712F4AA157BB3AE0EEF7094FC9B6ECB3F1190D5CD8E09C7BB3BCFD1A582C968"}},
};

inline RaceHudEdition edition_of(const Layout* layout) {
    return layout ? layout->edition : RaceHudEdition::pc;
}

inline bool verify(const std::vector<unsigned char>& bytes, Bank bank,
                   const Layout* layout, std::string& error) {
    if (layout && sha256_hex(sha256(bytes.data(),bytes.size())) != layout->digest(bank)) {
        error="console HUD bank identity mismatch";
        return false;
    }
    return true;
}

inline bool identify(const std::vector<unsigned char>& ingame,
                     const Layout*& layout, std::string& error) {
    layout=nullptr;
    for (const auto& known : layouts) {
        if (ingame.size()!=known.ingame_size) continue;
        if (!verify(ingame,Bank::ingame,&known,error)) return false;
        layout=&known;
        break;
    }
    return true;
}

} // namespace nfsu::hud
