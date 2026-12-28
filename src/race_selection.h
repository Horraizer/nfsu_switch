#pragma once
#include "nfsu/race_events.h"

namespace nfsu {
// Shared checks for records from validated tables, including the grid's
// authenticated preset pass. A failed lookup is represented by nullptr.
bool resolve_supported_race(std::uint32_t number,unsigned race_index,
                            const RaceEventRecord* event,const TrackInfoRecord* info,
                            SupportedRace& race,std::string& error);
}
