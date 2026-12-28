#include "nfsu/intro_ai.h"
#include "nfsu/race_events.h"
#include "nfsu/ai_path_choice.h"
#include "nfsu/ai_recovery.h"
#include "nfsu/ai_catchup.h"
#include "nfsu/ai_powertrain.h"
#include "nfsu/ai_rival_action.h"
#include "nfsu/race_setup.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <limits>
#include <stdexcept>
namespace nfsu {
using AiStopCheck=RaceRivalNitrousPlan::StopCheck;
static_assert(kAiPathWorldActors>=4+kRaceTrafficCapacity,"AI snapshot covers the complete traffic pool");
class IntroAiPlanner::State : public RaceControllerRoads {
    HumanRoadPlacement human_placement_;
    std::array<AiRoadContext,4> contexts{};
    std::array<AiRoadPolicy,4> policies{};
    std::array<AiRivalActionController,3> actions_{};
    std::array<std::uint32_t,3> controller_tick_{};
    std::array<RaceRivalPlan,3> retained_plan_{};
    std::array<bool,3> no_road_stop_{}; // original Controller+410, cleared by placement/reset
    std::array<std::uint64_t,3> observed_resets_{};
    std::array<bool,3> road_placement_published_{};
    struct ResetCategoryFrame {
        AiPathPlannerInput planner;
        AiPathCollisionWorld world;
        AiNeighborhood neighbors;
        AiRoadChain chain;
        const RaceSession* race=nullptr; // valid through this plan's physics/placement phase
    };
    std::array<std::unique_ptr<ResetCategoryFrame>,3> reset_category_{};
    float route_length_=0;
    std::array<unsigned,3> full_updates_{},partial_updates_{},retained_updates_{};
    std::array<AiPlannedPath,4> published{};
    AiPlannedPath human_drag_path_{};
    AiRoadHorizons human_drag_horizons_{};
    bool human_finish_controller_=false;
    bool human_drag_controller_=false;
    std::array<AiDriverPoint,4> bounds_min{},bounds_max{};
    std::uint32_t rng=0x60000000U;
    unsigned frames=0,rival_count_=0;
    struct RailQuery {
        const RaceSession* world=nullptr;const RaceSession* driver=nullptr;
        const AiRoadContext* road=nullptr;
        WorldObstacleBinding binding;WorldObstacleStatus status;unsigned reads=0;
    };
    std::array<RailQuery,4> rail_{};
    void update_human_controller(const RaceSession& race) {
        const bool finish=race.has_finish_driver()&&race.timing().outcome==RaceOutcome::finished;
        // 42FD57 tests the signed forward speed before 42D892/42E190
        // installs the human drag controller. On the grid the ordinary
        // controller still owns the car. Its road/path cannot seed the
        // new drag Driver. 435315 also replaces the controller on finish.
        const bool drag=drag_&&!finish&&(human_drag_controller_||
            (!race_car_held(race.timing())&&race.car().owner_speeds.forward>1.F));
        if(finish==human_finish_controller_&&drag==human_drag_controller_)return;
        human_drag_controller_=drag;
        contexts[3]={};contexts[3].category=int(human_grade_);
        policies[3]={};published[3]={};human_drag_path_={};lanes[3]={};rail_[3]={};
        human_finish_controller_=finish;
    }
    static bool rail_read(void* opaque,WorldObstacleStatus& out) {
        auto& q=*static_cast<RailQuery*>(opaque);const auto& actor=*q.driver;
        if(!q.world->world_obstacle_status(q.binding,actor.car(),actor.progress().coordinate.distance,out))return false;
        out.available=out.available&&q.road&&q.road->flags.first_obstacle>=0;
        q.status=out;++q.reads;return true;
    }
    static void rail_clear(void* opaque){auto& q=*static_cast<RailQuery*>(opaque);q.binding={};q.status={};}
    static bool rail_decide(void* opaque,const AiRoadEvent& event,bool& take) {
        auto& q=*static_cast<RailQuery*>(opaque);
        if(!q.world->bind_world_obstacle(event.obstacle_type,event.obstacle_enter,event.obstacle_leave,q.binding))return false;
        WorldObstacleStatus status;if(!rail_read(opaque,status))return false;
        take=!status.clear;return true;
    }
    bool trace_recovery=false;
    bool retail_speed_=false;
    int direction_=0;
    unsigned track_number_=1003;
    bool drag_=false;
    int road_decision_start_=0;
    float catchup_weight_=0;
    bool catchup_enabled_=true;
    unsigned traffic_selector_=0;
    std::array<std::array<AiCatchupTuning,4>,3> catchup_tuning_{};
    std::array<AiCatchupState,3> catchup_{};
    AiCatchupHistory human_history_{};
    unsigned human_grade_=0,catchup_updates_=0;
    std::array<unsigned,3> rival_grades_{};
    bool human_ready_=false;
    std::uint32_t prepared_tick_=std::numeric_limits<std::uint32_t>::max();
    std::array<float,3> catchup_low_{{1,1,1}},catchup_high_{{1,1,1}};
    std::array<DragLaneState,4> lanes{};
    std::array<float,3> drag_launch{};
    struct Recovery {
        std::vector<AiRecoveryContact> contacts;
        std::vector<AiStrategyContact> strategy_contacts;
    };
    std::array<Recovery,3> recovery{};
    std::array<AiRecoveryHistory,3> recovery_history_{};
    std::array<bool,3> stalled_reset_{};
    std::array<float,3> recovery_progress_{},recovery_rate_{};
    bool recovery_progress_ready_=false;
    float recovery_previous_dt_=1.F/60.F;
    std::array<int,4> selected_context{};
    std::array<AiSpeedConfiguration,4> speed_config{};
    std::array<AiSpeedPolicyState,3> speed_state{};
    static std::uint32_t u32(const unsigned char* p) {
        return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
    }
    bool reset_category(unsigned i,const VehicleState& car,std::int32_t clock) {
        auto& context=contexts[i];
        const auto* route=context.selected?lines.find(context.road.route):nullptr;
        if(!route||context.road.point>=route->points.size())return false;
        int category=int(rival_grades_[i]);
        if(actions_[i].road_category_probe(drag_)==AiRoadCategoryProbe::nearest_lane) {
            AiPathPlannerInput empty_planner;AiRoadChain empty_chain;AiNeighborhood empty_neighbors;
            AiRivalActionInput probe;
            auto* retained=reset_category_[i].get();
            probe.planner=retained?&retained->planner:&empty_planner;
            probe.road=retained?&retained->chain:&empty_chain;
            probe.neighbors=retained?&retained->neighbors:&empty_neighbors;
            probe.world=retained?&retained->world:nullptr;
            probe.ride_category=category;probe.force_traffic_action=drag_;
            const AiDriverPoint position{float(car.position.x),float(car.position.y),float(car.position.z)};
            probe.nearest_lane=ai_road_nearest_lane(*route,context.road.point,position);
            if(retained) {
                if(!retained->race)return false;
                //4576B0 dereferences live bodies through retained neighbor IDs.
                //Keep neighbor order/cells and cached paths, not stale body poses.
                auto& world=retained->world;const auto& race=*retained->race;
                //57A300 filters only a newly built list.5832A0 parks the
                //same Actor and59A7C0 reuses it on relocation; registration
                //is spawn order, not object identity.4576B0/57B520 keep
                //retained entries until the next neighborhood rebuild.
                for(unsigned j=0;j<world.count;++j) {
                    if(j<3&&j>=rival_count_)continue;
                    const VehicleState* body=nullptr;
                    if(j<4)body=j==i?&car:j==3?&race.car():&race.rival(j).car();
                    else {
                        if(!race.traffic()||j-4>=race.traffic()->actors().size())return false;
                        body=&race.traffic()->actors()[j-4].car;
                    }
                    auto& a=world.actors[j];
                    a.position={float(body->position.x),float(body->position.y),float(body->position.z)};
                    a.velocity=j==i?body->owner_motion.velocity:
                        AiDriverPoint{float(body->velocity.x),float(body->velocity.y),float(body->velocity.z)};
                    a.forward=body->owner_motion.axes[0];a.heading=body->owner_motion.heading;
                    a.signed_speed=body->owner_speeds.forward;a.absolute_speed=body->owner_speeds.magnitude;
                    if(j<3)a.action=actions_[j].current().kind;
                    if(j==i) {
                        a.acceleration=body->owner_motion.acceleration;
                        a.selector=race.rival(i).physical_selector();
                    }
                    if(j>=4) {
                        const auto& traffic=race.traffic()->actors()[j-4];
                        const auto& q=body->orientation;
                        a.forward=body->rigid_body_ready?body->rigid_body.axes[0]:
                            AiDriverPoint{{float(1-2*(q.y*q.y+q.z*q.z)),float(2*(q.x*q.y+q.w*q.z)),float(2*(q.x*q.z-q.w*q.y))}};
                        a.heading=track_angle(a.forward[0],a.forward[1]);
                        a.action=traffic.action_owner.current.kind;
                        a.traffic_prediction_ready=true;
                        if(!race.traffic()->world_prediction(j-4,a,std::uint32_t(clock),
                            world.prediction_horizon,a.path))return false;
                    }
                }
                auto& path=retained->planner.path;
                path.previous.path=published[i];
                path.rebuild=ai_strategy_rebuild_path(drag_?AiStrategyKind::drag:AiStrategyKind::ordinary,false);
                path.roads=retained->chain.cells.data();path.road_count=retained->chain.count;
                path.target=nullptr;
                path.extension.actor_position=position;
                path.extension.actor_velocity=car.owner_motion.velocity;
                path.extension.actor_forward=car.owner_motion.axes[0];
                path.extension.absolute_speed=car.owner_speeds.magnitude;
                path.signed_speed=car.owner_speeds.forward;
                path.policy.absolute_speed=car.owner_speeds.magnitude;
                path.tick=std::uint32_t(clock);
                path.extension.raw_road_available=true;
                path.category_available=ai_road_category_available(lines,context.road,category);
                auto& actor=retained->world.actors[i];
                actor.position=position;actor.velocity=path.extension.actor_velocity;
                actor.forward=path.extension.actor_forward;actor.heading=car.owner_motion.heading;
                actor.signed_speed=car.owner_speeds.forward;actor.absolute_speed=car.owner_speeds.magnitude;
                retained->world.road_selected=true;retained->world.tick=std::uint32_t(clock);
                auto& fitness=retained->planner.fitness;
                fitness.position=position;fitness.velocity=car.owner_motion.velocity;
                fitness.signed_speed=car.owner_speeds.forward;fitness.absolute_speed=car.owner_speeds.magnitude;
                fitness.tick=std::uint32_t(clock);
                for(unsigned j=0;j<retained->planner.target_count;++j) {
                    const auto id=retained->planner.target_ids[j];
                    if(!id||id>world.count)return false;
                    const auto& other=world.actors[id-1];
                    auto& target=retained->planner.targets[j];
                    target.self.position=position;target.self.velocity=actor.velocity;
                    target.target.position=other.position;target.target.velocity=other.velocity;
                    target.target_path=other.path;
                    if(!ai_path_cursor(target.target_path,other.signed_speed,other.position,other.velocity,
                        std::uint32_t(clock),16,0,0))return false;
                    target.target_cursor=target.target_path.cursor;
                }
            }
            if(!actions_[i].reselect_category(probe,category))return false;
        }
        context.category=category;lanes[i].category=category;return true;
    }
    static bool resolve_reset(void* opaque,unsigned i,const VehicleState& car,
                              const RaceProgress& progress,std::int32_t clock,VehicleRoadResetPoint& out) {
        auto& self=*static_cast<State*>(opaque);auto& context=self.contexts[i];
        //44ABC0/44AC10 lazily44C250 only when the retained road is absent.
        if(!context.selected) {
            AiRoadSelectionInput selection;
            selection.position={float(car.position.x),float(car.position.y),float(car.position.z)};
            selection.progress=self.direction_?self.route_length_-progress.coordinate.distance:progress.coordinate.distance;
            selection.maximum_distance=999999;selection.allow_outside_width=true;
            selection.require_enabled_lane=self.actions_[i].road_requires_lane(self.drag_);
            for(auto& slot:self.policies[i].cache)slot&=~1U;
            if(!ai_road_select(self.lines,selection,context.selected,context.road))
                throw std::runtime_error("rival reset road selection refused");
            if(!context.selected)return false; //427F70 does not use human nearest-node fallback.
            if(!self.reset_category(i,car,clock))throw std::runtime_error("rival reset category refused");
            self.policies[i].marker=-1;context.nearest=-1;
        }
        const auto* route=self.lines.find(context.road.route);
        if(!route||context.road.point>=route->points.size())throw std::runtime_error("rival reset road invalid");
        const auto& point=route->points[context.road.point];
        const float sign=self.direction_?-1.F:1.F;
        const auto* raw_forward=self.direction_?point.backward:point.forward;
        float lateral=0;
        //427FB0 only lane-special worlds use442590. Ordinary rivals reset
        //to raw road centre, independently of their performance category.
        if(self.drag_) {
            const int category=context.category;
            if(category>=0&&category<5)lateral=point.driving_offset[unsigned(category)];
            else if(category>=11&&category<=16)lateral=point.lane_offset[unsigned(category-11)];
            //442590 projects the reverse lane into the raw forward basis;
            //on a bend the two basis vectors are not exact negatives.
            if(self.direction_)lateral*=point.forward[0]*point.backward[0]+point.forward[1]*point.backward[1];
        }
        out.position={point.position[0]+raw_forward[1]*lateral,
                      point.position[1]-raw_forward[0]*lateral,
                      point.height+sign*point.unknown_2c*lateral};
        out.forward={raw_forward[0]*sign,raw_forward[1]*sign};return true;
    }
    static void publish_reset(void* opaque,unsigned i,const VehicleState& car,const RaceProgress&,std::int32_t clock) {
        auto& self=*static_cast<State*>(opaque);
        //42802F/44AB50 recalculates category with the current action and
        //retained neighbors BEFORE44AD00 clears compact derived storage.
        if(!self.reset_category(i,car,clock))throw std::runtime_error("rival placed category refused");
        self.contexts[i].chain={};self.contexts[i].nearest=-1;
        for(auto& slot:self.policies[i].cache)slot&=~1U;
        self.no_road_stop_[i]=false;self.road_placement_published_[i]=true;
    }
public:
    VehicleRoadResetSource human_reset_source() {
        return human_placement_.bind(lines,contexts[3],direction_,drag_);
    }
    bool rail_snapshot(unsigned i,IntroRailSnapshot& out)const {
        if(i>=rival_count_)return false;
        out={rail_[i].binding,rail_[i].status,actions_[i].current().kind,rail_[i].reads};return true;
    }
    std::uint32_t* world_random()noexcept{return &rng;}
    void set_recovery_trace(bool value) {trace_recovery=value;}
    unsigned evaluations=0,pairs=0,side_choices=0,fallbacks=0;
    std::string difficulty_line() const {
        std::ostringstream out;out<<std::setprecision(9)<<"AI_DIFFICULTY frames="<<frames<<" updates="<<catchup_updates_
            <<" traffic_selector="<<traffic_selector_<<" reference_weight="<<catchup_weight_<<" human_history="<<human_history_.average<<" history_samples="<<human_history_.count;
        for(unsigned i=0;i<rival_count_;++i)out<<" rival"<<i<<"_context="<<selected_context[i]<<" category="<<rival_grades_[i]<<" action="<<actions_[i].current().kind<<" scale="<<catchup_[i].speed_scale
            <<" min="<<catchup_low_[i]<<" max="<<catchup_high_[i]<<" physical="<<catchup_[i].physical_scale
            <<" full="<<full_updates_[i]<<" partial="<<partial_updates_[i]<<" retained="<<retained_updates_[i];
        return out.str();
    }
    std::array<float,3> minimum_speed{{1e9F,1e9F,1e9F}},maximum_speed{};
    bool load(const std::filesystem::path& root,const std::array<int,3>& selected,
              const std::array<const VehicleHull*,4>& hulls,bool retail_speed,unsigned track_number,int direction,bool drag,float catchup_weight,int laps,bool point_to_point,unsigned traffic_selector,bool catchup_enabled,int decision_start) {
        if((direction!=0 && direction!=1)||traffic_selector>3)return false;
        catchup_enabled_=catchup_enabled;road_decision_start_=decision_start;
        track_number_=track_number;traffic_selector_=traffic_selector;direction_=direction;retail_speed_=retail_speed;drag_=drag;catchup_weight_=catchup_weight;
        if(!std::isfinite(catchup_weight_))return false;
        std::array<unsigned char,0x82c> configuration{};
        if(retail_speed_) {
            std::ifstream file(root/"Global/GLOBALB.BUN",std::ios::binary);
            if(!file)return false;
            bool found=false;unsigned char header[8];
            while(file.read(reinterpret_cast<char*>(header),8)) {
                const auto tag=u32(header),size=u32(header+4);
                if(tag==0x34b00) {
                    if(found||size!=configuration.size()||!file.read(reinterpret_cast<char*>(configuration.data()),size))return false;
                    found=true;
                }else file.seekg(size,std::ios::cur);
                if(!file)return false;
            }
            if(!found)return false;
        }
        if(!RaceControllerRoads::load(root/"Tracks"/track_bundle_file_name(static_cast<std::int16_t>(track_number)),direction_))return false;
        for(unsigned i=0;i<4;++i) {
            if(i<3&&!hulls[i])continue;
            if(i<3){if(i!=rival_count_)return false;++rival_count_;}
            if(!hulls[i]||hulls[i]->points.empty())return false;
            bounds_min[i]=bounds_max[i]=hulls[i]->points.front();
            for(const auto& point:hulls[i]->points)for(unsigned k=0;k<3;++k) {
                bounds_min[i][k]=std::min(bounds_min[i][k],point[k]);
                bounds_max[i][k]=std::max(bounds_max[i][k],point[k]);
            }
            if(i<3) {
                selected_context[i]=selected[i];
                if(retail_speed_&&!ai_speed_configuration(configuration.data(),configuration.size(),selected[i],speed_config[i]))return false;
            }
        }
        for(unsigned i=0;i<rival_count_;++i)for(unsigned rank=0;rank<4;++rank)
            if(!ai_catchup_tuning(configuration.data(),configuration.size(),selected[i],laps,point_to_point,traffic_selector_,rank,catchup_tuning_[i][rank]))return false;
        return true;
    }
    bool camera_road(const AiRoadContextInput& input,const AiRoadPolicyInput& policy,AiRoadContext& context)const {
        // 42C4B0 builds a road span at the current body pose after physics.
        // The driver context was prepared before physics and is not this span.
        auto decisions=policies[3];auto random=rng;
        AiRoadContextResult result;
        return ai_road_update_context(lines,events,reverse,input,policy,decisions,random,context,result);
    }
    bool human_road_cursor(AiRoadCursor& out)const noexcept {
        if(!contexts[3].selected)return false;
        out=contexts[3].road;
        return true;
    }
    const AiRoadContext* human_road_context()const noexcept {
        return !drag_&&!human_finish_controller_?&contexts[3]:nullptr;
    }
    DragLaneEvents held_lane_input(int held)const {
        // The scalar diagnostic API supplies a held state, without device edges.
        if(!held&&lanes[3].mode==2)return {};
        return drag_lane_command(held);
    }
    bool drag_human_snapshot(IntroDragSnapshot& out)const {
        if(!human_drag_controller_||!contexts[3].selected)return false;
        out.lane=lanes[3];out.road=contexts[3];out.horizons=human_drag_horizons_;
        out.action=human_drag_path_;return true;
    }
    bool prepare_frame(const RaceSession& race) {
        const auto tick=static_cast<std::uint32_t>(race.timing().now_ticks);
        if(prepared_tick_==tick)return true;
        if(!human_ready_) {
            float rating=0,unused=0;
            if(!ai_setup_performance(race.spec().handling,rating,unused))return false;
            human_grade_=race_performance_category(rating);contexts[3].category=int(human_grade_);
            //450210 reads each ride's own424, independently of difficulty735.
            //Both authored lane and speed columns use this category.
            for(unsigned i=0;i<rival_count_;++i) {
                if(!ai_setup_performance(race.rival(i).spec().handling,rating,unused))return false;
                rival_grades_[i]=race_performance_category(rating);
                contexts[i].category=int(rival_grades_[i]);
            }
            human_ready_=true;
        }
        const float dt=race.next_world_frame_seconds();
        for(unsigned i=0;i<rival_count_;++i) {
            const float progress=race.competitive_progress(i+1);
            if(recovery_progress_ready_&&!ai_recovery_progress_rate(progress,recovery_progress_[i],
                recovery_previous_dt_,recovery_rate_[i]))return false;
            recovery_progress_[i]=progress;
            stalled_reset_[i]=false;
            const auto& action=actions_[i].current();
            if(race.timing().stage!=RaceStage::racing||!action.handle||action.kind==9||
                race.timing().racers[i+1].status!=RacerStatus::not_finished)continue;
            auto& history=recovery_history_[i];
            const auto previous_sample=history.cursor;
            if(!ai_recovery_history_step(dt,recovery_rate_[i],race.course().route.spline.path_length,history))return false;
            // 44B40C checks the reset only after writing a fresh sample.
            if(history.cursor!=previous_sample&&history.count==5&&history.average<.2F&&!race.actor_recovering(i+1)) {
                const auto& rival=race.rival(i).car().position;
                const auto& human=race.car().position;
                const float x=float(rival.x)-float(human.x),y=float(rival.y)-float(human.y),z=float(rival.z)-float(human.z);
                stalled_reset_[i]=std::sqrt((x*x+y*y)+z*z)>=50.F;
            }
        }
        recovery_progress_ready_=true;recovery_previous_dt_=dt;
        prepared_tick_=tick;
        return true;
    }
    bool sample_human_history(const RaceSession& race,float dt) {
        update_human_controller(race);
        bool found=false;float authored_speed=0;bool enabled=false;
        const int decrement=static_cast<int>(dt*4000.F+.5F);
        if(human_history_.timer<decrement) {
            AiRoadCursor point;
            // PC 4307BA/4307EA read RealController+48/+4C. At a junction
            // another nearby road can have a different speed for the same car.
            found=human_road_cursor(point);
            if(found) {
                const auto* road=lines.find(point.route);
                if(!road||point.point>=road->points.size())return false;
                // PC 43080A/43081E and Xbox 3F245/3F25B read the raw
                // header and speed byte, even when driving the course in reverse.
                authored_speed=route_raw_speed(road->points[point.point],int(human_grade_),road->category_columns_reversed);
                enabled=road->category_enabled[human_grade_+(road->category_columns_reversed?5U:0U)];
            }
        }
        const auto speed=race.car().owner_speeds.magnitude;
        return ai_catchup_history_step(dt,speed,authored_speed,enabled,found,human_history_);
    }
    bool human_road_inputs(const RaceSession& race,AiRoadContextInput& input,AiRoadPolicyInput& policy)const {
        return race_human_road_inputs(race,direction_,int(human_grade_),
            .5F*(bounds_max[3][1]-bounds_min[3][1]),input,policy);
    }
    bool prepare_held_grid(const RaceSession& race) {
        if(!prepare_frame(race))return false;
        AiRoadContextInput input;AiRoadPolicyInput policy;
        AiRoadContextResult result;
        return human_road_inputs(race,input,policy)&&
            ai_road_update_context(lines,events,reverse,input,policy,policies[3],rng,contexts[3],result);
    }
    bool plan(const RaceSession& race,RaceRivalPlans& batch,const DragLaneEvents& lane_events,const RaceSession* obstacle_world,
              IntroAiWorldObserver observer,RaceSession* physical_world=nullptr) {
        const bool solo_finish=race.has_finish_driver()&&race.timing().outcome==RaceOutcome::finished;
        const auto opponents=race.human_rival()&&drag_?0U:race.rival_count();
        if((!rival_count_&&!drag_&&!solo_finish)||opponents!=rival_count_||!prepare_frame(race))return false;
        AiPathCollisionWorld world;world.count=4;world.tick=std::uint32_t(race.timing().now_ticks);
        world.retain_parameters={16,0,0};world.prediction_horizon=.75F;
        world.normal_scale=world.human_scale=world.slow_scale=1;world.slow_speed=2;
        std::array<AiNeighborActor,kAiPathWorldActors> actors;
        std::array<AiActionPathInput,4> path_inputs;
        std::array<AiRoadLocation,4> locations;
        std::array<bool,4> road_resets{};
        std::array<bool,4> road_ready{};
        const auto& timing=race.timing();
        update_human_controller(race);
        const bool human_drag=human_drag_controller_;
        route_length_=race.course().route.spline.path_length;
        //A cold463F20 mover may republish Driver+10 after the controllers.
        //Read that live buffer before building this frame's neighbor cache.
        for(unsigned i=0;i<rival_count_;++i)if(race.rival_driver_path(i).count) {
            published[i].path=race.rival_driver_path(i);
            retained_plan_[i].path=published[i].path;
        }
        for(unsigned i=0;i<rival_count_;++i)batch.cars[i].road_reset={this,i,resolve_reset,publish_reset};
        const float seconds=timing.race_start_valid?float(timing.now_ticks-timing.race_start_ticks)*.00025F:-1.F;
        for(unsigned i=0;i<4;++i) {
            if(i<3&&i>=rival_count_){actors[i].enabled=false;continue;}
            const auto& session=i==3?race:race.rival(i);const auto& s=session.car();const auto& q=s.orientation;
            auto& a=world.actors[i];a.id=i+1;a.role=i==3?1:2;
            a.selector=session.physical_selector();
            if(i<3)a.action=actions_[i].current().handle?actions_[i].current().kind:drag_?8:7;
            a.position={float(s.position.x),float(s.position.y),float(s.position.z)};
            a.velocity={float(s.velocity.x),float(s.velocity.y),float(s.velocity.z)};
            //4576B0 reads published Actor+80/+90/+3D0, not a new quaternion
            //projection or an independently reconstructed 60Hz acceleration.
            a.forward=s.rigid_body_ready?s.owner_motion.axes[0]:AiDriverPoint{{float(1-2*(q.y*q.y+q.z*q.z)),float(2*(q.x*q.y+q.w*q.z)),float(2*(q.x*q.z-q.w*q.y))}};
            a.heading=s.rigid_body_ready?s.owner_motion.heading:track_angle(a.forward[0],a.forward[1]);
            a.absolute_speed=s.owner_speeds.magnitude;a.signed_speed=s.owner_speeds.forward;
            a.acceleration=s.owner_motion.acceleration;
            a.bound_min=bounds_min[i];a.bound_max=bounds_max[i];
            auto& n=actors[i];n.id=a.id;n.position=a.position;n.velocity=a.velocity;n.forward=a.forward;
            //57A300 excludes permanent ghost actors from the live neighbor
            //registry. Keep its own stop path, but do not avoid a retired car.
            n.enabled=!race.timing().racers[i==3?0:i+1].permanent_ghost;
            n.progress=session.progress().coordinate.distance;
            n.bounds_min={a.bound_min[0],a.bound_min[1]};n.bounds_max={a.bound_max[0],a.bound_max[1]};
            a.path=published[i];
            //57A530 publishes before rival controllers: ordinary human owner1
            //uses fresh body motion, not its road-following Driver path. Keep
            //owner2 drag and the owner3 finish controller on their own paths.
            if(i==3&&!drag_&&timing.outcome==RaceOutcome::running) {
                const auto& forward=s.rigid_body_ready?s.rigid_body.axes[0]:a.forward;
                if(!ai_human_world_prediction(a.position,a.velocity,forward,s.owner_speeds.magnitude,a.path))return false;
            }
            if(!ai_path_cursor(a.path,a.signed_speed,a.position,a.velocity,world.tick,16,0,0))return false;
        }
        for(unsigned i=0;i<4;++i) {
            if(i<3&&i>=rival_count_)continue;
            rail_[i].world=obstacle_world?obstacle_world:&race;
            rail_[i].driver=i==3?&race:&race.rival(i);
            rail_[i].road=&contexts[i];
        }
        const auto road_time_held=[&](unsigned actor) {
            const auto tick=std::uint32_t(timing.now_ticks);
            const auto start=timing.race_start_valid?std::uint32_t(timing.race_start_ticks):tick;
            const int id=actor==3?1:race.rival_actor_id(actor);
            return ai_recovery_race_hold(tick,start,id,int(track_number_),drag_);
        };
        const auto collect_neighbors=[&](unsigned i,float horizon,const AiNeighborActor* registry,
                                         std::size_t count,AiNeighborhood& neighbors) {
            const auto& a=world.actors[i];
            AiNeighborInput ni;
            ni.self_id=a.id;ni.position=a.position;ni.velocity=a.velocity;ni.forward=a.forward;
            ni.acceleration=a.acceleration;ni.heading=a.heading;ni.progress=actors[i].progress;
            ni.horizon=horizon;ni.track_length=race.course().route.spline.path_length;
            ni.category=contexts[i].category;ni.ride_category=int(i==3?human_grade_:rival_grades_[i]);
            ni.circuit=!race.course().route.point_to_point;
            return ai_neighbors(contexts[i].chain,ni,registry,count,neighbors);
        };
        const auto set_path_origin=[](AiActionPathInput& path,int category,const AiNeighborEntry& self) {
            // 45C370 reads the owner's nearest cell; 57A8E0 reads that entry's lane offset.
            path.selected=self.cell;
            path.extension.clearance=self.half_extent[0];
            path.initial_offset=category<0?0.F:category<5?self.lateral:self.lane_lateral[unsigned(category-11)];
        };
        const auto prepare_context=[&](unsigned i) {
            auto& a=world.actors[i];auto& n=actors[i];
            const bool initial_rival=i<rival_count_&&!actions_[i].current().handle;
            const float raw_progress=direction_?race.course().route.spline.path_length-n.progress:n.progress;
            AiRoadContextInput input;input.track_number=int(track_number_);input.selection.position=a.position;input.selection.progress=raw_progress;
            // Geometry and enabled lanes are already direction-oriented.
            input.selection.direction=0;
            input.selection.role=i==3?1:2; // 44ADC0 selects the actor registration mask.
            // 44D05E calls 462A60. Drag keeps a valid longitudinal chain
            // while the car is still crossing to its newly requested lane.
            input.allow_wide=drag_;
            input.selection.require_enabled_lane=i<rival_count_?
                actions_[i].road_requires_lane(drag_):human_drag;
            input.selection.maximum_distance=999999;input.selection.allow_outside_width=true;
            input.body_width=a.bound_max[1]-a.bound_min[1];input.back_margin=24;
            input.controller_kind=i==3?(human_finish_controller_?3:human_drag?2:1):3;
            //5A5730 compact slot0 uses RideInfo424, independently of the
            //selected11..16 lane. The six other slots carry lane bounds.
            input.ride_category=int(i==3?human_grade_:rival_grades_[i]);
            if(i<rival_count_)input.category_probe=initial_rival?
                (drag_?AiRoadCategoryProbe::nearest_lane:AiRoadCategoryProbe::ride):
                actions_[i].road_category_probe(drag_);
            else if(human_drag)input.category_probe=AiRoadCategoryProbe::nearest_lane;
            else if(i==3&&human_finish_controller_)input.category_probe=AiRoadCategoryProbe::ride;
            input.initial_horizon=input.retained_horizon=60;
            if(i<3||human_drag||human_finish_controller_) {
                AiRoadHorizons horizons;
                if(!ai_road_horizons(a.absolute_speed,2.F,3.F,horizons))return false;
                input.initial_horizon=horizons.initial;input.retained_horizon=horizons.retained;
                if(i==3)human_drag_horizons_=horizons;
            }
            AiRoadPolicyInput policy;policy.direction=direction_;policy.role=i==3?1:2;
            // 4628C2 reads signed TrackInfo+B8 in both modes. 435CA0
            // bypasses the sentinel's ordinary opening hold in drag.
            policy.decision_start=road_decision_start_;
            policy.race_time_hold=road_time_held(i);
            // 462932 reads RaceStatus+14 before the next controller tick.
            policy.race_seconds=float(timing.race_ticks)*.00025F;
            policy.probabilities={0,0,1};
            policy.obstacle_context=&rail_[i];policy.obstacle_decision=rail_decide;
            if(retail_speed_&&i<3)policy.probabilities=speed_config[i].road_probabilities;
            AiRoadContextResult result;
            if(input.controller_kind==1&&!human_road_inputs(race,input,policy))return false;
            //458CC0 before new context decisions; current retail6B753C=10.
            // Without expiry the eighth consumed junction exhausts the cache.
            if(input.controller_kind!=1&&!ai_road_expire(events,raw_progress,race.course().route.spline.path_length,!race.course().route.point_to_point,!direction_,10,policies[i]))return false;
            if(initial_rival) {
                const auto start_road=race.rival_start_road(i);
                if(start_road>=0) {
                    const auto* route=lines.find(start_road);
                    if(!route||route->points.empty())return false;
                    // 435D30 asks 442690 for the closest point on the authored
                    // road with neither heading nor traffic permission tests.
                    const auto distance=[&](const RoutePoint& p) {
                        const float x=a.position[0]-p.position[0],y=a.position[1]-p.position[1];
                        return x*x+y*y;
                    };
                    const auto point=std::min_element(route->points.begin(),route->points.end(),
                        [&](const RoutePoint& x,const RoutePoint& y){return distance(x)<distance(y);});
                    contexts[i].road={start_road,std::uint16_t(point-route->points.begin())};
                    contexts[i].selected=true;
                }
            }
            bool human_drag_rebuild=!frames;
            bool human_bootstrap=false;
            if(human_drag&&i==3) {
                auto& context=contexts[i];
                // The retail controller is initialized before accepting input.
                // This adapter creates its first road lazily on the first plan.
                if(!context.selected||!context.chain.count) {
                    if(!ai_road_update_context(lines,events,reverse,input,policy,policies[i],rng,context,result)||!context.selected)return false;
                    const auto* road=lines.find(context.road.route);if(!road)return false;
                    const int initial=ai_road_nearest_lane(*road,context.road.point,a.position);
                    if(initial<0)return false;
                    lanes[i].category=context.category=initial;
                    human_bootstrap=human_drag_rebuild=true;
                }
                const auto prior_lane=lanes[i];
                //4605E0/45D800 select on the RETAINED road, then45D908 calls
                //462430/44CF30. Do not reapply manual selection after common
                //admission: that would undo its unavailable-lane escape.
                bool input_rebuild=false;
                if(!drag_lane_step(lines,context.road,a.position,context.chain,
                    context.flags.enabled,lane_events,race.travelled_distance(),lanes[i],
                    {int(track_number_),direction_,n.progress,2},&input_rebuild))return false;
                human_drag_rebuild=human_drag_rebuild||input_rebuild||prior_lane.mode!=lanes[i].mode||
                    context.category!=lanes[i].category;
                context.category=lanes[i].category;
            }
            if(!ai_road_update_context(lines,events,reverse,input,policy,policies[i],rng,contexts[i],result)||
               !ai_road_context_ready(contexts[i],a.position,road_ready[i],locations[i])) {
                std::cerr<<"context refused actor "<<i<<" frame "<<frames<<" progress "<<n.progress
                    <<" road "<<contexts[i].road.route<<":"<<contexts[i].road.point<<" cache";
                for(auto slot:policies[i].cache)std::cerr<<' '<<std::hex<<slot<<std::dec;
                std::cerr<<'\n';return false;
            }
            human_drag_rebuild=human_drag_rebuild||result.reselected||result.reset_maneuver;
            // 44BAF0 saves/restores the descriptor across road reselection.
            // Only successful adjacent-lane admission at 44D337 clears it.
            road_resets[i]=human_bootstrap||result.reset_maneuver;
            if(human_drag&&i==3) {
                human_drag_rebuild=human_drag_rebuild||lanes[i].category!=contexts[i].category;
                lanes[i].category=contexts[i].category;
            }
            if(drag_&&i<3&&road_ready[i]) {
                // 45CFF0 commits a nearest lane only after path admission.
                // Do not preselect it before the rival action runs.
                lanes[i].category=contexts[i].category;
            }
            auto& p=path_inputs[i];p.roads=contexts[i].chain.cells.data();p.road_count=contexts[i].chain.count;
            p.selected=locations[i].cell;p.initial_offset=locations[i].lateral;p.signed_speed=a.signed_speed;
            p.policy.absolute_speed=a.absolute_speed;p.policy.race_seconds=seconds;
            p.policy.special_context=drag_;
            //45C59F reads actor24 (drag controller2), NOT physics selector28
            //(selector1). Conflating them selects zero lateral progress below
            //60mph instead of the original drag5..1 per-sample curve.
            p.policy.physics_selector=input.controller_kind;
            p.extension.category=contexts[i].category;p.extension.actor_position=a.position;p.extension.actor_velocity=a.velocity;
            p.extension.actor_forward=a.forward;p.extension.absolute_speed=a.absolute_speed;
            p.extension.clearance=(a.bound_max[1]-a.bound_min[1])*.5F;p.extension.margin=1;
            p.tick=world.tick;p.retain_parameters=world.retain_parameters;
            p.previous.path=published[i];
            p.rebuild=i==3||ai_strategy_rebuild_path(drag_?AiStrategyKind::drag:AiStrategyKind::ordinary,
                result.reselected||!published[i].path.count);
            p.category_available=contexts[i].selected&&ai_road_category_available(lines,contexts[i].road,contexts[i].category);
            p.extension.raw_road_available=contexts[i].selected;
            if(human_drag&&i==3) {
                // 45AF0F retains Driver+10, after 45FAF0 resampled it in place.
                p.rebuild=human_drag_rebuild||!published[i].path.count;
                if(road_ready[i]) {
                    AiNeighborhood owner;
                    if(!collect_neighbors(i,human_drag_horizons_.retained,&n,1,owner)||owner.self_index<0)return false;
                    set_path_origin(p,contexts[i].category,owner.entries[unsigned(owner.self_index)]);
                }
            }
            // 424F60 starts with an empty rival Driver path. The first
            // publication belongs to44C56E, after strategy selection/update.
            if(i==3&&road_ready[i]) {
                AiManeuverResult seed;
                if(!ai_action_plan_path({},p,seed))return false;
                if(human_drag&&i==3) {
                    // Keep the raw action for the observer; steering and next-frame
                    // retention use the published Driver path.
                    human_drag_path_=seed.path;
                    if(!ai_path_publish(seed.path))return false;
                }
                published[i]=seed.path;
            }
            a.path=published[i];
            // Refresh target path cursor against this same physical snapshot.
            if(!ai_path_cursor(a.path,a.signed_speed,a.position,a.velocity,world.tick,16,0,0))return false;
            return true;
        };
        if(race.traffic()) {
            const auto& traffic=race.traffic()->actors();
            if(4+traffic.size()>world.actors.size()){std::cerr<<"traffic exceeds AI snapshot capacity\n";return false;}
            world.count=4+traffic.size();
            for(unsigned i=0;i<traffic.size();++i) {
                const auto& t=traffic[i];const auto& s=t.car;const auto& q=s.orientation;
                auto& a=world.actors[4+i];auto& n=actors[4+i];a.id=n.id=5+i;n.enabled=t.active;
                a.role=3;a.selector=4;
                a.action=t.action_owner.current.kind;a.maneuver=t.maneuver;
                // World traffic maneuver IDs use the player-first registry.
                if(a.maneuver.target>=1&&a.maneuver.target<=4)
                    a.maneuver.target=a.maneuver.target==1?4:a.maneuver.target-1;
                a.position={float(s.position.x),float(s.position.y),float(s.position.z)};
                a.velocity={float(s.velocity.x),float(s.velocity.y),float(s.velocity.z)};
                a.forward=s.rigid_body_ready?s.rigid_body.axes[0]:AiDriverPoint{{float(1-2*(q.y*q.y+q.z*q.z)),float(2*(q.x*q.y+q.w*q.z)),float(2*(q.x*q.z-q.w*q.y))}};
                a.heading=track_angle(a.forward[0],a.forward[1]);
                a.absolute_speed=s.owner_speeds.magnitude;
                a.signed_speed=s.owner_speeds.forward;
                a.bound_min={float(t.box.low.x),float(t.box.low.y),float(t.box.low.z)};
                a.bound_max={float(t.box.high.x),float(t.box.high.y),float(t.box.high.z)};
                if(t.active&&!race.traffic()->world_prediction(i,a,world.tick,world.prediction_horizon,a.path))return false;
                a.traffic_prediction_ready=t.active;
                n.position=a.position;n.velocity=a.velocity;n.forward=a.forward;
                // Neighbor queries use race-direction spline coordinates;
                // traffic road records retain authored forward distances.
                n.progress=direction_?race.course().route.spline.path_length-t.progress:t.progress;
                n.bounds_min={a.bound_min[0],a.bound_min[1]};n.bounds_max={a.bound_max[0],a.bound_max[1]};
            }
        }
        std::array<AiPathPlannerInput,3> inputs;
        std::array<AiNeighborhood,3> neighborhoods;
        std::array<std::array<unsigned,16>,3> eligible{};std::array<unsigned,3> counts{};
        const auto prepare_input=[&](unsigned i) {
            const auto& a=world.actors[i];auto& in=inputs[i];in.path=path_inputs[i];
            in.path.previous.path=published[i];
            in.choice.current=actions_[i].maneuver();
            in.choice.current_available=in.path.category_available;
            //7006EC is the maneuver horizon2, not projection6B7538=.75.
            in.choice.horizon=2.F;in.side_score_scale=1.2000000476837158F;in.fallback_margin=1;
            in.fitness={a.position,a.velocity,a.signed_speed,a.absolute_speed,world.tick,{16,0,0},.4F,.5F,30,255};
            AiRoadHorizons horizons;if(!ai_road_horizons(a.absolute_speed,2.F,3.F,horizons))return false;
            auto& neighbors=neighborhoods[i];
            if(!collect_neighbors(i,horizons.retained,actors.data(),world.count,neighbors))return false;
            if(!contexts[i].chain.count)return neighbors.count==0&&neighbors.self_index==-1;
            if(neighbors.self_index<0)return false;
            const auto& self=neighbors.entries[unsigned(neighbors.self_index)];
            set_path_origin(in.path,contexts[i].category,self);
            for(unsigned j=0;j<neighbors.count;++j) {
                const auto& n=neighbors.entries[j];if(n.id==a.id)continue;
                const unsigned other=n.id-1;if(other>=world.count)return false;
                bool admitted=false;unsigned sides=0;
                if(!ai_path_neighbor_policy(contexts[i].chain,neighbors,j,contexts[i].category,{other==3?-.5F:0.F,5,1,2,50,5,.11999999731779099F},admitted,sides))return false;
                const auto& b=world.actors[other];
                in.choice.neighbors[in.choice.count++]={n.id,admitted,sides,b.velocity[1]*a.velocity[1]+b.velocity[0]*a.velocity[0]};
                if(admitted)eligible[i][counts[i]++]=other;
                if(in.target_count>=in.targets.size())return false;
                const unsigned index=in.target_count++;auto& m=in.targets[index];
                in.target_ids[index]=n.id;
                if(!ai_path_maneuver_vehicle(a,self,contexts[i].category,m.self)||
                   !ai_path_maneuver_vehicle(b,n,contexts[i].category,m.target))return false;
                m.policy={4,5,5,2,1.5F,5,2,.707099974155426F};
                m.target_path=b.path;m.target_cursor=b.path.cursor;
            }
            //45AD30: side descriptors require their target in the CURRENT
            // neighborhood. Road-category availability applies only to kind1.
            if(in.choice.current.kind==2||in.choice.current.kind==3) {
                in.choice.current_available=false;
                for(unsigned j=0;j<in.target_count;++j)
                    if(in.target_ids[j]==in.choice.current.target)in.choice.current_available=true;
            }
            return true;
        };
        {
            batch.step=race.timing().step;batch.count=rival_count_;
            batch.drag_steering=drag_;batch.gearbox_world_random=&rng;
            // 420B80/57A530 snapshot every neighbor path before controllers.
            // Live action kinds change in actor order, but45FAF0 only writes
            // Driver. Other actors see that new path on the next world epoch.
            for(unsigned i=0;i<rival_count_;++i) {
                const auto resets=race.rival(i).placement_generation();
                if(resets!=observed_resets_[i]) {
                    // 427E93/428037 dispatch 44AD00 only after placement,
                    // not when a reset is merely requested or a lane changes.
                    observed_resets_[i]=resets;no_road_stop_[i]=false;
                    if(!road_placement_published_[i])contexts[i].selected=false;
                    road_placement_published_[i]=false;contexts[i].chain={};
                    for(auto& slot:policies[i].cache)slot&=~1U;
                }
                if(drag_) {
                    if(drag_launch[i]==0.F) {
                        // 44B1FF..44B238 draws on the first controller call,
                        // after the world has placed the traffic grid.
                        const auto sample=rng%0x7fffffffU;
                        const auto x=rng^0x1d872b41U,y=(x>>5)^x;rng=(y<<27)^y^x;
                        const auto& cfg=speed_config[i];
                        drag_launch[i]=((float(sample)*4.656612873077393e-10F)*
                            (cfg.drag_launch_max-cfg.drag_launch_min)+cfg.drag_launch_min)+.001F;
                    }
                    const float elapsed=timing.go_valid?float(timing.now_ticks-timing.go_ticks)*.00025F:-1.F;
                    const float remaining=timing.stage==RaceStage::countdown?
                        race.timing_config().countdown_step_seconds*3.F-
                            float(timing.now_ticks-timing.countdown_start_ticks)*.00025F:1.F;
                    const bool start_hold=drag_launch[i]>=0.F&&elapsed<drag_launch[i];
                    const bool start_rev=drag_launch[i]<0.F&&race_car_held(timing)&&remaining< -drag_launch[i];
                    if(start_hold||start_rev||race_car_held(timing)) {
                        // 44B27E/44B2E8 set speed demand and heading. Even
                        // outside those windows 44B3F0 gates full action
                        // selection before GO in single-player drag.
                        auto& plan=batch.cars[i];
                        plan.desired_speed=start_rev?100.F:0.F;
                        plan.enabled=start_rev;
                        plan.driver_category=int(rival_grades_[i]);
                        plan.route_distance=race.rival(i).travelled_distance();
                        continue;
                    }
                }
                if(physical_world)physical_world->begin_rival_controller(i,&rng,race.next_world_frame_seconds());
                world.actors[i].selector=race.rival(i).physical_selector();
                const auto finish_controller=[&](RaceRivalPlan& p) {
                    p.road_reset={this,i,resolve_reset,publish_reset};
                    if(physical_world)physical_world->end_rival_controller(i,p);
                    //463B30 has updated the same live Driver road. Keep it
                    //for retained frames and the next neighbor-path epoch.
                    published[i].path=p.path;retained_plan_[i]=p;
                    world.actors[i].selector=race.rival(i).physical_selector();
                };
                bool full=false;
                // 44B53F runs before the cadence gate, including retained-plan frames.
                policies[i].advance_speed_override(race.next_world_frame_seconds());
                if(!ai_rival_full_update(std::uint32_t(race.timing().step),world.tick,
                    controller_tick_[i],i,rival_count_,actions_[i].current().handle!=0,full))return false;
                const bool newly_finished=race.timing().racers[i+1].status!=RacerStatus::not_finished&&actions_[i].current().kind!=17;
                full=full||newly_finished; // race owner installs finish action17
                const bool blocking=actions_[i].current().handle&&actions_[i].current().kind==5;
                const auto& retained_maneuver=actions_[i].maneuver();
                const bool human_side=(retained_maneuver.kind==2||retained_maneuver.kind==3)&&retained_maneuver.target==4;
                // 44B754 skips blocking and human-side refreshes for path
                // physics (actor+28 == 4). A full update can still run.
                const bool retain=!full&&(race.rival(i).physical_selector()==4||(!blocking&&!human_side));
                if(retain) {
                    auto& p=batch.cars[i];p=retained_plan_[i];p.path=published[i].path;
                    p.recovery_cleanup=false;
                    p.finish_driver_cleanup=false;
                    p.physics_full_update=false;
                    p.nitrous.evaluate=false;
                    p.nitrous.published_action=0;
                    p.nitrous.tuning=speed_config[i].nitrous;
                    p.nitrous.stop_check=AiStopCheck::physical;
                    p.reset_car=stalled_reset_[i];
                    // 45FAC8 reads current actor3B8 even on retained-plan frames.
                    p.route_distance=race.rival(i).travelled_distance();
                    finish_controller(p);
                    ++retained_updates_[i];continue;
                }
                if(full){controller_tick_[i]=world.tick;++full_updates_[i];}
                else ++partial_updates_[i];
                const auto stop_without_path_publication=[&] {
                    auto& p=batch.cars[i];p=retained_plan_[i];p.path=published[i].path;
                    p.desired_speed=0;p.enabled=true;p.speed_duration=0;
                    p.driver_category=int(rival_grades_[i]);
                    p.route_distance=race.rival(i).travelled_distance();
                    p.recovery_cleanup=false;p.reset_car=stalled_reset_[i];
                    // Stop branches bypass 44B060's physical-selector switch.
                    p.physics_full_update=false;p.nitrous.evaluate=false;p.nitrous.stop_check=AiStopCheck::none;
                    p.nitrous.published_action=0;
                    retained_plan_[i]=p;finish_controller(p);
                };
                // 44B679 checks the latched stop before a full road refresh.
                // Partial blocking/human-side updates deliberately bypass it.
                if(full&&no_road_stop_[i]){stop_without_path_publication();continue;}
                if(!prepare_context(i))return false;
                if(road_resets[i])actions_[i].reset_road_maneuver();
                if(full&&!actions_[i].initialize(world.tick,drag_))return false;
                if(full&&!road_ready[i]) {
                    // 44C9C0 leaves Driver's last path intact. 45E970 derives
                    // the steering target from it on the following driver step.
                    no_road_stop_[i]=true;stop_without_path_publication();continue;
                }
                if(!prepare_input(i))return false;
                auto view=world;view.self=i;view.eligible=eligible[i];view.eligible_count=counts[i];view.pair_queries=0;
                const auto& actor=view.actors[i];auto& context=contexts[i];
                view.road_selected=context.selected;
                const auto* route=lines.find(context.road.route);
                if(context.selected&&(!route||context.road.point>=route->points.size()))return false;
                if(!context.selected)route=nullptr;
                auto& stored=recovery[i];
                const auto nitrous_road=[&](AiRivalNitrousRoad& result) {
                    const auto self=neighborhoods[i].self_index;
                    const unsigned first=self>=0?neighborhoods[i].entries[unsigned(self)].cell:context.chain.count;
                    return ai_rival_nitrous_road(route,context.road.point,context.category,context.chain,first,result);
                };
                AiRivalNitrousRoad nos_before_action;if(!nitrous_road(nos_before_action))return false;
                AiRecoveryInput recover;recover.tick=std::uint32_t(race.timing().now_ticks);
                recover.race_time_hold=road_time_held(i);
                recover.selected_road=context.selected;
                recover.road=route?&route->points[context.road.point]:nullptr;
                recover.supported=race.rival(i).car().published_support>=3;
                recover.physics_selector=int(race.rival(i).physical_selector());
                recover.minimum_x=actor.bound_min[1];recover.maximum_x=actor.bound_max[1];
                recover.motion.position={actor.position[0],actor.position[1]};
                recover.motion.prediction_vector={actor.velocity[0],actor.velocity[1]};
                recover.motion.body_direction={actor.forward[0],actor.forward[1]};
                recover.motion.heading=actor.heading;recover.motion.signed_speed=actor.signed_speed;
                recover.motion.absolute_speed=actor.absolute_speed;
                const auto& target=race.rival_driver(i).target.point;recover.motion.target={target[0],target[1]};
                stored.contacts.clear();stored.strategy_contacts.clear();
                struct ReadRecovery {
                    const AiRecoveryInput& input;const AiDriverPoint& velocity;
                    std::vector<AiRecoveryContact>& contacts;AiRecoveryContactBasis basis;bool okay=true;
                } read{recover,actor.velocity,stored.contacts,{},true};
                race.visit_actor_contacts(i+1,&read,[](void* data,const ContactRecord& record) {
                    auto& r=*static_cast<ReadRecovery*>(data);AiRecoveryContact contact;
                    contact.created_tick=record.creation_tick;
                    if(!ai_recovery_contact_local({record.point[0],record.point[1]},r.input.motion.position,
                        r.velocity,r.input.motion.signed_speed,r.input.motion.heading,r.basis,contact.local))r.okay=false;
                    else r.contacts.push_back(contact);
                });
                if(!read.okay)return false;
                race.visit_actor_pairs(i+1,&stored.strategy_contacts,[](void* data,unsigned a,unsigned b,const ContactRecord& record) {
                    auto& pairs=*static_cast<std::vector<AiStrategyContact>*>(data);
                    const auto id=[](unsigned actor){return actor==0?4U:actor<=3?actor:actor+1;};
                    pairs.push_back({record.magnitude_sum,0,0,id(a),id(b)});
                });
                recover.contacts=stored.contacts.data();recover.contact_count=stored.contacts.size();
                AiRivalActionInput frame;frame.tick=recover.tick;frame.random=&rng;
                frame.drag_strategy=drag_;frame.force_traffic_action=drag_;
                frame.wall_contact=race.driver_wall_contact(i+1).active;
                frame.nearest_lane=route?ai_road_nearest_lane(*route,context.road.point,actor.position):-1;
                if(neighborhoods[i].self_index>=0) {
                    const auto cell=neighborhoods[i].entries[unsigned(neighborhoods[i].self_index)].cell;
                    if(cell>=context.chain.count)return false;
                    const auto& sample=context.chain.cells[cell];
                    const auto* owner_route=lines.find(sample.point.route_index);
                    if(!owner_route)return false;
                    frame.nearest_owner_lane=ai_road_nearest_lane(*owner_route,sample.point_index,actor.position);
                }
                const float distance=race.rival(i).progress().coordinate.distance;
                frame.lane_flags=&context.flags;
                // 5A7790 reads Actor+814. 443C37 already reversed race distance.
                frame.lane_transition={int(track_number_),direction_,distance,3};
                frame.planner=&inputs[i];frame.world=&view;frame.neighbors=&neighborhoods[i];frame.road=&context.chain;
                frame.contacts=stored.strategy_contacts.data();frame.contact_count=stored.strategy_contacts.size();
                frame.recovery=&recover;
                frame.recovery_hold_seconds=ai_recovery_hold(recover.road,recover.motion.position,recovery_history_[i]);
                frame.recovery_ahead=route?&ai_recovery_lookahead(*route,context.road.point):nullptr;
                AiPathRoadPoint recovery_selected;
                if(route) {
                    recovery_selected.point=*recover.road;recovery_selected.point_index=context.road.point;
                    frame.recovery_selected=&recovery_selected;
                }
                frame.ride_category=int(rival_grades_[i]);frame.hold=recover.race_time_hold;frame.race_seconds=seconds;
                frame.road_reset=road_resets[i];
                AiBlockingMode mode;
                if(!ai_strategy_blocking_mode(race.rival_ai_mode(i),mode))return false;
                frame.mode_priority=mode.priority;frame.subtract_lengths=mode.subtract_lengths;
                frame.finished=race.timing().racers[i+1].status!=RacerStatus::not_finished;
                frame.support=race.rival(i).car().published_support;
                const auto& q=race.rival(i).car().orientation;
                frame.up={float(2*(q.x*q.z+q.w*q.y)),float(2*(q.y*q.z-q.w*q.x)),float(1-2*(q.x*q.x+q.y*q.y))};
                frame.target_probability=speed_config[i].maneuver_probability;
                frame.obstacle_context=&rail_[i];frame.obstacle_read=rail_read;frame.obstacle_cleanup=rail_clear;
                frame.obstacle_marker_present=context.flags.first_obstacle>=0;
                if(frame.obstacle_marker_present) {
                    const unsigned cell=unsigned(context.flags.first_obstacle);
                    if(cell+1<context.chain.count&&context.chain.junction[cell+1]) {
                        const auto& point=context.chain.cells[cell].point;
                        for(auto id:{point.event_a,point.event_b}) {
                            if(id==255)break;
                            if(id>=events.size())return false;
                            if(events[id].target_route==context.chain.cells[cell+1].point.route_index) {
                                frame.obstacle_marker_animation=events[id].type==9;break;
                            }
                        }
                    }
                }
                frame.traffic_continuation=context.flags.first_limited<0;
                const auto& h=race.rival(i).spec().handling;
                frame.slowdown={h.downforce_front,h.downforce_rear,h.mass,h.tyres[0].static_friction,h.tyres[1].static_friction,9.8F};
                for(unsigned j=0;j<neighborhoods[i].count;++j) {
                    const auto id=neighborhoods[i].entries[j].id;if(!id||id>view.count)return false;
                    const auto& other=view.actors[id-1];
                    //44ED70 requires actor1C (a race row); traffic has no racer row.
                    frame.actors[j]={other.role==1||other.role==2,other.role==1,other.absolute_speed};
                    const bool recovering=other.role==3?race.traffic()->actor_recovering(id-5,timing.now_ticks):
                        race.actor_recovering(other.role==1?0:id);
                    frame.motion[j]={id,other.role==1||other.role==2,other.role,other.velocity,
                        other.role==3?race.traffic()->actors()[id-5].strategy():
                            drag_?AiStrategyKind::drag:AiStrategyKind::ordinary,recovering};
                }
                const auto set_category=[&](int category) {
                    context.category=category;lanes[i].category=category;
                    auto& path=inputs[i].path;
                    path.extension.category=context.category;
                    path.category_available=context.selected&&ai_road_category_available(lines,context.road,context.category);
                    const auto& self=neighborhoods[i].entries[unsigned(neighborhoods[i].self_index)];
                    path.initial_offset=context.category<0?0.F:context.category>=11&&context.category<=16?
                        self.lane_lateral[unsigned(context.category-11)]:self.lateral;
                    for(unsigned j=0;j<inputs[i].target_count;++j) {
                        auto& target=inputs[i].targets[j];
                        for(unsigned k=0;k<neighborhoods[i].count;++k) {
                            const auto& other=neighborhoods[i].entries[k];
                            if(other.id!=inputs[i].target_ids[j])continue;
                            if(!ai_path_maneuver_vehicle(actor,self,context.category,target.self)||
                               !ai_path_maneuver_vehicle(view.actors[other.id-1],other,context.category,target.target))return false;
                        }
                    }
                    for(unsigned j=0;j<inputs[i].choice.count;++j) {
                        auto& choice=inputs[i].choice.neighbors[j];
                        for(unsigned k=0;k<neighborhoods[i].count;++k) {
                            const auto& other=neighborhoods[i].entries[k];
                            if(other.id!=choice.id)continue;
                            bool admitted=false;unsigned sides=0;
                            if(!ai_path_neighbor_policy(context.chain,neighborhoods[i],k,context.category,
                                {other.id==4?-.5F:0.F,5,1,2,50,5,.11999999731779099F},admitted,sides))return false;
                            choice.eligible=admitted;choice.sides=sides;
                        }
                    }
                    return true;
                };
                frame.category_context=const_cast<void*>(static_cast<const void*>(&set_category));
                frame.set_category=[](void* opaque,int category) {
                    return (*static_cast<const decltype(set_category)*>(opaque))(category);
                };
                //451C95 and452190 call44C250 inside the action owner, not
                //after its update. Preserve compact cells and neighbor paths.
                const auto reset_raw_road=[&]() {
                    context.selected=false;context.road={};context.category=-1;
                    for(auto& slot:policies[i].cache)slot&=~1U;
                    AiRoadSelectionInput selection;selection.position=actor.position;
                    selection.progress=direction_?race.course().route.spline.path_length-distance:distance;
                    selection.maximum_distance=999999;selection.allow_outside_width=true;
                    selection.require_enabled_lane=actions_[i].road_requires_lane(drag_);
                    if(!ai_road_select(lines,selection,context.selected,context.road))return false;
                    route=context.selected?lines.find(context.road.route):nullptr;
                    if(context.selected&&(!route||context.road.point>=route->points.size()))return false;
                    view.road_selected=context.selected;recover.selected_road=context.selected;
                    recover.road=route?&route->points[context.road.point]:nullptr;
                    frame.recovery_ahead=route?&ai_recovery_lookahead(*route,context.road.point):nullptr;
                    frame.recovery_selected=nullptr;
                    if(route) {
                        recovery_selected.point=*recover.road;recovery_selected.point_index=context.road.point;
                        frame.recovery_selected=&recovery_selected;
                    }
                    frame.nearest_lane=route?ai_road_nearest_lane(*route,context.road.point,actor.position):-1;
                    auto& path=inputs[i].path;
                    path.extension.raw_road_available=context.selected;
                    if(context.selected) {
                        context.category=frame.ride_category;
                        path.extension.category=context.category;
                        path.category_available=ai_road_category_available(lines,context.road,context.category);
                        if(!actions_[i].reselect_category(frame,context.category))return false;
                    }
                    if(!set_category(context.category))return false;
                    frame.recovery_hold_seconds=ai_recovery_hold(recover.road,recover.motion.position,recovery_history_[i]);
                    policies[i].marker=-1;context.nearest=-1;
                    lanes[i].category=context.category;
                    return true;
                };
                frame.road_context=const_cast<void*>(static_cast<const void*>(&reset_raw_road));
                frame.reset_road=[](void* opaque) {
                    return (*static_cast<const decltype(reset_raw_road)*>(opaque))();
                };
                const auto previous_kind=actions_[i].current().kind;
                AiRivalActionOutput action;
                if(observer.read)observer.read(observer.context,view);
                // Diagnostic collision queries must not count as controller work.
                view.pair_queries=0;
                if(!(full?actions_[i].step(frame,action):actions_[i].refresh(frame,action))) {
                    std::cerr<<"action refused frame "<<frames<<" rival "<<i<<" kind "<<actions_[i].current().kind<<'\n';return false;
                }
                if(actions_[i].road_category_probe(drag_)==AiRoadCategoryProbe::nearest_lane) {
                    if(!reset_category_[i])reset_category_[i]=std::make_unique<ResetCategoryFrame>();
                    auto& saved=*reset_category_[i];
                    saved.planner=inputs[i];saved.world=view;saved.race=&race;
                    saved.neighbors=neighborhoods[i];saved.chain=context.chain;
                    saved.planner.path.roads=saved.chain.cells.data();saved.planner.path.target=nullptr;
                }
                if(!full&&!action.path_published) {
                    // 44B800 missing human side target skips both publications
                    // and the common tail. Road-side descriptor resets survive.
                    auto& p=batch.cars[i];p=retained_plan_[i];p.path=published[i].path;
                    p.physics_full_update=false;p.nitrous.evaluate=false;p.recovery_cleanup=false;
                    p.finish_driver_cleanup=false;
                    p.nitrous.published_action=0;
                    p.nitrous.tuning=speed_config[i].nitrous;p.nitrous.stop_check=AiStopCheck::physical;
                    p.reset_car=stalled_reset_[i];p.route_distance=race.rival(i).travelled_distance();
                    finish_controller(p);continue;
                }
                if(trace_recovery&&action.action.kind!=previous_kind)
                    std::cout<<"AI_ACTION frame="<<frames<<" actor="<<i<<" kind="<<action.action.kind
                        <<" priority="<<action.action.priority<<" target="<<action.target<<" lane="<<action.lane_category
                        <<" speed="<<action.speed.speed
                        <<" route_speed="<<action.speed.route_speed<<'\n';
                if(action.lane_category>=11&&action.lane_category<=16) {
                    context.category=action.lane_category;lanes[i].category=action.lane_category;
                }
                auto publication=action.path;
                if(action.path_published&&!ai_path_publish(publication))return false;
                auto& p=batch.cars[i];p=retained_plan_[i];p.path=publication.path;
                p.driver_category=int(rival_grades_[i]);p.route_distance=race.rival(i).travelled_distance();
                p.recovery_cleanup=action.reset_driver;
                p.finish_driver_cleanup=action.clear_driver_brakes;
                p.reset_car=action.rollover_reset||stalled_reset_[i];
                p.physics_full_update=full;
                const auto kind=action.action.kind;
                p.path_physics_allowed=action.action.handle&&kind!=9&&kind!=10&&kind!=11&&
                    kind!=12&&kind!=14&&selected_context[i]!=-2&&track_number_!=1099;
                p.nitrous={};
                p.nitrous.tuning=speed_config[i].nitrous;
                p.nitrous.stop_check=full?AiStopCheck::road:AiStopCheck::physical;
                p.nitrous.before_action=nos_before_action;
                if(full||blocking)p.nitrous.published_action=action.action.handle;
                if(action.check_nitrous&&race.rival(i).spec().nitrous.installed) {
                    // 462B30 reads raw speeds before road jitter.
                    auto& nos=p.nitrous;
                    AiRivalNitrousRoad demand;if(!nitrous_road(demand))return false;nos.evaluate=true;
                    nos.road_speed=demand.speed;nos.traffic_lane=demand.traffic_lane;
                    nos.nondecreasing_road_speed=demand.nondecreasing;
                }
                //44B707 fast human-side refresh only publishes a path. Its
                //previous desired speed, catchup scale and RNG jitter survive.
                if(full||blocking) {
                    p.enabled=action.speed.enabled;
                    const auto rank=std::max(1U,race.standings().position(0))-1U;
                    AiCatchupInput catchup;catchup.tick=frame.tick;catchup.target_id=1;
                    catchup.elapsed_ticks=race.timing().race_ticks;catchup.difficulty=selected_context[i];
                    catchup.special_context=drag_;
                    catchup.self_rank=int(std::max(1U,race.standings().position(i+1))-1U);catchup.target_rank=int(rank);
                    // 44BD37 tests the actor's player-view pointer. These AI rivals
                    // have no player view, including while their finish action runs.
                    catchup.action_allows=action.speed.catchup;
                    // Quick Race writes the comparison flag at 78A400.
                    // 44C010 skips distance and rank; 44BD10 still samples the human.
                    catchup.comparison_enabled=catchup_enabled_;
                    catchup.self_progress=race.competitive_progress(i+1);catchup.target_progress=race.competitive_progress(0);
                    catchup.route_length=race.course().route.spline.path_length;
                    // 44C17E reads forward speed only for a path-driven rival.
                    catchup.self_speed=actor.selector==4?actor.signed_speed:actor.absolute_speed;
                    catchup.target_speed=world.actors[3].absolute_speed;
                    catchup.target_weight=catchup_weight_;catchup.target_history=human_history_.average;
                    const auto prior=catchup_[i].updated_tick;
                    if(!ai_catchup_update(catchup,catchup_tuning_[i][rank],catchup_[i]))return false;
                    if(prior!=catchup_[i].updated_tick)++catchup_updates_;
                    catchup_low_[i]=std::min(catchup_low_[i],catchup_[i].speed_scale);
                    catchup_high_[i]=std::max(catchup_high_[i],catchup_[i].speed_scale);
                    p.physical_scale=catchup_[i].physical_scale;
                    const auto& cfg=speed_config[i];AiSpeedPolicyInput speed;
                    speed.route=route;speed.point=context.road.point;speed.category=context.category;
                    speed.direction=direction_;
                    speed.context=selected_context[i];speed.tick=world.tick;speed.offset_interval=cfg.offset_interval;
                    speed.context_scale=cfg.context_scale;speed.catchup_scale=catchup_[i].speed_scale;
                    speed.offset_amplitude=cfg.offset_amplitude;speed.strategy_cap=1000000000.F;
                    speed.queued_override=policies[i].speed_override_active();
                    speed.route_speed=action.speed.route_speed;speed.action_speed=action.speed.speed;
                    speed.duration=action.speed.duration;speed.auxiliary=action.speed.auxiliary;speed.enabled=action.speed.enabled;
                    if(policies[i].marker>=0) {
                        const auto& marker=events.at(unsigned(policies[i].marker));const auto* marked=lines.find(marker.target_route);
                        if(!marked||marker.target_point>=marked->points.size())return false;
                        speed.marker_point=&marked->points[marker.target_point];
                        speed.marker_columns_reversed=marked->category_columns_reversed;
                    }
                    AiSpeedPublication speed_output;
                    if(retail_speed_) {
                        if(!ai_action_publish_speed(speed,speed_state[i],rng,speed_output))return false;
                        p.desired_speed=speed_output.speed;p.enabled=speed_output.enabled;
                        p.speed_duration=speed_output.duration;
                    }else p.desired_speed=action.speed.route_speed?12.F:action.speed.speed;
                }
                minimum_speed[i]=std::min(minimum_speed[i],p.desired_speed);
                maximum_speed[i]=std::max(maximum_speed[i],p.desired_speed);
                // 45FAF0 publishes even an empty action path. The driver
                // then steers toward a point along heading or velocity.
                published[i]=publication;world.actors[i].action=action.action.kind;
                retained_plan_[i]=p;
                finish_controller(p);
                evaluations+=action.evaluations;pairs+=action.pair_queries;
                side_choices+=action.maneuver.kind!=1;fallbacks+=action.action.kind==4;
            }
            //420C8A: rival controllers precede the human controller. Do not
            //consume every actor's road RNG before the first rival action.
            if(!prepare_context(3))return false;
            batch.human.path=published[3].path;
            batch.human.desired_speed=human_finish_controller_?0.F:world.actors[3].absolute_speed;
            batch.human.route_distance=race.travelled_distance();
            batch.human.driver_category=int(human_grade_);
            // 4284C5 calls the drag controller getter 44AC60 for its current lane.
            batch.human_drag_lane=human_drag?contexts[3].category:-1;
            ++frames;return true;
        }
    }
};

IntroAiPlanner::IntroAiPlanner()=default;
IntroAiPlanner::~IntroAiPlanner()=default;
std::uint32_t* IntroAiPlanner::world_random()noexcept{return state_?state_->world_random():nullptr;}
void IntroAiPlanner::set_recovery_trace(bool value) {trace_recovery_=value;if(state_)state_->set_recovery_trace(value);}
bool IntroAiPlanner::camera_road(const AiRoadContextInput& input,const AiRoadPolicyInput& policy,
                                 AiRoadContext& context)const {
    return state_&&state_->camera_road(input,policy,context);
}
VehicleRoadResetSource IntroAiPlanner::human_reset_source() {
    return state_?state_->human_reset_source():VehicleRoadResetSource{};
}
bool IntroAiPlanner::human_road_cursor(AiRoadCursor& out)const noexcept {
    return state_&&state_->human_road_cursor(out);
}
const AiRoadContext* IntroAiPlanner::human_road_context()const noexcept {
    return state_?state_->human_road_context():nullptr;
}
bool IntroAiPlanner::drag_human_snapshot(IntroDragSnapshot& out)const {return state_&&state_->drag_human_snapshot(out);}
bool IntroAiPlanner::rail_snapshot(unsigned i,IntroRailSnapshot& out)const {return state_&&state_->rail_snapshot(i,out);}
bool IntroAiPlanner::prepare_frame(const RaceSession& race) {
    return state_&&state_->prepare_frame(race);
}
bool IntroAiPlanner::prepare_held_grid(const RaceSession& race) {
    return state_&&state_->prepare_held_grid(race);
}
bool IntroAiPlanner::sample_human_history(const RaceSession& race,float dt) {
    return state_&&state_->sample_human_history(race,dt);
}
std::string IntroAiPlanner::difficulty_line() const {
    return state_?state_->difficulty_line():"AI_DIFFICULTY inactive";
}
bool IntroAiPlanner::load(const std::filesystem::path& root,const std::array<int,3>& contexts,
                          const std::array<const VehicleHull*,4>& hulls,bool retail_speed,unsigned track_number,int direction,bool drag,float catchup_weight,int laps,bool point_to_point,unsigned traffic_selector,bool catchup_enabled,int decision_start) {
    auto next=std::make_unique<State>();next->set_recovery_trace(trace_recovery_);
    if(!next->load(root,contexts,hulls,retail_speed,track_number,direction,drag,catchup_weight,laps,point_to_point,traffic_selector,catchup_enabled,decision_start))return false;
    state_=std::move(next);evaluations=pairs=side_choices=fallbacks=0;
    minimum_speed={{1e9F,1e9F,1e9F}};maximum_speed={};return true;
}
bool IntroAiPlanner::plan(RaceSession& race,RaceRivalPlans& batch,int held_lane,
                          const RaceSession* obstacle_world) {
    return plan(race,batch,held_lane,obstacle_world,{});
}
bool IntroAiPlanner::plan(RaceSession& race,RaceRivalPlans& batch,int held_lane,
                          const RaceSession* obstacle_world,IntroAiWorldObserver observer) {
    if(!state_||held_lane < -1||held_lane>1)return false;
    return plan(race,batch,state_->held_lane_input(held_lane),obstacle_world,observer);
}
bool IntroAiPlanner::plan(RaceSession& race,RaceRivalPlans& batch,const DragLaneEvents& lane_events,
                          const RaceSession* obstacle_world,IntroAiWorldObserver observer) {
    if(!state_||!state_->plan(race,batch,lane_events,obstacle_world,observer,&race))return false;
    evaluations=state_->evaluations;pairs=state_->pairs;
    side_choices=state_->side_choices;fallbacks=state_->fallbacks;
    minimum_speed=state_->minimum_speed;maximum_speed=state_->maximum_speed;
    return true;
}
bool IntroAiPlanner::inspect_plan(const RaceSession& race,RaceRivalPlans& batch,int held_lane,
                                  const RaceSession* obstacle_world,IntroAiWorldObserver observer) {
    if(!state_||held_lane < -1||held_lane>1||
       !state_->plan(race,batch,state_->held_lane_input(held_lane),obstacle_world,observer))return false;
    evaluations=state_->evaluations;pairs=state_->pairs;
    side_choices=state_->side_choices;fallbacks=state_->fallbacks;
    minimum_speed=state_->minimum_speed;maximum_speed=state_->maximum_speed;
    return true;
}

}
