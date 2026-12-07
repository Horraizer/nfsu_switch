#pragma once
#include "nfsu/ai_road.h"
#include "nfsu/vehicle_track.h"

namespace nfsu {
class RaceSession;
struct RaceControllerRoads {
    RacingLineTrack lines;
    std::vector<AiRoadEvent> events;
    std::array<bool,128> reverse{};
    bool load(const std::filesystem::path& track,int direction);
};

// Borrow the published controller road through the following physical step.
// Drag chooses its nearest lane at the instant of reset (4315D7).
class HumanRoadPlacement {
public:
    VehicleRoadResetSource bind(const RacingLineTrack&,AiRoadContext&,int direction,bool drag);
private:
    const Route* road_=nullptr;
    AiRoadContext* context_=nullptr;
    int direction_=0;
    bool drag_=false;
};

bool race_human_road_inputs(const RaceSession&,int direction,int category,float half_width,
                            AiRoadContextInput&,AiRoadPolicyInput&);

// Ordinary RealController for worlds without the opponent/drag planner.
// The two local humans share immutable track data and retain separate chains.
class HumanRaceRoad {
public:
    bool start(const VehicleSpec&,const VehicleHull&);
    bool update(const RaceControllerRoads&,int direction,RaceSession&);
private:
    int category_=0;
    float half_width_=0;
    AiRoadContext context_{};
    AiRoadPolicy policy_{};
    HumanRoadPlacement placement_;
};
}
