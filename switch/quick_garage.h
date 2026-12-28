#pragma once
#include "nfsu/career.h"
#include <map>

namespace nfsu {
// The LAN room edits the same ordinary cars as Quick Race. Save only the
// selection here so a second copy of the last ride cannot outlive an edit.
struct QuickGarage {
    std::map<std::string,CareerRide> rides;

    bool select(const CareerCatalog& catalog,const std::string& identity,std::uint32_t earned,
                CareerProfile& profile,std::string& error)const {
        const auto saved=rides.find(identity);
        if(!catalog.quick_profile(identity,earned,profile,error,
                                  saved==rides.end()?nullptr:&saved->second))return false;
        if(profile.bonus_preset==kM3Preset)profile.m3_body=m3_body;
        return true;
    }
    bool resume(const CareerCatalog& catalog,std::uint32_t earned,CareerProfile& profile,std::string& error)const {
        const auto* bonus=catalog.bonus_car(last_bonus);
        return select(catalog,bonus&&bonus->points<=earned?last_bonus:last_car,earned,profile,error);
    }
    void store(const CareerProfile& profile,bool lobby,CareerRide* local) {
        if(!lobby) {
            last_car=profile.car;last_bonus=profile.bonus_preset;
            if(last_bonus==kM3Preset)m3_body=profile.m3_body;
        }
        if(!profile.bonus_preset.empty())return;
        auto& ride=local?*local:rides[profile.car];
        if(lobby) {
            // The host tier and disabled unique upgrades are temporary.
            ride.installed=profile.ride.installed;
            ride.turbo_brand=profile.ride.turbo_brand;
        }else ride=profile.ride;
    }
private:
    std::string last_car="SKYLINE",last_bonus;
    M3Body m3_body=kM3Auto;
};
}
