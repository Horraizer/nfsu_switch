#pragma once
#include "nfsu/world_motion.h"

#include "nfsu/drive_session.h"
#include "nfsu/crash_camera.h"
#include "nfsu/track_ground.h"
#include "nfsu/camera_motion.h"
#include "nfsu/race_timing.h"
#include "nfsu/vehicle_track.h"
#include "nfsu/steering.h"
#include "nfsu/nitrous.h"
#include "nfsu/nitrous_controls.h"
#include "nfsu/race_contacts.h"
#include "nfsu/race_props.h"
#include "nfsu/ai_action.h"
#include "nfsu/ai_driver.h"
#include "nfsu/race_standings.h"
#include "nfsu/race_leaderboard.h"
#include "nfsu/race_style.h"
#include "nfsu/race_drift.h"
#include "nfsu/race_traffic.h"
#include <memory>
#include <limits>
#include <optional>

namespace nfsu {
class RaceRouteDriver;
class TimingService;
// Physical placement of cars bound to the original road-start animation.
class RaceStartCarMotion {
public:
    virtual ~RaceStartCarMotion() = default;
    // Elapsed NIS seconds. Repeated times hold the pose/phase; rewinding
    // restarts the authored controllers and excludes a teleport from travel.
    virtual bool sample(unsigned slot,float seconds,const VehicleSpec&,VehicleVec3&,
                        PlayerRigidMatrix&,std::string& error,
                        CarAnimationState* animation=nullptr,double* steering=nullptr) = 0;
};
// Optional CPU measurements, in milliseconds. No clocks are read when null.
// Six disjoint simulation stages; renderer/presentation are measured separately.
struct RaceSimulationProfile {
    double planner=0,drivers=0,rivals=0,player=0,contacts=0,tail=0;
    // Children of contacts, not additional frame time. Clock reads remain opt-in.
    double traffic_motion=0,prop_motion=0,prop_contacts=0;
    bool detailed_contacts=false;
    double contact_candidates=0,contact_queries=0,contact_response=0,contact_requeries=0;
    std::array<double,6> values() const noexcept {return {{planner,drivers,rivals,player,contacts,tail}};}
};
// Rivals have no local player's camera. Full presentation remains available
// for diagnostic comparisons, but is not required to simulate a car.
enum class RacePresentation { player, none };
struct RaceSessionWork {
    std::uint64_t frames=0, pad_updates=0, direct_updates=0, physics_steps=0;
    std::uint64_t pair_candidates=0, camera_updates=0, record_encodes=0;
    std::uint64_t rival_driver_updates=0;
};
// A completed planner/publication result for one world step. Bodies, wheel
// feedback and driver history come from the actual session, never this packet.
struct RaceRivalNitrousPlan {
    AiRivalNitrousTuning tuning;
    float road_speed=50.F;
    bool evaluate=false,traffic_lane=false,nondecreasing_road_speed=false;
    enum class StopCheck {none,physical,road};
    StopCheck stop_check=StopCheck::none;
    AiRivalNitrousRoad before_action;
    std::uint32_t published_action=0; // zero on a path-only update
};
struct RaceRivalPlan {
    VehicleRoadResetSource road_reset;
    AiDriverPath path;
    float desired_speed=0,throttle_cap=1,route_distance=0,physical_scale=1;
    int driver_category=0;
    bool enabled=true,recovery_cleanup=false,reset_car=false;
    bool finish_driver_cleanup=false;
    float speed_duration=0;
    bool physics_full_update=false, path_physics_allowed=false;
    //463B30: the second publication mutates the live Driver path before
    //45E970;463910 reuses its pre-redistribution length without a third pass.
    bool path_physics_prepared=false;
    float path_physics_length=0;
    RaceRivalNitrousPlan nitrous;
};
struct RaceRivalPlans {
    std::size_t step=0,count=0,dropped=0;
    std::array<RaceRivalPlan,3> cars{};
    RaceRivalPlan human;
    bool drag_steering=false;
    int human_drag_lane=-1;
    // Owned by the planner for the entire live race; never points into plans.
    std::uint32_t* gearbox_world_random=nullptr;
};
struct RacePairObservation {
    unsigned first=0,second=0; // Player0, then the configured rival slots1..3.
    RacePairContact contact;
    std::uint32_t audio_order=0;
    std::uint8_t other_kind=0;
    VehicleVec3 forward{1,0,0},up{0,0,1};
    double slide_mps=0;
};
struct RacePairFrame {
    std::size_t step=0,count=0,dropped=0;
    std::array<RacePairObservation,128> pairs{};
};
// Optional diagnostic sink for the production queue; absent in ordinary play.
struct RaceQueuedContact {
    unsigned a=0,b=0;
    std::size_t polygon=std::numeric_limits<std::size_t>::max();
    float remaining=0;
    ContactVector impulse{};
    VehicleVec3 point{};
    std::array<VehicleVec3,2> position{},velocity{},angular_velocity{};
    std::array<PlayerRigidMatrix,2> axes{};
    std::size_t prop=std::numeric_limits<std::size_t>::max();
};
struct RaceRivalSetup {
    VehicleSpec spec;
    VehiclePose pose;
    VehicleHull hull;
    std::string name;
    std::string car_type{};
    unsigned ai_mode=1; // Original configuration736, independent of difficulty735.
    int actor_id=-1; // Original config identity, independent of the grid slot.
    std::int16_t start_road=-1;
};
struct RaceDriverWallContact {bool active=false,recent_strong=false;};

// Segment adapter for the chase camera's collision hook. The hook itself
// is an approximation documented by #59; contacts use #60's track world.
class RaceCameraWorld final : public ChaseCameraWorld, public CrashCameraWorld {
public:
    explicit RaceCameraWorld(const TrackContactWorld& world) : world_(world) {}
    double clear_fraction(const VehicleVec3& from, const VehicleVec3& to) const override;
    VehicleVec3 clear_race_eye(const VehicleVec3& from, const VehicleVec3& to) const override;
    bool ground(const AiDriverPoint&,float&) const override;
    float surface_height_offset(const VehicleVec3&) const override;
private:
    const TrackContactWorld& world_;
    mutable TrackGroundCache ground_cache_, camera_ground_cache_;
};

// Event-1 integration: one pad tick at60Hz, four physics/collision slices,
// route events, race timing, then chase camera. No wall clock or file access.
// The course must outlive the session. Failure is terminal for this session.
class RaceSession {
public:
    explicit RaceSession(const VehicleTrackCourse& course);
    RaceSession(const VehicleTrackCourse& course, const VehicleSpec& spec,
                RaceSteering steering = RaceSteering::baseline,
                const VehicleHull& hull = stock_240sx_hull(),
                RacePresentation presentation = RacePresentation::player);
    ~RaceSession();
    // Local loading-to-drive boundary only. No solver, RNG or world tick.
    void prime_live_pad(const GamepadFrame& grid) { controls_.update(grid); }
    bool set_crash_camera(const CrashCameraRoadSource*,unsigned intensity,unsigned track,std::string&);
    unsigned crash_camera_event()const noexcept{return crash_camera_.event();}
    bool crash_windows_damaged() const noexcept { return crash_windows_damaged_; }
    void set_damage_layout(const CarDamageLayout& layout) {
        spec_.damage_layout=layout;
        model_.set_damage_layout(layout);
    }
    std::uint32_t window_damage_parts() const noexcept {
        if(!crash_windows_damaged_) return car().panel_damage.parts;
        std::uint32_t parts=0;
        for(unsigned i=8;i<14;++i)
            if(!spec_.damage_layout.ready() || spec_.damage_layout.sectors[i]>=0)parts|=3u<<(2*i);
        return parts;
    }
    float next_world_frame_seconds()const noexcept;
    float terrain_effect_distance(const VehicleVec3& position,const RaceSession* second_driver=nullptr) const noexcept;
    bool crash_camera_enabled()const noexcept{return crash_source_!=nullptr;}
    double world_frame_seconds()const noexcept{return frame_seconds_;}
    // Texture, neon and emitter phases use 60 Hz world time, including
    // variable display intervals when a mode has no crash camera.
    std::uint64_t world_visual_frame()const noexcept{return std::uint64_t(visual_frames_);}
    void use_retail_race_camera() noexcept { chase_.use_retail_race_mover(); }
    bool set_camera_table(const ChaseCameraTable&,std::string& error,int initial_pov=0);
    bool set_drag(bool enabled,std::string& error,float shift_scale=1.F);
    bool is_drag() const {return drag_;}
    bool bind_world_obstacle(std::uint32_t type,int enter,int leave,WorldObstacleBinding&)const;
    bool world_obstacle_status(const WorldObstacleBinding&,const VehicleState&,float progress,WorldObstacleStatus&)const;
    const VehicleState* world_object_state(unsigned index) const {
        return index<world_objects_.size()&&world_objects_[index].enabled?&world_objects_[index].state:nullptr;
    }
    float travelled_distance() const noexcept{return travelled_distance_;}
    unsigned drag_shifts() const {return drag_shifts_;}
    unsigned drag_perfect_shifts() const {return drag_perfect_shifts_;}
    unsigned drag_category() const {return drag_category_;}
    float drag_shift_scale() const {return drag_shift_scale_;}
    float drag_upshift_rpm() const {return model_.request_upshift_rpm()[(car().gear>=0&&car().gear<int(kVehicleGearSlots))?car().gear:0];}
    bool set_lap_knockout(bool enabled,std::string& error,unsigned laps=3);
    bool is_lap_knockout() const {return lap_knockout_;}
    bool set_time_trial(std::int32_t ticks,std::string& error);
    bool is_time_trial()const{return time_limit_ticks_>0;}
    std::int32_t time_limit_ticks()const{return time_limit_ticks_;}
    std::int32_t time_left_ticks()const{return time_limit_ticks_>timing_.race_ticks?time_limit_ticks_-timing_.race_ticks:0;}
    bool set_rivals(const std::vector<RaceRivalSetup>&,std::string& error,
                    RacePresentation presentation = RacePresentation::none,
                    unsigned player_grid = 1);
    // Explicit original-driver/selector3 seam. The caller supplies recovered
    // low-slip configuration and complete current planner results. No fallback
    // to the test route driver when planning is missing or refuses.
    // Experimental two-human world. Both use the ordinary player controls;
    // no AI planning or physical assistance is applied to the remote human.
    bool set_human_rival(const RaceRivalSetup&,std::string& error,const ChaseCameraTable* local_camera=nullptr);
    bool set_local_crash_cameras(const CrashCameraRoadSource&,const CrashCameraRoadSource&,
                                 unsigned track,std::string&);
    bool advance_humans(const std::array<GamepadFrame,2>&,std::string& error,
                        const std::array<RaceRivalPlans,2>* drag_plans=nullptr,
                        RaceSimulationProfile* profile=nullptr,TimingService* timer=nullptr,
                        const std::array<std::optional<AiRoadCursor>,2>& prior_roads={});
    bool local_multiplayer() const noexcept {return human_rival_&&shared_local_camera_;}
    bool human_rival() const noexcept {return human_rival_;}
    void set_human_reset_source(VehicleRoadResetSource source){vehicle_.set_road_reset_source(source);}
    void enable_rival_physics_switching() noexcept;
    unsigned physical_selector() const noexcept {return physical_selector_;}
    // Physical lifecycle is interleaved with per-actor controller decisions.
    void begin_rival_controller(unsigned slot,std::uint32_t* random,float world_dt);
    void end_rival_controller(unsigned slot,RaceRivalPlan&);
    bool set_planned_rivals(const std::vector<RaceRivalSetup>&,
                            const std::array<float,3>& low_slip,std::string& error,
                            unsigned player_grid = 1);
    bool set_traffic(const std::filesystem::path&,const std::vector<RaceTrafficSetup>&,std::string&,unsigned density=1,std::uint32_t* random=nullptr,int track_number=0);
    bool prepare_road_grid(float spacing,float clearance,std::string& error);
    std::uint32_t& world_random_state() noexcept {return world_random_?*world_random_:contact_seed_;}
    bool stage_traffic_grid(float spacing,float clearance,std::string& error);
    const RaceProps* props() const {return props_.get();}
    const VehiclePropContactFrame& prop_contacts() const {return prop_contacts_;}
    bool recycle_traffic_before_controllers(const AiRoadCursor* human_road,std::string& error,
                                            const AiRoadCursor* second_road=nullptr);
    // The world manager also exists on tracks with an empty actor pool.
    const RaceTraffic* traffic() const {return traffic_&&!traffic_->actors().empty()?traffic_.get():nullptr;}
    bool start(std::string& error,const VehiclePose* pose=nullptr,
               float countdown_step=kRaceCountdownStepSeconds,float cinematic_seconds=0,
               unsigned road_scene_slots=0,float road_scene_end_seconds=0);
    void set_road_start_motion(std::unique_ptr<RaceStartCarMotion> motion) {
        road_start_motion_=std::move(motion);
    }
    void set_road_release_pose(unsigned actor,const VehicleVec3&,const PlayerRigidMatrix&);
    // Diagnostics: replay authored route crossings at the finish scene.
    bool arm_finish_probe(std::string& error);
    bool prepare_leaderboard(const std::filesystem::path&,const std::string& player_car,std::string&);
    bool prepare_style(const std::filesystem::path&,std::string&,unsigned event=3,bool virtual_opponents=true);
    const RaceStyle& style() const {return style_;}
    void consume_drift_notice() noexcept {style_.consume_drift_notice();}
    const RaceDrift& drift() const {return drift_;}
    const DriftCompetition& drift_competition() const {return drift_competition_;}
    bool is_drift() const {return spec_.drift_mode;}
    bool has_finish_driver() const {return finish_driver_enabled_ || rival_count() || is_drift() || is_time_trial();}
    // Ordinary solo Quick Race still switches the finished human to action17.
    void enable_finish_driver() noexcept {if(!started_)finish_driver_enabled_=true;}
    void set_player_name(const std::string& name) { if(!name.empty())player_name_=name; }
    const std::string& player_name() const { return player_name_; }
    std::string leaderboard_label(unsigned actor) const;
    RaceSplitNotice split_notice(unsigned player) const {
        return player<split_notices_.size()?split_notices_[player]:RaceSplitNotice{};
    }
    RaceLeaderboardMode leaderboard_mode() const {return leaderboard_cycle_.shown;}
    bool leaderboard_ready() const {return gap_map_.valid;}
    bool advance(const GamepadFrame& pad, std::string& error,
                 RaceSimulationProfile* profile=nullptr,TimingService* timer=nullptr);
    bool advance_planned(const GamepadFrame&,const RaceRivalPlans&,std::string& error,
                         RaceSimulationProfile* profile=nullptr,TimingService* timer=nullptr);
    // Already processed driver controls: no pad quantization, player reverse
    // assist or player steering filter. Uses selector1 unless configure_ai
    // explicitly selects the bounded selector3 adapter; no AI planning here.
    // Only a configured selector3 car accepts the ordinary reverse request0.
    bool advance_driver(const VehicleInput& input, std::string& error,int ai_gear_request=-1);
    // Diagnostic opt-in until planner/recovery integration is complete.
    bool configure_ai(float low_slip,std::string& error);
    const AiPhysicsState& ai_physics() const { return vehicle_.ai_physics(); }
    const VehicleState& car() const { return vehicle_.state(); }
    const CarAnimationState& animation() const { return animation_; }
    double light_service_brake() const { return service_brake_; }
    const RaceProgress& progress() const { return vehicle_.progress(); }
    const RaceTimingState& timing() const { return timing_; }
    bool actor_ghost(unsigned actor) const {
        // Native contact diagnostics can own bodies before a timing roster.
        if(actor>=timing_.racers.size())return false;
        return race_racer_body_ghost(timing_.racers[actor],timing_.now_ticks);
    }
    bool actor_recovering(unsigned actor) const {
        if(actor==0)return vehicle_.owner_recovery_active(timing_.now_ticks);
        return actor<=rivals_.size()&&rivals_[actor-1]->vehicle_.owner_recovery_active(timing_.now_ticks);
    }
    bool actor_visible(unsigned actor) const {
        return !race_racer_hidden(timing_.racers.at(actor),timing_.now_ticks,
            float(frame_seconds_),timing_.step);
    }
    const RaceTimingConfig& timing_config() const { return timing_config_; }
    bool start_cinematic() const { return timing_.stage==RaceStage::prerace; }
    void update_start_stage();
    // Live single-player loading only. Supply the active time from world
    // creation to asset readiness before the first simulation step.
    bool set_loading_elapsed_us(std::uint64_t elapsed_us);
    bool skip_start_cinematic();
    // The same-race restart sequence releases parked traffic at GO.
    void set_traffic_scene_tail(unsigned frames) noexcept {traffic_scene_tail_=frames;}
    void hold_traffic_for_restart() noexcept {restart_traffic_held_=true;}
    std::int64_t start_scene_ticks() const noexcept;
    bool start_scene_finished(unsigned post_go_frames) const noexcept;
    const ChaseCameraView& camera() const { return view_; }
    const std::array<float,3>& camera_velocity()const {return camera_motion_.velocity();}
    const VehicleSpec& spec() const { return spec_; }
    NitrousSnapshot nitrous() const {
        return lan_nitrous_view_?*lan_nitrous_view_:nitrous_snapshot(nitrous_resource_,nitrous_clock_);
    }
    bool nitrous_purging() const {
        return timing_.stage==RaceStage::countdown&&timing_.outcome==RaceOutcome::running&&nitrous().active;
    }
    bool nitrous_boosting() const {
        return timing_.stage==RaceStage::racing&&timing_.outcome==RaceOutcome::running&&nitrous().active;
    }
    float turbo_pressure() const { return turbo_.value; }
    const VehicleTrackTelemetry& telemetry() const { return track_telemetry_.back(); }
    std::uint64_t placement_generation() const {return telemetry().resets+cinematic_placements_;}
    const std::array<VehicleTrackTelemetry,kDriveStepsPerFrame>& physics_telemetry() const { return track_telemetry_; }
    const std::vector<std::uint8_t>& record() const;
    const RaceSessionWork& work() const { return work_; }
    const VehicleTrackCourse& course() const { return course_; }
    RaceSteering steering_mode() const { return steering_mode_; }
    const SteeringState& steering_state() const { return steering_state_; }
    const SteeringResult& steering_result() const { return steering_result_; }
    std::size_t rival_count() const {return rivals_.size();}
    RaceSession& rival(std::size_t i) {return *rivals_.at(i);}
    const RaceSession& rival(std::size_t i) const {return *rivals_.at(i);}
    const AiDriverForwardState& rival_driver(std::size_t i) const {return original_drivers_.at(i);}
    const AiDriverPath& rival_driver_path(std::size_t i) const {return original_driver_paths_.at(i);}
    const std::string& rival_name(std::size_t i) const {return rival_setup_.at(i).name;}
    unsigned rival_ai_mode(std::size_t i) const {return rival_setup_.at(i).ai_mode;}
    int rival_actor_id(std::size_t i) const {
        const int authored=rival_setup_.at(i).actor_id;
        return authored>=0?authored:100+int(i);
    }
    std::int16_t rival_start_road(std::size_t i) const {return rival_setup_.at(i).start_road;}
    std::uint64_t pair_impulses() const {return pair_impulses_;}
    // Last completed port pair-solver batch. Geometry/impulses are explicit
    // adapter outputs, not original contact-list strength or callback parity.
    const RacePairFrame& pair_contacts() const {return pair_frame_;}
    // Read the completed world owner's persistent contacts, in stored order.
    // Actor0 is human,1..3 rivals. No solver work or allocation on this read.
    void visit_actor_contacts(unsigned actor,void* context,
        void (*visit)(void*,const ContactRecord&)) const;
    void visit_actor_pairs(unsigned actor,void* context,
        void (*visit)(void*,unsigned,unsigned,const ContactRecord&)) const;
    RaceDriverWallContact driver_wall_contact(unsigned actor) const noexcept;
    unsigned player_position() const;
    bool player_won() const;
    std::array<unsigned,4> result_positions() const noexcept;
    std::vector<RaceResultRow> result_rows() const;
    const RaceStandings& standings() const {return standings_;}
    float competitive_progress(unsigned actor) const {return gap_actors_.at(actor).progress;}
private:
    bool advance_impl(const GamepadFrame*, const VehicleInput*, std::string&,int ai_gear_request=-1,
                       const RaceRivalPlans* plans=nullptr,
                       RaceSimulationProfile* profile=nullptr,TimingService* timer=nullptr,
                       const GamepadFrame* remote_pad=nullptr,RaceRivalPlan* rival_plan=nullptr,
                      const RaceRivalPlans* remote_drag=nullptr);
    bool set_rivals_impl(const std::vector<RaceRivalSetup>&,std::string&,RacePresentation,
        const std::array<float,3>*,unsigned player_grid=1);
    void update_rival_nitrous(const RaceRivalNitrousPlan&,const RaceSession& world,
                              unsigned actor) noexcept;
    void encode() const;
    const VehicleTrackCourse& course_;
    VehicleSpec spec_;
    VehicleModel model_;
    VehicleTrackSession vehicle_;
    NitrousControls controls_;
    NitrousResource nitrous_resource_;
    std::optional<NitrousSnapshot> lan_nitrous_view_;
    NitrousEngineState nitrous_engine_;
    std::uint32_t nitrous_clock_ = 0;
    AiRivalNitrousState rival_nitrous_;
    std::uint32_t nitrous_action_=0;
    bool action_nitrous_request_=false;
    TurboDisplayState turbo_;
    ChaseCamera chase_;
    RaceCameraWorld camera_world_;
    RaceCrashCamera crash_camera_;
    const CrashCameraRoadSource* crash_source_=nullptr;
    VehicleVec3 terrain_effect_anchor_{};
    double frame_seconds_=kDriveFrameSeconds,external_frame_seconds_=0;
    double real_frame_seconds_=kDriveFrameSeconds;
    std::uint32_t steering_ticks_=kRaceWorldStartTicks;
    double visual_frames_=0;
    std::int32_t cinematic_start_ticks_=kRaceWorldStartTicks;
    std::int32_t cinematic_end_ticks_=0;
    std::int32_t cinematic_skip_ticks_=0;
    unsigned road_scene_slots_=0;
    struct RoadReleasePose { VehicleVec3 position;PlayerRigidMatrix axes; };
    std::optional<RoadReleasePose> road_release_pose_;
    std::unique_ptr<RaceStartCarMotion> road_start_motion_;
    unsigned traffic_scene_tail_=0;
    float road_scene_seconds_=0,road_scene_release_=0,road_scene_end_=0;
    bool road_scene_release_pending_=false;
    ChaseCameraView view_;
    CameraMotion camera_motion_;
    CameraImpactShake camera_shake_;
    int presented_pov_=0;
    unsigned presented_crash_=0;
    bool presented_look_back_=false;
    RaceTimingConfig timing_config_;
    RaceTimingState timing_;
    std::vector<RaceTimingEvent> timing_events_;
    VehicleInput inputs_[kDriveStepsPerFrame]{};
    std::array<VehicleTrackTelemetry,kDriveStepsPerFrame> track_telemetry_{};
    mutable std::vector<std::uint8_t> record_;
    mutable bool record_dirty_ = false;
    mutable RaceSessionWork work_;
    RacePresentation presentation_;
    CarAnimationState animation_;
    double service_brake_ = 0;
    bool place_road_grid_car(const VehiclePose&,std::uint32_t* grid_random,std::string&);
    bool road_grid_placed_=false;
    bool started_ = false;
    bool lap_knockout_ = false;
    std::int32_t time_limit_ticks_=0;
    bool drag_ = false;
    float travelled_distance_=0; // actor3B8; absolute-speed integral, not road coordinate
    unsigned drag_category_ = 3;
    unsigned drag_shifts_=0,drag_perfect_shifts_=0;
    float drag_shift_scale_ = 1.F;
    AiDriverForwardState drag_driver_;
    bool ai_physics_ = false;
    unsigned physical_selector_ = 1;
    std::int32_t rival_full_ticks_ = 0;
    void select_rival_physics(unsigned selector);
    void select_rival_physics(unsigned selector,std::int32_t world_clock,
                              std::uint32_t* world_random);
    std::int32_t rival_path_block_ticks_=0;
    RaceSteering steering_mode_ = RaceSteering::baseline;
    SteeringState steering_state_;
    SteeringResult steering_result_;
    std::uint64_t steering_steps_ = 0;
    std::uint32_t steering_contact_tick_ = kRaceWorldStartTicks; // CarCollisionBody +14C
    float steering_max_speed_ = 1;
    bool steer_input(VehicleInput&, int substep, std::string& error);
    RaceContactBox contact_box_;
    RaceTrackBodyBounds contact_bounds_;
    std::unique_ptr<RaceTraffic> traffic_;
    std::unique_ptr<RaceProps> props_;
    VehiclePropContactFrame prop_contacts_;
    std::vector<RaceRivalSetup> rival_setup_;
    std::vector<std::unique_ptr<RaceSession>> rivals_;
    unsigned player_grid_=1;
    unsigned registration_rank(unsigned actor) const noexcept;
    std::vector<std::unique_ptr<RaceRouteDriver>> rival_drivers_;
    std::array<AiDriverForwardState,3> original_drivers_{};
    //Driver+10 survives physical spline reconstruction and placement.
    std::array<AiDriverPath,3> original_driver_paths_{};
    std::uint64_t cinematic_placements_=0;
    AiDriverForwardState finish_driver_;
    std::vector<RaceProgressEvent> finish_probe_events_;
    bool planned_rivals_=false;
    bool switch_rival_physics_=false;
    std::uint64_t rival_controller_step_=~std::uint64_t(0),rival_controller_end_=~std::uint64_t(0);
    bool human_rival_=false,lan_player_=false,finish_driver_enabled_=false;
    friend class LanRaceView;
    friend class LanRaceWorld;
    std::uint64_t pair_impulses_=0;
    RacePairFrame pair_frame_;
    // Four racers and a bounded authored traffic pool. Records
    // and the world PRNG survive successive contacts.
    struct WorldObjectBody {
        VehicleState state;
        VehicleSpec spec;
        RaceContactBox box;
        RaceTrackBodyBounds bounds;
        bool enabled=false;
        bool animated=false;
        WorldMotionClock clock;
        RaceContactPose history;
        std::array<std::size_t,2> clips{{kNoHandle,kNoHandle}};
        std::array<float,16> placement{};
        TrackPathCoordinate reference;
        bool reference_ready=false;
        WorldTrainPrediction train_prediction;
    };
    std::vector<WorldObjectBody> world_objects_;
    std::vector<WorldMotionClip> world_motion_clips_;
    void initialize_world_object(unsigned);
    bool prepare_world_motion(const std::filesystem::path&,std::string&);
    bool reset_world_motion(std::string&);
    bool advance_world_motion(float,int,std::string&,int second_lane=-1);
    bool place_world_motion(unsigned,bool,std::string&);
    struct WorldContactPair {
        unsigned a=0,b=0;
        std::size_t polygon=std::numeric_limits<std::size_t>::max();
        std::size_t prop_a=std::numeric_limits<std::size_t>::max();
        std::size_t prop=std::numeric_limits<std::size_t>::max();
        bool object=false;
        ContactRecord record;
        RaceHullCache query;
        bool track() const {return polygon!=std::numeric_limits<std::size_t>::max();}
        bool scenery() const {return prop!=std::numeric_limits<std::size_t>::max()||
            prop_a!=std::numeric_limits<std::size_t>::max();}
        bool cars() const {return !track()&&!scenery()&&!object;}
    };
    std::vector<WorldContactPair> world_contact_pairs_;
    struct WorldTrackShape {
        std::size_t polygon;
        unsigned id;
        bool expanded=true;
        std::array<float,4> bounds{};
        ContactVector normal{};
    };
    std::vector<WorldTrackShape> world_track_shapes_;
    std::vector<bool> world_shape_ids_;
    // Reserve only ordinary racer/legacy placeholder slots until traffic is configured.
    std::vector<RaceTrackPolygonCache> world_track_caches_=std::vector<RaceTrackPolygonCache>(10);
    bool external_contact_owner_=false;
    bool restart_traffic_held_=false;
    friend class RaceRun;
    friend struct RaceWorldContactProbe;
    bool resolve_world_contacts(const std::array<RaceContactPose,4>&,
        const std::array<std::uint64_t,4>&,std::string&,RaceSimulationProfile*,TimingService*,
        std::vector<RaceQueuedContact>* trace=nullptr,bool held_racers=false);
    std::vector<std::uint64_t> contact_traffic_epochs_;
    std::uint32_t contact_seed_=12345;
    std::uint32_t* world_random_=nullptr;
    bool crash_windows_damaged_=false;
    float contact_component_interval_=0;
    RaceStandings standings_;
    RaceGapMap gap_map_;
    RaceLeaderboardCycle leaderboard_cycle_;
    std::array<std::string,4> car_labels_;
    std::string player_name_="YOU";
    std::array<RaceGapActor,4> gap_actors_{};
    std::array<RaceSplitNotice,2> split_notices_{};
    void update_standings();
    bool update_race_camera(bool reset,bool finishing,bool previous_wrong_way,std::string& error);
    bool shared_local_camera_=false;
    RaceStyle style_;
    RaceDrift drift_;
    DriftCompetition drift_competition_;
    unsigned drift_class_=0;
    float drift_reference_speed_=0;
    RaceStyleDriving style_driving_;
    RaceStyleNearMiss near_miss_;
    std::vector<RaceHullCache> near_pass_cache_=std::vector<RaceHullCache>(3);
    float drafting_=0;
    float external_human_drafting_=-1;
    bool external_human_wall_contact_=false;
    std::vector<bool> style_shortcuts_;
    void update_style(const RaceSession* shared_world=nullptr,unsigned actor=0);
};

struct RaceInputRun {
    std::uint32_t ticks = 0;
    std::uint32_t buttons = 0;
    std::int32_t steer = 0;
};
constexpr std::size_t kRaceInputMaxTicks = 120000;
bool parse_race_input(const std::string& text, std::vector<RaceInputRun>& runs,
                      std::string& error);
std::string format_race_input(const std::vector<RaceInputRun>& runs);
GamepadFrame race_input_frame(const RaceInputRun& run, std::uint64_t tick);
void append_race_input(std::vector<RaceInputRun>& runs, const GamepadFrame& pad);

enum class RaceDrivingLine {
    progress_spline,
    event1_forward,
    event8_forward,
    // One derived lane per circuit track and direction (see race_session.cpp
    // for how each table was produced and pinned), then the derived drift
    // lanes.
    circuit1001_forward, circuit1001_reverse, circuit1002_reverse,
    circuit1004_forward, circuit1004_reverse, circuit1005_reverse,
    circuit1006_forward, circuit1006_reverse, circuit1007_forward,
    circuit1007_reverse, circuit1008_forward, circuit1008_reverse,
    drift1301_forward, drift1302_forward, drift1303_forward,
    drift1304_forward, drift1305_forward, drift1306_forward,
    drift1307_forward, drift1308_forward,
    // The forward drag lanes (owner task 2026-10-15). The reverse drag
    // events stay on the progress spline until the reverse derivation is
    // fixed: a reverse table came out byte-identical to its forward one,
    // which a traversal of the same corridor backwards cannot be.
    drag1201_forward, drag1202_forward, drag1206_forward, drag1207_forward,
    drag1210_forward, drag1214_forward,
    // Track 1003's reverse lane, the one direction no circuit event
    // races; the lap-knockout events 5 and 10 (owner task 2026-10-18) do.
    circuit1003_reverse,
};

// The lane the auto-driver follows for one supported circuit event: events 1
// and 8 keep their named lines, every other supported circuit takes its
// track-and-direction table, and anything else follows the raw progress
// spline. Events sharing a track and direction share one table.
RaceDrivingLine race_event_driving_line(std::uint32_t event) noexcept;

// Pure pursuit with curvature braking, 10 Hz decisions and quantized steering.
// Events 1 and 8 select authored test-driver offsets; other courses follow their spline.
// This changes controller values only, never pose, progress or reset state.
// Host regression driver, not the retail AI. Event1 includes a brief opening
// parking-brake stroke to exercise live tyre smoke before the clean drive.
class RaceRouteDriver {
public:
    explicit RaceRouteDriver(RaceDrivingLine line = RaceDrivingLine::progress_spline) : line_(line) {}
    GamepadFrame sample(const RaceSession& session);
private:
    RaceDrivingLine line_;
    std::uint64_t ticks_ = 0;
    bool accelerating_ = true;
    double desired_speed_ = 10.0; // host route driver; not the retail AI
    // Stuck-recovery state for the derived circuit lanes; zero when idle.
    int stuck_ = 0;
    int recovering_ = 0;
    GamepadFrame held_;
};

std::vector<std::string> race_session_hud(const RaceSession& session, std::uint32_t event_number = 1);

// Opaque passes rendered with the same camera, track first and car second.
// A depth tie belongs to the car. MaterialStateMode::off is required for
// both passes; alpha blending across separate depth buffers is not modeled.
bool compose_race_frame(const Frame& track, const Frame& car, Frame& composed);
bool compose_race_frame(const Frame& track, const Frame& car,
                        std::vector<unsigned char>& rgba);

} // namespace nfsu
