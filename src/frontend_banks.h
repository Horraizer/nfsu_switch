#pragma once

#include "nfsu/sha256.h"
#include "race_grid_identities.h"
#include <algorithm>
#include <stdexcept>
#include <vector>

namespace nfsu::frontend_banks {

// Columns follow grid_identity: PC USA, PS2 USA, GameCube USA, Xbox USA.
// Select from the decoded front bank (or GLOBALB on the loading screen).
// Only use package offsets after verifying their enclosing image.
using grid_identity::Digests;
using grid_identity::fronts;
using grid_identity::globals;
inline constexpr Digests fonts = {
    "1502D9305F37E51503D4C4E57CAE32890059497AC450FEEE6D72B50323568953",
    "4F384CDAC864269E3B54F67101B79D9A2F9762CD78A28979797F4B429ED82D4C",
    "2132CEC363AF1706A41D14E789A0AC06FD351BF20C22546B1BEC868CAB31AD6D",
    "47C7F33F87DA7F1B221C304DF10ED905577A8F5A4C8AA4ED06536D789CF29118"
};
inline constexpr Digests ingame = {
    "044724AB4C167831587E80F29961A1E7D8404C9DD5266533F3563C555A997299",
    "28643C6CF9B7B4A1DB7EB757DAF454A75C3A4E8DDE952318E9B003DFD312818C",
    "BBE047FE93AD07AD3F75CC0BDE202B48D2DD76CC77B5BA9565CCF859F9C9E9B6",
    "997CF465EBAC26A2F801B827C895C27581B5FB24D578C5B5E64C52D551909EA7"
};
inline constexpr Digests english = {
    "6CBAB64235523149B95966B1844CDCA9FB858744126F8D9AD10E72C921AB8790",
    "8D763EB34C11E4102E4154F9698A15DC370340FB373BEC07170C2890412AD239",
    "8FD01792A4CBA44D5BA9438E198B0C95C3C97F7FAE1F0410A0CDF833597B56A6",
    "D712F4AA157BB3AE0EEF7094FC9B6ECB3F1190D5CD8E09C7BB3BCFD1A582C968"
};
inline constexpr Digests language_textures = {
    "6A92604D9766557115DEE8F8CE18F392557AF1A8B0369E69B474F36DF2691615",
    "9874A48AC9F23DD6EACA7DF7A414ED6C9A4C94CC20631CCF0D6D2D180E248609",
    "5D10FB1BDAE926D0649E10720EF41D9D39BA72028EB724D620E94160589888D4",
    "DDE72EA224E26077E3E794A87B3DCC3526A7EAECFF33667B61CDCFDF65FA0F2C"
};

using Image = std::vector<unsigned char>;
inline std::size_t identify(const Image& image,const Digests& known) {
    const auto hash=sha256_hex(sha256(image.data(),image.size()));
    const auto match=std::find(known.begin(),known.end(),hash);
    if(match==known.end())throw std::runtime_error("unknown frontend bank identity");
    return static_cast<std::size_t>(match-known.begin());
}

struct Layout {
    std::size_t edition=fronts.size();
    bool console() const {return edition>0 && edition<fronts.size();}
    bool matches(const Image& image,const Digests& known) const {
        return edition<known.size() && sha256_hex(sha256(image.data(),image.size()))==known[edition];
    }

    // Existing PC offsets double as logical page keys in garage_pages.
    // Each console column points into its own converted bank. The console
    // loading, splash and pause packages have different names and objects.
    std::size_t package(std::size_t key) const {
        static constexpr std::size_t locations[][4]={
            {0xb6dc0c, 0x3b4e0c, 0x2cef0c, 0x66968c}, // garagemain.fng
            {0xb7018c, 0x3b738c, 0x2d148c, 0x66bc0c}, // mu_garage.fng
            {0xb71e0c, 0x3b900c, 0x2d310c, 0x66d88c}, // mu_garagepartsbrowser.fng
            {0xb72f8c, 0x3ba18c, 0x2d428c, 0x66ea0c}, // mu_garagerimsbrandbrowser.fng
            {0xb73c0c, 0x3bae0c, 0x2d4f0c, 0x66f68c}, // mu_garagerimsstylebrowser.fng
            {0xb74c0c, 0x3bbe0c, 0x2d5f0c, 0x67068c}, // mu_garagerimsbrowser.fng
            {0xb75b8c, 0x3bcd8c, 0x2d6e8c, 0x67160c}, // mu_garagepaintmod.fng
            {0xb7680c, 0x3bda0c, 0x2d7b0c, 0x67228c}, // mu_garagesinglevinyl.fng
            {0xb7750c, 0x3be68c, 0x2d878c, 0x672f0c}, // mu_garagevinylgroup.fng
            {0xb7828c, 0x3bf40c, 0x2d950c, 0x673c8c}, // mu_garagevinylbrowser.fng
            {0xb7a40c, 0x3c158c, 0x2db68c, 0x675e0c}, // mu_garagevinyltype.fng
            {0xb7b18c, 0x3c230c, 0x2dc40c, 0x676b8c}, // mu_garagevinyllayerv2.fng
            {0xb7e48c, 0x3c548c, 0x2df58c, 0x679d0c}, // mu_garagepartschoosevisual.fng
            {0xb7fc8c, 0x3c6c8c, 0x2e0d8c, 0x67b50c}, // mu_garagepartscategoryvisual.fng
            {0xb80a8c, 0x3c7a8c, 0x2e1b8c, 0x67c30c}, // mu_garageperformancecategory.fng
            {0xb8180c, 0x3c880c, 0x2e290c, 0x67d08c}, // mu_garageperformancetuner.fng
            {0xb82d8c, 0x3c9d8c, 0x2e3e8c, 0x67e60c}, // mu_garageperformancebrand.fng
            {0xb84f8c, 0x3cbf8c, 0x2e608c, 0x68080c}, // mu_performancestats.fng
            {0xbb5d8c, 0x3fca0c, 0x316b0c, 0x6b128c}, // ls_splash.fng
            {0xbbdb0c, 0x404f0c, 0x31f00c, 0x6b978c}, // mu_ug_choosecareercar.fng
            {0xbbe50c, 0x40590c, 0x31fa0c, 0x6ba18c}, // mu_ug_tradecareercar.fng
            {0xbbf10c, 0x40650c, 0x32060c, 0x6bad8c}, // mu_ug_tradecarconfirm.fng
            {0xbc000c, 0x40740c, 0x32150c, 0x6bbc8c}, // mu_ug_magazinescreen.fng
            {0xbc228c, 0x40968c, 0x32378c, 0x6bdf0c}, // mu_ug_mapscreen.fng
            {0xbc368c, 0x40aa8c, 0x324b8c, 0x6bf30c}, // mu_ug_eventbriefing.fng
            {0xbc528c, 0x40c50c, 0x32660c, 0x6c0d8c}, // mu_ug_explained.fng
            {0xbc640c, 0x40d68c, 0x32778c, 0x6c1f0c}, // mu_ug_rankscreen.fng
            {0xbc818c, 0x40f40c, 0x32950c, 0x6c3c8c}, // mu_ug_statsscreen.fng
            {0xbca10c, 0x41138c, 0x32b48c, 0x6c5c0c}, // mu_ug_undergroundmenu.fng
            {0xbcf70c, 0x41698c, 0x330a8c, 0x6cb20c}, // mu_ug_junkmangiveth.fng
            {0xbd0d0c, 0x41800c, 0x33210c, 0x6cc88c}, // mu_ug_samanthagiveth.fng
            {0xbd388c, 0x41ac0c, 0x334d0c, 0x6cf48c}, // mu_horizontalbrowserback.fng
            {0xbd468c, 0x41ba0c, 0x335b0c, 0x6d028c}, // mu_trackmapscroller.fng
            {0xbdf40c, 0x42578c, 0x33f88c, 0x6da00c}, // pc_loadsave.fng
            {0xbe4c0c, 0x42ac0c, 0x344d0c, 0x6df48c}, // pc_colorpicker.fng
            {0xbec98c, 0x43280c, 0x34c90c, 0x6e708c}, // mu_main_pc.fng
            {0xbfb88c, 0x44178c, 0x35b88c, 0x6f600c}, // mu_garagedecals_zone.fng
            {0xbfc50c, 0x44240c, 0x35c50c, 0x6f6c8c}, // mu_garagedecals_size.fng
            {0xbfd18c, 0x44308c, 0x35d18c, 0x6f790c}, // mu_garagedecals_slot.fng
            {0xbfde0c, 0x443d0c, 0x35de0c, 0x6f858c}, // mu_garagedecals_brand.fng
            {0xbff68c, 0x44558c, 0x35f68c, 0x6f9e0c}, // mu_garagedecals_choosedecal.fng
            {0xc0060c, 0x44650c, 0x36060c, 0x6fad8c}, // mu_garageaccessoriescategory.fng
            {0xc35b8c, 0x479d8c, 0x393e8c, 0x72e60c}, // dummymagazine.fng
            {0xc3680c, 0x47aa0c, 0x394b0c, 0x72f28c}, // dummymagazineback.fng
            {0xc3838c, 0x47c58c, 0x39668c, 0x730e0c}, // mu_ug_magazinegiveth.fng
            {0x21cd8c, 0x131f0c, 0xe528c, 0x1a590c}, // genericdialog.fng
            {0x21dd8c, 0x132f0c, 0xe628c, 0x1a690c}, // genericokdialog.fng
            {0x21538, 0x1c888, 0x16688, 0x24a88}, // loading_boot.fng
            {0x230208, 0x138188, 0xeb508, 0x1abb88}, // loading.fng
            {0x238c08, 0x142f08, 0xf6288, 0x1b6908}, // chyron.fng
            {0x161e0c, 0xd620c, 0x9bf0c, 0x1a4e0c}, // postraceresults.fng
            {0x16368c, 0xd7a8c, 0x9d78c, 0x1a668c}, // postracestats.fng
            {0x164f0c, 0xd930c, 0x9f00c, 0x1a7f0c}, // postracemenu.fng
            {0x16670c, 0xdaa8c, 0xa078c, 0x1a968c}, // rewardpopup.fng
            {0x16708c, 0xdb40c, 0xa110c, 0x1aa00c}, // styleanimator.fng
            {0x16828c, 0xdc58c, 0xa228c, 0x1ab18c}, // mu_postraceconfirm.fng
            {0x173b0c, 0xe7b8c, 0xad88c, 0x1b678c}, // mu_pauseconfirm.fng
            {0x175e0c, 0xe858c, 0xae28c, 0x1b718c}, // mu_pause.fng
        };
        if(edition<fronts.size())for(const auto& row:locations)
            if(row[0]==key)return row[edition];
        throw std::runtime_error("unmapped frontend package");
    }
};
} // namespace nfsu::frontend_banks
