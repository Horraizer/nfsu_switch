#pragma once
#include "nfsu/career.h"

namespace nfsu {
inline std::string career_progress(const CareerCatalog& catalog,const CareerProfile& profile) {
    unsigned won=0,total=0;
    for(const auto& event:catalog.events().records) {
        if(!event.number||event.number>kCareerLastEvent||event.kind==kRaceEventKindNeverAvailable)continue;
        ++total;
        if(profile.status[event.number]==kEventStatusWon)++won;
    }
    return "Progress: "+std::to_string(won)+" / "+std::to_string(total);
}
}
