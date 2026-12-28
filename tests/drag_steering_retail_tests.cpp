// Full retail grid -> planner -> human driver publication, not just lane math.
#include "nfsu/intro_grid.h"
#include "nfsu/intro_ai.h"
#include "nfsu/race_run.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/arg_path.h"
#include "nfsu/player_powertrain.h"
#include "nfsu/race_hud.h"
#include "nfsu/race_result.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
using namespace nfsu;
struct NativeRaceOverMode {unsigned mode,text,tick,alpha;const char* message;float left,right,top,bottom;};
#include "race_finish_modes_native.inc"
namespace nfsu {struct RaceWorldContactProbe {
    static bool finish_event(const RaceSession& session) {
        for(const auto& e:session.timing_events_)
            if(e.kind==RaceTimingEventKind::finished&&e.racer==0)return true;
        return false;
    }
    static void travelled(RaceSession& session,float value){session.travelled_distance_=value;}
    static void nitrous(RaceSession& session,std::uint32_t capacity,std::uint32_t charge) {
        session.nitrous_resource_={capacity,0,charge,0};
    }
};}
void need(bool value,const std::string& error){if(!value)throw std::runtime_error(error);}
#include "drag_lane_step_native.inc"
float scalar(unsigned word){float f;std::memcpy(&f,&word,4);return f;}
void native_manual_stage(const std::filesystem::path& root) {
    std::vector<unsigned char> image;
    const auto source=load_race_route_track(root/"Tracks/TRACKB1003.lzc",image);
    RacingLineTrack roads;
    need(source.ok()&&parse_racing_line_image(image.data(),image.size(),{},roads),"native lane geometry input");
    for(const auto& row:kNativeDragLaneStep) {
        const auto* road=roads.find(row.road.route);need(road&&row.road.point<road->points.size(),"native current road");
        AiRoadChain chain;chain.count=row.count;chain.search_origin=row.origin;
        for(unsigned i=0;i<row.count;++i) {
            const auto& p=row.cells[i];const auto* r=roads.find(short(p.route));
            need(r&&p.point<r->points.size(),"native retained cell reference");
            auto& cell=chain.cells[i];cell.point=r->points[p.point];cell.point_index=std::uint16_t(p.point);
            cell.distance=scalar(p.distance);
            for(unsigned k=0;k<7;++k)cell.offset[k]=scalar(p.offset[k]);
        }
        DragLaneState lane;lane.category=row.before.category;lane.mode=row.before.mode;
        lane.exclude_first=row.before.first;lane.exclude_last=row.before.last;
        std::array<bool,7> available;available.fill(true);
        need(drag_lane_step(roads,row.road,row.position,chain,available,row.held,10,lane,{1003,0,0,2}),"native manual stage refused");
        need(lane.category==row.after.category&&lane.mode==row.after.mode&&
             lane.exclude_first==row.after.first&&lane.exclude_last==row.after.last,
             "manual lane state differs from actual4605E0/45D800");
    }
    std::cout<<"DRAG_NATIVE_MANUAL cases="<<std::size(kNativeDragLaneStep)<<std::endl;
}
void main_street_reversals(const RacingLineTrack& roads) {
    // Before step 336 on the career run below: route 25, point 24,
    // physical lane 13. Replay device polls at that pose so the car cannot
    // move between the two callbacks. Values from PC 5744B0/574590 ->
    // 4605E0 -> a single 45D800 on the same retained road and cells.
    const auto* road=roads.find(25);
    need(road&&road->points.size()>29,"Main Street retained road");
    const AiDriverPoint position{-744.12261963F,786.06005859F,56.36689758F};
    const float distances[]={0,12.165498F,24.337015F,36.422855F,48.552505F,
        60.625763F,72.838089F,84.910797F,97.010895F,109.142021F};
    AiRoadChain chain;chain.count=10;
    for(unsigned i=0;i<chain.count;++i) {
        auto& cell=chain.cells[i];cell.point=road->points[20+i];
        cell.point_index=std::uint16_t(20+i);cell.distance=distances[i];
    }
    std::array<bool,7> available;available.fill(true);
    for(bool stick:{false,true})for(int first:{1,-1}) {
        DriveControls controls;DragLaneState lane;lane.category=13;
        GamepadFrame sample;auto& device=sample.pads[0];device.connected=true;
        const auto poll=[&](int direction,int mode,int target) {
            device.axes[0]=stick?direction*32767:0;
            device.buttons=stick||!direction?0:gamepad_button_bit(
                direction<0?GamepadButton::dpad_left:GamepadButton::dpad_right);
            need(drag_lane_step(roads,{25,24},position,chain,available,
                controls.update_drag_lane(sample),52.974651F,lane,{1206,0,318.83795F,2}),
                "Main Street manual controller refused");
            if(lane.mode!=mode||lane.category!=target)
                throw std::runtime_error("Main Street "+std::string(stick?"stick":"D-pad")+
                    " expected mode/lane "+std::to_string(mode)+"/"+std::to_string(target)+
                    " got "+std::to_string(lane.mode)+"/"+std::to_string(lane.category));
        };
        poll(0,2,13);
        poll(first,first>0?1:0,first>0?14:11);
        const int reversal_mode=first>0?2:1,reversal_lane=first>0?12:14;
        poll(-first,reversal_mode,reversal_lane);
        need(lane.exclude_first==(first>0?13:11)&&lane.exclude_last==(first>0?16:13),
             "reversal lost the press before the release");
        for(unsigned i=0;i<25;++i)poll(-first,reversal_mode,reversal_lane);
        poll(-first,stick&&first>0?0:reversal_mode,stick&&first>0?11:reversal_lane);
        poll(0,2,first>0?12:14);
        for(int side:{first,first,-first,-first}) {
            poll(side,side>0?1:0,side>0?14:11);
            poll(0,2,side>0?14:12);
        }
    }
}
// Drive from the event 79 grid and release partway through a right-hand
// lane change. PC 574590 emits A9 release alone for the rebound (byte 108).
void main_street_release(RaceRun& run,const std::filesystem::path& root) {
    std::string error;
    const auto& session=run.session();
    for(unsigned i=0;!session.timing().go_valid&&i<600;++i)
        need(run.simulate({},error)&&run.commit(error),error);
    need(session.timing().go_valid,"Main Street grid failed to release");
    std::vector<unsigned char> image;RacingLineTrack roads;
    const auto source=load_race_route_track(root/"Tracks"/track_bundle_file_name(run.track_number()),image);
    need(source.ok()&&parse_racing_line_image(image.data(),image.size(),{},roads),"Main Street road input");
    main_street_reversals(roads);
    const auto& car=session.car();
    const auto physical_lane=[&]() {
        AiRoadCursor cursor;
        need(run.human_road_cursor(cursor),"missing human road");
        const auto* road=roads.find(cursor.route);
        need(road&&road->index==25,"unexpected Main Street grid road");
        return ai_road_nearest_lane(*road,cursor.point,
            {float(car.position.x),float(car.position.y),float(car.position.z)});
    };
    GamepadFrame pad;pad.pads[0].connected=true;
    unsigned press=0,release=0;
    for(unsigned i=0;i<850;++i) {
        if(!press&&session.travelled_distance()>40) {
            need(physical_lane()==12,"right gesture must start in lane 12");
            press=i;
        }
        if(press&&!release&&physical_lane()==13)release=i;
        pad.pads[0].buttons=i?gamepad_button_bit(GamepadButton::trigger_right):0;
        if(car.engine_rpm>session.drag_upshift_rpm()&&i%16==0)
            pad.pads[0].buttons|=gamepad_button_bit(GamepadButton::shoulder_right);
        pad.pads[0].axes[0]=press&&!release?32767:release&&i==release?-5000:0;
        need(run.simulate(pad,error)&&run.commit(error),error);
        if(release&&i==release+115) {
            need(physical_lane()==13,"right gesture and small rebound returned the car to its starting lane");
            // Feed a direct reversal through the running RaceRun as well.
            // At this point the earlier single tap has settled in lane 13.
            for(const auto& [axis,target]:{std::pair{32767,14},std::pair{-32767,12}}) {
                need(physical_lane()==13,"moving reversal left its input lane");
                pad.pads[0].axes[0]=axis;
                need(run.simulate(pad,error)&&run.commit(error),error);
                IntroDragSnapshot result;
                need(run.drag_human_snapshot(result)&&result.lane.mode==(axis>0?1:2)&&
                     result.lane.category==target,"running controller lost a lane edge");
            }
            return;
        }
    }
    need(false,"car did not reach the adjacent lane before release");
}
int main(int argc,char** argv){try{
    if(argc!=4)return 2;
    const auto root=argument_path(argv[1]);const unsigned event=unsigned(std::stoul(argv[2])),round=unsigned(std::stoul(argv[3]));
    if(event==9&&round==0)native_manual_stage(root);
    std::string error;IntroGrid grid;need(load_race_grid(root,event,"CIVIC",2,grid,error,nullptr,nullptr,round),error);
    const IntroGridActor* human=nullptr;std::vector<RaceRivalSetup> rivals;
    std::array<int,3> contexts{};std::array<const VehicleHull*,4> hulls{};
    for(const auto& a:grid.actors){
        if(a.config.role==Event0Role::opponent){const auto i=rivals.size();contexts[i]=a.config.selected_context;hulls[i]=&a.hull;
            rivals.push_back({a.placement_spec,a.pose,a.hull,a.config.event_label,a.assets.car_type_name,a.config.ai_mode,a.config.config_id});}
        else{human=&a;hulls[3]=&a.hull;}
    }
    need(human&&rivals.size()==3,"retail drag grid incomplete");
    RaceRun run;need(run.set_event(event,error,round)&&run.set_car("CIVIC",error)&&run.set_difficulty(2,error),error);
    if(human->config.performance)need(run.set_performance_levels(*human->config.performance,error),error);
    need(run.set_intro_grid(human->pose,human->hull,rivals,contexts,error,event==79?human->config.final_grid:1),error);
    if(event==79) {
        std::vector<RaceTrafficSetup> traffic;
        for(const auto& a:grid.traffic)
            traffic.push_back({a.placement_spec,a.hull,a.assets.car_type_name,unsigned(a.assets.car_type)});
        need(run.set_intro_traffic(traffic,error,grid.startup_random?std::optional{grid.startup_random->before_world}:std::nullopt),error);
    }
    TrackSlice track;need(load_track_slice(posix_file_system(),root,track,error,nullptr,nullptr,event,false,round),error);
    need(run.start(root,track,error),error);
    if(event==9&&round==0) {
        // Use the same event, grid and physical packages in each run. The
        // Hard NG+ rule is a pedal limit, independent of the driver's car.
        for(bool plus:{false,true})for(unsigned difficulty=0;difficulty<3;++difficulty) {
            RaceRun sample;
            need(sample.set_event(event,error,round)&&sample.set_car("CIVIC",error)&&
                 sample.set_difficulty(difficulty,error,plus)&&
                 sample.set_intro_grid(human->pose,human->hull,rivals,contexts,error,human->config.final_grid)&&
                 sample.start(root,track,error),error);
            GamepadFrame pad;pad.pads[0].connected=true;
            for(unsigned frame=0;frame<600&&!sample.session().timing().go_valid;++frame)
                need(sample.simulate(pad,error)&&sample.commit(error),error);
            need(sample.session().timing().go_valid,"NG+ drag countdown");
            // GO itself publishes a separate release pulse. Read the driver
            // after the launch hold expires and before the first obstacle.
            for(unsigned frame=0;frame<60;++frame)need(sample.simulate(pad,error)&&sample.commit(error),error);
            for(unsigned i=0;i<3;++i)need(sample.session().rival_driver(i).pedals.throttle==
                (plus&&difficulty==2?1.F:.93F),"only Hard NG+ removes the early drag throttle cap");
        }
    }
    if(event==79) {
        main_street_release(run,root);
        std::cout<<"PASS Main Street drag lane release"<<std::endl;return 0;
    }
    for(unsigned i=0;i<3;++i)
        need(run.session().rival(i).physical_selector()==1,"drag rivals use selector1 at the start");
    IntroAiPlanner planner;
    need(planner.load(root,contexts,hulls,true,unsigned(grid.setup->race.track),grid.setup->race.direction,true),"drag planner initialization failed");
    RaceRivalPlans plans;need(planner.plan(run.session(),plans,1),"drag planner refused real grid");
    std::cout<<"DRAG_PUBLICATION event="<<event<<" round="<<round<<" human_points="<<unsigned(plans.human.path.count)<<" steering="<<plans.drag_steering<<std::endl;
    need(plans.drag_steering&&plans.human.path.count>=2,"human drag path is empty at the production publication boundary");
    std::cout<<"DRAG_PATH distance="<<plans.human.route_distance<<std::endl;
    for(unsigned i=0;i<3;++i)need(plans.cars[i].path.count==0,
        "rival chose an action path during the held countdown");
    need(plans.human.driver_category>=0&&plans.human.driver_category<=4,"human drag driver category invalid");
    IntroDragSnapshot grid_snapshot;
    need(!planner.drag_human_snapshot(grid_snapshot)&&plans.human_drag_lane==-1,
         "42FD57 must retain the ordinary controller on the held grid");
    // The archived drag driver has no path before GO and publishes one
    // once it enters the first active controller decision.
    GamepadFrame launch;launch.pads[0].connected=true;
    for(unsigned frame=0;race_car_held(run.session().timing())&&frame<600;++frame) {
        // Connect in neutral before pressing the trigger.
        if(frame)launch.pads[0].buttons=gamepad_button_bit(GamepadButton::trigger_right);
        need(run.simulate(launch,error)&&run.commit(error),error);
    }
    need(run.session().timing().go_valid,"drag countdown did not release");
    for(unsigned i=0;i<3;++i) {
        const auto& driver=run.session().rival_driver(i);
        need(driver.pedals.throttle==1.F&&driver.pedals.brake==0.F,"drag GO pedal release");
    }
    need(planner.plan(run.session(),plans,0),"first active rival plan refused");
    for(unsigned i=0;i<3;++i)need(plans.cars[i].path.count>=2,"active rival drag path empty");
    for(unsigned frame=0;frame<180 && run.session().car().owner_speeds.forward<=1.F;++frame) {
        need(!run.drag_human_snapshot(grid_snapshot),"drag controller entered before forward motion");
        need(run.simulate(launch,error)&&run.commit(error),error);
    }
    need(run.session().car().owner_speeds.forward>1.F,"drag launch never crossed controller threshold");
    need(planner.plan(run.session(),plans,0),"first moving human drag plan refused");
    need(planner.drag_human_snapshot(grid_snapshot)&&plans.human_drag_lane>=11&&
         plans.human_drag_lane<=16&&plans.human_drag_lane==grid_snapshot.lane.category,
         "train lead requires the current drag lane from 44AC60");
    {
        // Actual drag vtable462390/458B90 supplied-speed oracle. Exercise the
        // production human caller, not only the already-correct scalar helper.
        auto& session=const_cast<RaceSession&>(run.session());auto& state=const_cast<VehicleState&>(session.car());
        const auto saved=state;const auto& q=state.orientation;
        const VehicleVec3 forward{1-2*(q.y*q.y+q.z*q.z),2*(q.x*q.y+q.w*q.z),2*(q.x*q.z-q.w*q.y)};
        for(const auto& row:std::array<std::array<float,2>,5>{{{0,50},{20,60},{40,120},{60,180},{80,240}}}) {
            state.velocity={forward.x*row[0],forward.y*row[0],forward.z*row[0]};
            state.owner_speeds=player_publish_owner_speeds(state.velocity,forward);state.rigid_body_ready=false;
            need(planner.plan(session,plans,0),"human speed-dependent context failed");
            IntroDragSnapshot snapshot;need(planner.drag_human_snapshot(snapshot),"human retained context unavailable");
            need(std::abs(snapshot.horizons.retained-row[1])<.001F&&snapshot.horizons.initial==60,
                 "human drag caller differs from original retained/initial road horizon");
            need(snapshot.road.chain.count>0,"retained drag road was lost");
        }
        state=saved;
    }
    if(event==9) {
        std::vector<unsigned char> image;RacingLineTrack roads;
        const auto source=load_race_route_track(root/"Tracks"/track_bundle_file_name(std::int16_t(grid.setup->race.track)),image);
        need(source.ok()&&parse_racing_line_image(image.data(),image.size(),{},roads)&&
             ai_road_orient(roads,grid.setup->race.direction),"retained manual-stage geometry");
        IntroAiPlanner retained;
        need(retained.load(root,contexts,hulls,true,unsigned(grid.setup->race.track),grid.setup->race.direction,true),"retained planner setup");
        auto& session=const_cast<RaceSession&>(run.session());auto& state=const_cast<VehicleState&>(session.car());
        const auto saved=state;RaceWorldContactProbe::travelled(session,10);
        need(retained.plan(session,plans,0),"retained planner bootstrap");
        unsigned changed=0,sensitive=0;
        for(unsigned step=0;step<12;++step) {
            IntroDragSnapshot before,after;need(retained.drag_human_snapshot(before),"before manual context");
            need(before.road.chain.count>=3,"retained road too short for supplied moving-state case");
            const auto& point=before.road.chain.cells[std::min(step+2,before.road.chain.count-1)].point;
            const auto* next_road=roads.find(short(point.route_index));need(next_road!=nullptr,"next road");
            float boundary=0;unsigned enabled=0;
            for(unsigned k=0;k<6&&enabled<2;++k)if(next_road->lane_enabled[k]){boundary+=point.lane_offset[k];++enabled;}
            if(enabled==2)boundary*=.5F;
            state.position={point.position[0]+point.forward[1]*boundary,
                            point.position[1]-point.forward[0]*boundary,point.height};
            state.velocity={point.forward[0]*20,point.forward[1]*20,0};
            state.owner_speeds=player_publish_owner_speeds(state.velocity,{point.forward[0],point.forward[1],0});
            state.rigid_body_ready=false;
            const float heading=std::atan2(point.forward[1],point.forward[0]);
            state.orientation={std::cos(heading*.5F),0,0,std::sin(heading*.5F)};
            const int held=step%4==0?-1:step%4==2?1:0;
            const AiDriverPoint position{float(state.position.x),float(state.position.y),float(state.position.z)};
            auto expected=before.lane;
            const AiLaneTransitionInput transition{grid.setup->race.track,grid.setup->race.direction,
                session.progress().coordinate.distance,2};
            need(drag_lane_step(roads,before.road.road,position,before.road.chain,
                 before.road.flags.enabled,held,session.travelled_distance(),expected,transition),"native-equivalent retained manual stage");
            need(retained.plan(session,plans,held)&&retained.drag_human_snapshot(after),"moving human context");
            need(after.lane.mode==expected.mode&&after.lane.exclude_first==expected.exclude_first&&
                 after.lane.exclude_last==expected.exclude_last,"production human consumed the updated road instead of its retained road");
            need(plans.human_drag_lane==after.lane.category,"train lead did not follow the player lane");
            changed+=before.road.road.route!=after.road.road.route||before.road.road.point!=after.road.road.point;
            auto wrong=before.lane;
            need(drag_lane_step(roads,after.road.road,position,after.road.chain,
                 after.road.flags.enabled,held,session.travelled_distance(),wrong,transition),"after-context comparison stage");
            sensitive+=wrong.mode!=expected.mode||wrong.exclude_first!=expected.exclude_first||wrong.exclude_last!=expected.exclude_last;
        }
        need(changed>0,"production manual-stage test never advanced the road context");
        need(sensitive>0,"production manual-stage test did not distinguish the wrong call order");
        std::cout<<"DRAG_RETAINED_STAGE changed="<<changed<<" order_witnesses="<<sensitive<<std::endl;
        state=saved;RaceWorldContactProbe::travelled(session,0);
    }
    if(event==4) {
        // Zero opponents leave place 1 to retirements too. Replay the
        // authored final crossings on the exact heat/impact step.
        struct Case {bool crossing,blown,totalled;RacerStatus expected;};
        const Case cases[]={
            {true,false,false,RacerStatus::normal_completion},
            {false,true,false,RacerStatus::blown_engine},
            {false,false,true,RacerStatus::totalled},
            {true,true,false,RacerStatus::blown_engine},
            {true,false,true,RacerStatus::totalled},
            {true,true,true,RacerStatus::totalled},
        };
        for(const auto& c:cases) {
            RaceSession solo(run.session().course(),run.session().spec(),live_race_steering(false),human->hull);
            need(solo.set_drag(true,error)&&solo.prepare_style(root,error,event)&&solo.start(error,&human->pose),error);
            RaceRivalPlans batch;batch.drag_steering=true;
            const auto tick=[&](){
                batch.step=solo.timing().step;
                need(solo.advance_planned({},batch,error),error);
            };
            for(unsigned k=0;k<1000&&race_car_held(solo.timing());++k)tick();
            need(solo.timing().go_valid,"solo drag release");
            for(unsigned k=0;k<5;++k)tick();
            const auto step=solo.timing().step;
            if(c.crossing)need(solo.arm_finish_probe(error),error);
            auto& car=const_cast<VehicleState&>(solo.car());
            car.engine.blown=c.blown;
            car.drag_totalled=c.totalled;
            tick();
            const auto& row=solo.timing().racers[0];
            const bool won=c.expected==RacerStatus::normal_completion;
            need(solo.timing().outcome==RaceOutcome::finished&&row.position==1&&row.status==c.expected&&
                 row.finish_valid==won&&row.finish_step==step&&row.new_lap==c.crossing,
                 "solo drag classification or crossing step");
            need(RaceWorldContactProbe::finish_event(solo)==won&&solo.player_won()==won&&
                 solo.style().item(13).total==(won?500:0),"only normal drag finishes earn victory");
        }
    }
    // Supplied moving state isolates lane input from launch/shift timing.
    // Each side gets a fresh real grid and production pad -> planner -> driver.
    std::array<double,2> angles{};
    for(unsigned side=0;side<2;++side) {
        RaceRun moving;
        need(moving.set_event(event,error,round)&&moving.set_car("CIVIC",error)&&moving.set_difficulty(2,error),error);
        if(human->config.performance)need(moving.set_performance_levels(*human->config.performance,error),error);
        need(moving.set_intro_grid(human->pose,human->hull,rivals,contexts,error)&&moving.start(root,track,error),error);
        auto& session=const_cast<RaceSession&>(moving.session());
        auto& state=const_cast<VehicleState&>(session.car());const auto& q=state.orientation;
        VehicleVec3 forward{1-2*(q.y*q.y+q.z*q.z),2*(q.x*q.y+q.w*q.z),2*(q.x*q.z-q.w*q.y)};
        state.velocity={forward.x*12,forward.y*12,forward.z*12};
        state.owner_speeds=player_publish_owner_speeds(state.velocity,forward);
        state.rigid_body_ready=false;
        for(auto& wheel:state.wheels)wheel.contact=true;
        state.body_rest_state=0;
        RaceWorldContactProbe::travelled(session,10);
        auto& timing=const_cast<RaceTimingState&>(session.timing());
        timing.stage=RaceStage::racing;timing.go_valid=timing.race_start_valid=true;
        timing.go_ticks=timing.race_start_ticks=timing.now_ticks;
        GamepadFrame pad;pad.pads[0].connected=true;pad.pads[0].axes[0]=side?32767:-32767;
        need(moving.simulate(pad,error),error);
        for(unsigned i=0;i<3;++i)need(session.rival(i).physical_selector()==1,"drag rivals retain selector1 after GO");
        angles[side]=static_cast<std::int16_t>(moving.session().physics_telemetry()[0].model.steering_word);
        std::cout<<"DRAG_STEERING side="<<side<<" angle="<<angles[side]<<std::endl;
        need(moving.commit(error),error);
        need(session.travelled_distance()>10,"published actor distance did not advance");
        //Terminal policy consumes the contact latch on the next world frame;
        //it is a failure even when the same hit also sets engine heat/blown.
        auto& after=const_cast<VehicleState&>(session.car());
        after.drag_totalled=true;after.engine.blown=true;
        need(moving.simulate({},error),error);
        const auto& result=session.timing().racers[0];
        need(result.status==RacerStatus::totalled&&session.timing().outcome==RaceOutcome::finished&&
             !result.finish_valid&&result.position==4,"drag impact did not terminate as last-place Totaled");
        need(post_race_result_ready(result)&&!session.player_won(),"totalled result was rejected or awarded a win");
        auto report=post_race_report(session,{},{{"CIVIC","NEON","MIATA","CIVIC"}},0);
        need(report["Time"+report["PlayerRow"]]=="Totaled","post-race report lost Totaled result");
        unsigned estimated=0;
        for(const auto& row:session.result_rows()) {
            if(!row.racer||row.status!=RacerStatus::not_finished)continue;
            need(row.total_estimated&&!row.total_valid&&row.total_ticks>0,"running rival lost drag finish estimate");
            need(report["Time"+std::to_string(row.position)]==post_race_time(row.total_ticks),
                "post-race table lost estimated rival time");
            need(RaceResultStatistics{}.values(session,"CIVIC",unsigned(row.racer))["Data_1"]==format_race_ticks(row.total_ticks),
                "drag statistics lost estimated rival time");
            ++estimated;
        }
        need(estimated>0,"drag end fixture must leave at least one rival running");
        need(moving.commit(error),error);
    }
    if(event==4)for(bool impact:{false,true}) {
        RaceRun last;
        need(last.set_event(event,error,round)&&last.set_car("CIVIC",error)&&last.set_difficulty(2,error),error);
        if(human->config.performance)need(last.set_performance_levels(*human->config.performance,error),error);
        need(last.set_intro_grid(human->pose,human->hull,rivals,contexts,error)&&last.start(root,track,error),error);
        const auto& session=last.session();
        auto& t=const_cast<RaceTimingState&>(session.timing());
        t.stage=RaceStage::racing;t.go_valid=t.race_start_valid=true;t.go_ticks=t.race_start_ticks=t.now_ticks;
        for(unsigned i=0;i<3;++i)const_cast<VehicleState&>(session.rival(i).car()).engine.blown=true;
        need(last.simulate({},error)&&last.commit(error),error);
        for(unsigned i=1;i<4;++i)
            need(t.racers[i].status==RacerStatus::blown_engine&&t.racers[i].position>1,"rival did not retire");
        auto& car=const_cast<VehicleState&>(session.car());
        car.engine.blown=!impact;car.drag_totalled=impact;
        need(last.simulate({},error)&&last.commit(error),error);
        const auto& row=t.racers[0];
        need(row.position==1&&row.status==(impact?RacerStatus::totalled:RacerStatus::blown_engine)&&
             !row.finish_valid&&!session.player_won()&&!session.style().item(13).total,
             "last surviving drag racer earned a victory after retiring");
    }
    need(angles[0]!=angles[1],"left and right drag pad inputs produce identical road steering");
    if(event==9&&round==0) {
        need(!grid.traffic.empty(),"real drag traffic model set absent");
        const auto& traffic=grid.traffic.front();
        for(float closing:{10.F,200.F}) {
            auto a=run.session().car(),b=a;
            a.position={};b.position={4,.1,.1};a.orientation=b.orientation={1,0,0,0};
            a.velocity={closing*.5F,0,0};b.velocity={-closing*.5F,0,0};
            a.rigid_body_ready=b.rigid_body_ready=false;
            a.collision_state=b.collision_state=0;a.drag_totalled=b.drag_totalled=false;
            a.published_support=b.published_support=4;
            ContactRecord record;std::uint32_t seed=12345;
            RaceContactContext context{record,seed,10000};context.drag=true;context.physical_selectors={{1,3}};
            RacePairContact hit;
            need(resolve_race_pair(a,human->placement_spec,race_contact_box(human->hull),
                 b,traffic.placement_spec,race_contact_box(traffic.hull),hit,nullptr,&context),"real drag traffic contact refused");
            std::cout<<"DRAG_TRAFFIC closing="<<closing<<" applied="<<hit.applied<<" totalled="<<a.drag_totalled<<std::endl;
            need(hit.applied&&!b.drag_totalled&&a.drag_totalled==(closing==200),
                 "traffic current-hit latch/selector binding incorrect");
            if(a.drag_totalled)need(a.engine.heat==1.5F,"traffic drag failure lost heat");
        }
        RaceHudAtlas hud;need(load_race_hud_atlas(root,hud,error,false,true,false,unsigned(grid.setup->race.track)),error);
        need(load_race_drag_hud(root,"CIVIC",run.session().spec().handling,hud,error),error);
        for(unsigned char c:std::string_view("KM/H"))
            need(hud.lap_fonts[1][c].width>0&&hud.lap_fonts[1][c].advance>0,
                "metric drag speed label has all authored glyphs");
        need(hud.drag_failure_labels[0]=="Blown Engine"&&hud.drag_failure_labels[1]=="Totaled!",
             "original drag failure labels absent: ["+hud.drag_failure_labels[0]+"]["+hud.drag_failure_labels[1]+"]");
        for(const auto& label:hud.drag_failure_labels)for(unsigned char c:label)
            need(c==' '||hud.lap_fonts[1][c].width>0,"drag failure glyph absent");
        RaceHudFrame frame;append_race_over(hud,1,1280,720,frame,hud.drag_failure_labels[1]);
        need(frame.quads>1,"totalled HUD message did not draw");
        const auto winner=drag_finish_message(hud,1,120321);
        need(winner=="Winner!\nYOUR TIME:   30.08  "&&
             drag_finish_message(hud,2,240320)=="You Finished Second!\nYOUR TIME: 1:00.08  "&&
             drag_finish_message(hud,3,6797)=="You Finished Third!\nYOUR TIME:    1.69  "&&
             drag_finish_message(hud,4,466800)=="Last Place\nYOUR TIME: 1:56.70  ",
             "original finish messages and 586580 compact time format");
        unsigned glyph_count=0;
        for(const unsigned char c:winner)if(c!=' '&&c!='\n') {
            need(hud.lap_fonts[1][c].width>0,"drag finish glyph absent: "+std::string(1,char(c)));
            ++glyph_count;
        }
        // Original4F4790 submits spaces as zero-height quads. Count ink,
        // retain both lines and verify their separate vertical placement.
        build_race_over_frame(hud,1,1280,720,frame,winner);
        unsigned ink=0,first_line=0,second_line=0;
        float first_bottom=-1e9F,second_top=1e9F;
        for(unsigned q=1;q<frame.quads;++q) {
            const auto& a=frame.vertices[q*4];const auto& b=frame.vertices[q*4+2];
            if(b.px==a.px||b.py==a.py)continue;
            ++ink;
            if(q<=7){++first_line;first_bottom=std::max(first_bottom,b.py);}
            else {++second_line;second_top=std::min(second_top,a.py);}
        }
        need(ink==glyph_count&&first_line==7&&second_line==glyph_count-7&&second_top>first_bottom,
             "both drag finish lines must retain every ink glyph on separate lines");
        RaceRacerTiming terminal;terminal.status=RacerStatus::normal_completion;terminal.position=1;
        terminal.finish_valid=true;terminal.finish_ticks=104320;
        const auto native_message=race_over_message(terminal,true,hud);
        build_race_over_frame(hud,1,1280,720,frame,native_message);
        bool native=false;
        for(const auto& row:kNativeRaceOverModes)if(row.mode==1&&row.text&&row.tick==1200&&native_message==row.message) {
            float left=1e9F,right=-1e9F,top=1e9F,bottom=-1e9F;
            for(unsigned q=1;q<frame.quads;++q)for(unsigned v=0;v<4;++v) {
                const auto& p=frame.vertices[q*4+v];left=std::min(left,p.px);right=std::max(right,p.px);
                top=std::min(top,p.py);bottom=std::max(bottom,p.py);
            }
            need(std::abs(left-(160+row.left*1.5F))<.025F&&std::abs(right-(160+row.right*1.5F))<.025F&&
                 std::abs(top-row.top*1.5F)<.025F&&std::abs(bottom-row.bottom*1.5F)<.025F,
                 "real terminal HUD two-line bounds must match original mode-specific FEng output");
            native=true;
        }
        need(native,"original two-line terminal fixture must be exercised");
        auto& race=const_cast<RaceSession&>(run.session());
        RaceWorldContactProbe::nitrous(race,8000,8000);
        const auto bars=[&](std::uint32_t charge) {
            RaceWorldContactProbe::nitrous(race,8000,charge);
            RaceHudFrame panel;
            build_race_hud_frame(race,hud,1280,720,panel);
            unsigned visible=0;
            for(unsigned i=0;i<panel.quads;++i) {
                const auto& v=panel.vertices[i*4];
                if(v.color[0]==0&&v.color[1]==255&&v.color[2]==0&&v.color[3])++visible;
            }
            return visible;
        };
        need(bars(8000)==6&&bars(6000)==5&&bars(0)==0,
             "drag must use six bars on the two-second nitrous package");
    }
    std::cout<<"PASS retail drag human and rival paths published"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;return 1;}}
