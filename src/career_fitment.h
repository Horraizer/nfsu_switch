#pragma once
#include "nfsu/career.h"
#include "nfsu/texture.h"
#include <algorithm>
#include <string>

namespace nfsu {
// 4C7790/4C7A35 excludes CarTypeInfo 0, 1 and 5. Keep find_part()
// permissive for loading and transferring already equipped records.
inline bool spoiler_hatchback(const std::string& car) {
    return car=="GOLF"||car=="FOCUS"||car=="PEUGOT";
}
inline bool garage_spoiler_fits(const std::string& car,const CarPartRecord& part) {
    return part.slot!=11||part.hash_0c!=bin_hash("NOHATCHBACK")||!spoiler_hatchback(car);
}

template<class Preferred>
inline const CarPartRecord* fitted_spoiler(const CarPartDatabase& db,const std::string& car,
                                           const CarPartRecord& part,Preferred preferred) {
    if(garage_spoiler_fits(car,part))return &part;
    const auto family=bin_hash(car);
    const CarPartRecord* first=nullptr;
    for(const auto& candidate:db.records) {
        if(candidate.slot!=11||candidate.car_type_hash!=family||
           candidate.upgrade_level!=part.upgrade_level||!garage_spoiler_fits(car,candidate))continue;
        if(preferred(candidate))return &candidate;
        if(!first)first=&candidate;
    }
    return first;
}

// The usual hatch trade style (1) is GRIFTER at level one. That record
// exists but has no hatch mesh. Use the first fitting style of that level.
inline const CarPartRecord* fitted_spoiler(const CarPartDatabase& db,const std::string& car,
                                           const CarPartRecord& part) {
    return fitted_spoiler(db,car,part,[](const auto&){return true;});
}

// Earlier trades and older menus could equip a missing hatch mesh. Repair
// the active ride after save validation. Prefer an owned replacement: a
// free new style could consume the last unclaimed NG+ spoiler reward.
inline void repair_hatch_spoiler(const CareerCatalog& catalog,CareerProfile& profile) {
    if(!spoiler_hatchback(profile.car))return;
    const auto category=unsigned(CareerTuningCatalog::slot_category(11));
    if(profile.carried_unlocks&&profile.pending_unique) {
        const auto* event=catalog.media(profile.pending_unique);
        // A saved selector may already be exhausted even with a fitting
        // installed part. Follow the normal post-award magazine transition.
        if(event&&event->unique_categories.size()==1&&event->unique_categories.front()==category&&
           catalog.unique_choices(profile,profile.pending_unique).empty()) {
            profile.pending_unique=0;
            const auto& covers=profile.magazine_covers;
            const bool unread=std::any_of(covers.begin(),covers.end(),[](const auto& c){return !c.seen;});
            profile.page=unread?CareerPage::magazines:CareerPage::menu;
        }
    }
    auto& installed=profile.ride.installed[11];
    const auto& tuning=catalog.tuning();
    const auto* part=tuning.find_part(profile.car,11,installed);
    if(!part||garage_spoiler_fits(profile.car,*part))return;
    const auto* fit=fitted_spoiler(tuning.parts(),profile.car,*part,[&](const auto& candidate){
        return catalog.owns(profile,category,tuning.ownership_key(candidate));
    });
    if(!fit)return;
    const auto key=tuning.ownership_key(*fit);
    if(!catalog.owns(profile,category,key)) {
        auto& keys=profile.ride.owned[category];
        const auto empty=std::find(keys.begin(),keys.end(),0U);
        if(!key||empty==keys.end())return;
        *empty=key;
    }
    installed=fit->part_name_hash;
}
}
