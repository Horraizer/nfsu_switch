#pragma once
#include "nfsu/race_limits.h"
#include "nfsu/ai_driver.h"
#include "nfsu/ai_road.h"
#include "nfsu/race_contacts.h"
#include "nfsu/drive_session.h"
#include "nfsu/traffic_motion.h"
#include "nfsu/ai_traffic_action.h"
#include "nfsu/ai_strategy.h"
#include <memory>
namespace nfsu {
struct AiPathActorSnapshot;
struct RaceTrafficSetup {VehicleSpec spec; VehicleHull hull; std::string name; unsigned car_type=20;};
struct RaceTrafficActionRecord {
    AiOwnedAction owned;
    AiTrafficAvoidanceState avoidance;
    AiTrafficStopAction stop;
    std::uint32_t epoch=0;
};
struct RaceTrafficActor {
    RaceTrafficSetup setup;
    VehicleState car;
    RaceContactPose previous_pose;
    bool previous_valid=false;
    CarAnimationState animation;
    RaceContactBox box;
    RaceTrackBodyBounds bounds;
    TrafficMotion motion;
    AiDriverForwardState driver;
    AiDriverPath path;
    AiRoadCursor cursor;
    AiRoadContext road;
    AiRoadPolicy road_policy;
    AiRoadLocation location;
    AiNeighborhood neighbors;
    AiPlannedPath published_path,driver_path,world_path; //57A530 before manager/controllers
    AiContactManeuver maneuver;
    AiTrafficActionOwner action_owner;
    std::array<RaceTrafficActionRecord,2> action_records{};
    AiActionSpeedState action_speed;
    TrackPathCoordinate coordinate;
    std::uint32_t next_action_handle=1;
    unsigned ride_category=0;
    bool actor_override_enabled=false;
    std::array<float,4> actor_override{};
    std::uint64_t registration=0;
    unsigned lane=0,appearance_variants=0;
    std::uint16_t published_heading=0;
    bool active=false,ended=false,impacted=false,crash_stop=false;
    bool relocation_pending=false,left_authored_road=false,ground_reset_pending=false;
    int authored_placement=-1;
    // 5994F2 and 59A8C0 choose the strategy again on every placement.
    AiStrategyKind strategy()const noexcept {
        return authored_placement>=0?AiStrategyKind::special:AiStrategyKind::traffic;
    }
    struct PairHistory {float magnitude=0;std::uint64_t last_tick=0;bool valid=false;};
    std::array<PairHistory,1+kRaceRivalCapacity+kRaceTrafficCapacity> pair_history{};
    float target_speed=0,progress=0,steering_scale=1;
    float speed_cap=24.58650016784668F;
    std::uint64_t activations=0,contacts=0;
};
// Fixed pool / world adapter. The ordinary mover and driver are recovered;
// scheduling, road admission and collision integration are documented separately.
// No allocations or asset loading in advance(). The course outlives this owner.
class RaceTraffic {
public:
    bool load(const std::filesystem::path&,const VehicleTrackCourse&,
              const std::vector<RaceTrafficSetup>&,std::string&,unsigned density=1,std::uint32_t* random=nullptr,bool drag=false);
    void set_local_players(bool second) noexcept {
        human_count_=second?2U:1U;
        players_.count=drag_?human_count_:0U;
    }
    void set_drag_lanes(int first,int second) noexcept {players_.categories={{first,second}};}
    bool advance(const std::array<const VehicleState*,4>&,std::uint64_t,std::string&,std::int32_t world_clock=-1,float dt=1.F/60.F,
                 const std::array<bool,4>& ghosts={},
                 const std::array<const RaceContactBox*,4>& racer_shapes={});
    bool recycle_before_controllers(const std::array<const VehicleState*,4>&,
        const std::array<const RaceContactBox*,4>&,const std::array<bool,4>&,
        std::uint64_t tick,std::int32_t clock,float dt,bool grid_held,bool wrong_way,const AiRoadCursor*,std::string&,
        bool second_wrong_way=false,const AiRoadCursor* second_road=nullptr);
    bool stage_grid(const std::array<const VehicleState*,4>&,
                         const std::array<const RaceContactBox*,4>&,
                         float spacing,float clearance,std::int32_t clock,std::string&);
    //420B40 prepares every controller/driver before420310 integrates bodies.
    bool prepare_frame(const std::array<const VehicleState*,4>&,std::uint64_t,std::string&,
                       std::int32_t,float,const std::array<bool,4>&,
                       const std::array<const RaceContactBox*,4>&,bool grid_held=false,
                       bool traffic_released=true);
    bool advance_body(unsigned,std::string&);
    void finish_frame();
    void restore_grid_movers() noexcept;
    // Original583E80 selects the rigid mover on contact.583DA0 separately
    // stops traffic only when a retained contact magnitude exceeds30.
    static void contact(RaceTrafficActor&,unsigned,const ContactVector&,std::uint64_t,const ContactRecord* record=nullptr);
    bool continue_contact(unsigned,double,std::string&,const VehicleState* published_actor=nullptr,bool refreshed=false);
    bool prepare_contact(unsigned,std::string&,bool& activated);
    bool refresh_contact(unsigned,VehicleState&,std::string&,const VehicleState*,float interval);
    float last_component_interval=-1;
    void defer_body_contacts(bool);
    // A cached neighbor still references a parked/reused actor slot. Its
    // wrapper publishes a new raw57A530 path each world epoch.
    bool world_prediction(unsigned,const AiPathActorSnapshot&,std::uint32_t,float,AiPlannedPath&)const;
    bool actor_recovering(unsigned,std::int32_t clock)const;

    const std::vector<RaceTrafficActor>& actors() const {return actors_;}
    std::vector<RaceTrafficActor>& contact_actors() {return actors_;}
    std::uint64_t decisions=0,spawns=0,retirements=0;
private:
    friend class RaceSession;
    void check_ground(std::uint64_t tick);
    bool apply_ground_resets(std::string&);
    struct ActionContext;
    RacingLineTrack lines_,backward_lines_;
    std::array<std::array<bool,128>,2> route_reverse_{};
    std::vector<AiTrafficIntersection> intersections_;
    std::array<AiNeighborActor,4+kRaceTrafficCapacity> world_nodes_{};
    std::array<TrackPathCoordinate,4> racer_coordinates_{};
    std::array<const VehicleState*,4> racers_{};
    std::array<const RaceContactBox*,4> racer_shapes_{};
    std::array<bool,4> racer_ghosts_{};
    unsigned track_number_=0;
    std::vector<AiRoadEvent> events_;
    struct SpawnRecord {
        std::int16_t road;
        std::array<std::int16_t,2> points,exit_points;
        std::array<float,2> longitudinal_offsets;
        float speed_limit;
        float near_scale,far_scale,gap_min,gap_max;
    };
    std::vector<SpawnRecord> spawn_records_;
    bool has_spawn_table_=false;
    std::vector<RaceTrafficActor> actors_;
    std::vector<std::unique_ptr<VehicleModel>> models_;
    std::vector<std::unique_ptr<VehicleTrackSession>> impact_sessions_;
    const VehicleTrackCourse* course_=nullptr;
    std::int32_t world_clock_=-1;
    float frame_seconds_=1.F/60.F;
    std::uint32_t rng_=0x60000000U;
    std::uint32_t* world_random_=nullptr;
    unsigned density_=1;
    bool drag_=false;
    AiTrafficPlayers players_{};
    unsigned human_count_=1;
    std::array<unsigned,kRaceTrafficCapacity> grid_slots_{};
    unsigned grid_count_=0;
    unsigned recycle_=0;
    float recycle_seconds_=1.F;
    std::uint64_t relocation_tick_=~std::uint64_t{0};
    std::array<unsigned,kRaceTrafficCapacity> prepared_actors_{};
    unsigned prepared_count_=0;
    std::array<bool,kRaceTrafficCapacity> advanced_actors_{};
    bool frame_prepared_=false,grid_staged_=false;
    bool activate(unsigned,AiRoadCursor,unsigned,std::uint32_t,bool,float speed_limit,std::string&,
                  float relocation_speed=-1.F,float longitudinal_offset=0.F,int authored_placement=-1);
    bool stage_authored(unsigned,float spacing,std::int32_t clock,std::string&);
    bool stage_drag_grid(float spacing,float clearance,std::int32_t clock,std::string&);
    bool stage_ordinary_grid(float spacing,float clearance,std::int32_t clock,std::string&);
    bool spawn(unsigned,const std::array<const VehicleState*,4>&,std::uint64_t,std::string&);
    bool relocate(unsigned,unsigned,std::uint32_t,float,bool,const AiRoadCursor*,std::string&);
    bool prepare_world(std::string&);
    bool plan(unsigned,std::uint32_t,std::string&);
    bool retire(unsigned,std::string&);
};
}
