#pragma once
#include "nfsu/career.h"
#include <algorithm>

namespace nfsu::career_vinyl {
// The four garage layers run in reverse order. Family 15 includes both
// Samantha awards and designs unlocked by style (not just level 4 parts).
inline bool exclusive(const CareerCatalog& catalog,const CareerProfile& profile,unsigned slot) {
    const auto hash=profile.ride.installed[slot];
    if(!hash)return false;
    const auto* part=catalog.tuning().find_part(profile.car,slot,hash);
    return part&&part->byte_12==15;
}

inline void fit(CareerRide& ride,unsigned slot,std::uint32_t hash,bool unique) {
    auto& parts=ride.installed;
    if(parts[slot]!=hash)std::fill_n(parts.begin()+42+(slot-31)*4,4,0U);
    parts[slot]=hash;
    // 4E56B0 moves repeated designs. An exclusive design occupies the car
    // on its own. Keep unused remap slots and purchased items intact.
    for(unsigned i=31;i<=34;++i)
        if(i!=slot&&(unique||parts[i]==hash))parts[i]=0;
}
}
