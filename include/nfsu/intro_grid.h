#pragma once
#include "nfsu/race_stop_images.h"
#include "nfsu/event0_setup.h"
#include "nfsu/car_shadow.h"
#include "nfsu/car_neon.h"
#include "nfsu/light_glows.h"
#include "nfsu/traffic_model.h"
#include <memory>
#include <optional>
namespace nfsu {
struct RaceCarDress;
class TrackSliceLoadObserver;
// Visual starting grid only. No rival performance or controller is invented.
// Rival physical specs include original adaptive performance matching.
struct IntroGridActor {
    Event0ActorConfig config;
    CarAssets assets;
    StockSceneRequest request;
    StockFrameSkin skin;
    std::unique_ptr<StockFrame> frame;
    VehicleSpec placement_spec;
    VehicleHull hull;
    VehicleState state;
    VehiclePose pose;
    std::vector<PreparedInstance> base_instances;
    CarShadowAsset shadow;
    std::unique_ptr<CarNeonAsset> neon;
    CarGlowAnchors glow_anchors{};
    RaceStopImages stop_images;
};
// The PC tournament advances its round descriptor while the configured traffic
// slots remain in RaceParameters. Each track builds new actors and poses.
struct TournamentTrafficRoster {
    unsigned event=0;
    std::vector<int> car_types;
};
struct IntroGrid {
    std::shared_ptr<const Event0SetupDescriptor> setup;
    VehicleTrackCourse course;
    std::vector<IntroGridActor> traffic;
    std::vector<IntroGridActor> actors; // Final physical grid order.
    std::optional<RaceStartupRandom> startup_random;
};
// Authenticates retail setup, installs each authored preset, projects grid markers
// to the course, and prepares stable owned car payloads. Publishes only on success.
bool load_intro_grid(const std::filesystem::path& root,IntroGrid& out,std::string& error);
// prepare retains diagnostic frames. load_with_scene defers the human
// and keeps only the rival scene, parts and markers needed for handoff.
// Traffic in that mode and in solo Quick Race keeps the scene alone.
enum class GridPlayerVisuals { prepare, load_with_scene };
bool load_race_grid(const std::filesystem::path& root,unsigned event,const std::string& car,
                     unsigned difficulty,IntroGrid& out,std::string& error,const VehicleUpgradeLevels* owned_levels=nullptr,
                     const RaceCarDress* owned_dress=nullptr,unsigned race_index=0,
                     GridPlayerVisuals player_visuals=GridPlayerVisuals::prepare,const QuickRaceOptions* quick=nullptr,
                     std::optional<std::uint32_t> traffic_roster_seed=std::nullopt,
                     std::optional<std::uint32_t> campaign_random=std::nullopt,
                     TournamentTrafficRoster* tournament_traffic=nullptr,TrackSliceLoadObserver* loading=nullptr);
bool load_quick_race_traffic(const std::filesystem::path&,const SupportedRaceSelection&,
    unsigned density,std::vector<IntroGridActor>&,std::string& error,std::uint32_t random=0x60000000U,TrackSliceLoadObserver* loading=nullptr);
// Common real roster/session setup; planner and driver own live AI behavior.
bool prepare_intro_race(IntroGrid&,RaceSession&,std::string& error);
}
