#include "nfsu/arg_path.h"
#include "nfsu/intro_grid.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/race_run.h"
#include "nfsu/start_crowd.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace nfsu;
void check(bool ok,const std::string& message) {
    if(!ok)throw std::runtime_error(message);
}
void check_raw_search(const std::filesystem::path& root,unsigned number,int direction,
                      int traffic,int expected_route,unsigned first_point) {
    const auto path=root/"Tracks"/track_bundle_file_name(number);
    std::vector<unsigned char> image;const auto course=load_race_route_track(path,image);
    RacingLineTrack track;std::vector<AiRoadEvent> events;std::string error;
    check(course.ok()&&parse_racing_line_image(image.data(),image.size(),{},track),"read seed track");
    const auto u32=[](const unsigned char* p) {
        return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
    };
    for(std::size_t pos=0;pos+8<=image.size();) {
        const auto id=u32(&image[pos]),size=u32(&image[pos+4]);pos+=8;
        check(size<=image.size()-pos,"seed track chunk exceeds image");
        if(id==0x34122)check(ai_road_events(&image[pos],size,events),"read seed events");
        pos+=size;
    }
    check(!events.empty()&&ai_road_initialize(course,track,events,error)&&ai_road_orient(track,direction),error);
    TrackPathSpline spline;check(build_track_path_spline(course,false,spline,error),error);
    std::array<bool,128> reverse{};for(const auto& route:track.routes)reverse[route.index]=route.reverse;
    for(bool permute:{false,true}) {
        if(permute)std::reverse(track.routes.begin(),track.routes.end());
        const auto* source=track.find(static_cast<std::int16_t>(traffic));
        check(source&&source->kind==RouteKind::traffic&&source->points.size()>=2,"original traffic witnesses absent");
        AiRoadContext ctx;AiRoadPolicy policy;std::uint32_t rng=12345;
        for(unsigned i=0;i<2;++i) {
            const auto& p=source->points[i];
            AiRoadContextInput input;input.controller_kind=1;input.ride_category=1;input.body_width=1;
            input.initial_horizon=input.retained_horizon=50;input.back_margin=24;input.closed_length=spline.path_length;
            input.selection.position={p.position[0],p.position[1],p.height};input.selection.progress=p.path_distance;
            AiRoadPolicyInput real;real.policy=AiRoadDecisionPolicy::human;real.direction=direction;real.role=1;
            // New controller, then loss of its compact chain with +2C retained.
            ctx.chain={};AiRoadContextResult result;
            check(ai_road_update_context(track,events,reverse,input,real,policy,rng,ctx,result)&&result.reselected&&
                  ctx.selected&&ctx.human_seed.route==expected_route&&ctx.human_seed.point==first_point+i&&
                  ctx.road.route==expected_route&&ctx.road.point==first_point+i&&rng==12345,
                  "RealController raw search diverged at track "+std::to_string(number)+" point "+std::to_string(i));
        }
    }
}
void check_release(RaceRun& run,unsigned round,AiRoadCursor grid) {
    // A real 60 Hz world and a digital accelerator throughout. The archived
    // owner's analog tape is a separate replay; no body poses are supplied.
    const auto gas=gamepad_button_bit(GamepadButton::trigger_right);
    const int go=run.session().timing().go_ticks;
    bool moved_with_seed=false,stadium_junction=false;
    for(unsigned i=0;run.session().timing().now_ticks-go<40000;++i) {
        std::string error;
        check(run.simulate(race_input_frame({1,gas,0},i),error)&&run.commit(error),error);
        const auto* road=run.human_road_context();
        if(!road||!road->selected||!road->chain.count)continue;
        const auto& first=road->chain.cells[0];
        check(first.point.route_index==road->road.route&&first.point_index==road->road.point,
              "retained cells behind the published RealController road");
        if(road->human_seed.route==grid.route&&road->human_seed.point==grid.point&&
           road->road.route==grid.route&&road->road.point!=grid.point)moved_with_seed=true;
        if(round==2&&road->human_direction==0)for(unsigned k=1;k<road->chain.count;++k) {
            const auto& from=road->chain.cells[k-1];const auto& to=road->chain.cells[k];
            if(from.point.route_index==25&&from.point_index==65) {
                // File-order events 2 (type 4) and 4 (type 2) at 25/65.
                check(to.point.route_index==27,"human took the rival's random Stadium fork");
                stadium_junction=true;
            }
        }
    }
    check(moved_with_seed,"the raw +2C seed did not survive an admitted change of +48/+4C");
    if(round==2)check(stadium_junction,"RSX did not reach the authored Stadium fork");
    std::cout<<"PASS release round="<<round+1<<" split_seed="<<moved_with_seed<<" stadium_fork="<<stadium_junction<<'\n';
}
void check_round(const std::filesystem::path& root,unsigned round) {
    std::string error;
    SupportedRaceSelection select;
    check(supported_race_selection(69,round,select),"unsupported round");
    VehicleUpgradeLevels levels{2,2,3,2,2,2,3,3,2,2,2};
    IntroGrid grid;
    check(load_race_grid(root,69,"RSX",2,grid,error,&levels,nullptr,round,
        GridPlayerVisuals::load_with_scene,nullptr,std::nullopt,12345U),error);
    std::vector<RaceRivalSetup> rivals;
    std::array<int,3> contexts{};
    const IntroGridActor* human=nullptr;
    for(const auto& actor:grid.actors) {
        if(actor.config.role==Event0Role::human){human=&actor;continue;}
        contexts.at(rivals.size())=actor.config.selected_context;
        rivals.push_back({actor.placement_spec,actor.pose,actor.hull,actor.config.event_label,
            actor.config.visual.car,actor.config.ai_mode,actor.config.config_id});
    }
    check(human&&rivals.size()==3&&grid.startup_random,"incomplete native grid");
    RaceRun run;
    check(run.set_event(69,error,round)&&run.set_car("RSX",error)&&run.set_difficulty(2,error),error);
    check(run.set_intro_grid(human->pose,human->hull,rivals,contexts,error,human->config.final_grid)&&
        run.set_performance_levels(*human->config.performance,error),error);
    std::vector<RaceTrafficSetup> traffic;
    for(const auto& a:grid.traffic)traffic.push_back({a.placement_spec,a.hull,a.assets.car_type_name,unsigned(a.assets.car_type)});
    check(run.set_intro_traffic(traffic,error,grid.startup_random->before_world),error);
    auto& files=posix_file_system();TrackSlice track;StartCrowd crowd;
    check(load_track_slice(files,root,track,error,nullptr,nullptr,69,false,round),error);
    if(round==2)for(unsigned restart=0;restart<2;++restart) {
        auto free=std::make_unique<RaceRun>();
        check(free->set_event(69,error,round)&&free->set_free_drive(true,error)&&
              free->set_car("RSX",error)&&free->set_intro_traffic(traffic,error)&&
              free->start(root,track,error),error);
        AiRoadCursor raw;
        check(free->session().traffic()&&!free->human_road_cursor(raw),
              "Free Run retained a controller road before its first update");
        check(free->simulate(race_input_frame({0,0,0},0),error)&&free->commit(error),error);
        const auto* context=free->human_road_context();
        check(context&&context->selected&&free->human_road_cursor(raw)&&
              raw.route==context->road.route&&raw.point==context->road.point,
              "Free Run lost the retained traffic reference");
    }
    RaceRun::RoadSceneLoader scene{files,[&](unsigned id,RaceStartClock& clock,std::string& why){
        return crowd.load_camera(files,root,id,select.region,clock,why);
    }};
    check(run.start(root,track,error,nullptr,{},&scene),error);
    // Original HumanDriver observations at the released grid in all three
    // owner runs. The scene can choose different countdown lengths.
    const std::array<AiRoadCursor,3> roads{{{1,28},{1,84},{25,42}}};
    unsigned countdown=0,prerace=0,samples=0;int timer=0;
    for(unsigned i=0;i<1500&&!run.session().timing().go_valid;++i) {
        check(run.simulate(race_input_frame({0,0,0},i),error)&&run.commit(error),error);
        const auto& session=run.session();const auto& timing=session.timing();
        if(timing.stage==RaceStage::prerace)++prerace;
        if(timing.stage==RaceStage::countdown||timing.go_valid) {
            ++countdown;
            timer-=int(float(session.world_frame_seconds())*4000.F+.5F);
            if(timer<0){timer=4000;++samples;}
        }
        const auto line=run.difficulty_line();
        check(line.find("history_samples="+std::to_string(samples)+" ")!=std::string::npos,
            "world flow/history edge round="+std::to_string(round+1)+" frame="+std::to_string(i)+" "+line);
        check(line.find("frames=0 ")!=std::string::npos,"rival planned before GO");
        if(timing.stage==RaceStage::countdown||timing.go_valid) {
            AiRoadCursor road;
            check(run.human_road_cursor(road)&&road.route==roads[round].route&&road.point==roads[round].point,
                "held-grid road mismatch round="+std::to_string(round+1)+" frame="+std::to_string(i)+
                " observed="+std::to_string(road.route)+"/"+std::to_string(road.point));
        }
    }
    check(run.session().timing().go_valid&&prerace>5&&countdown>60&&samples>=3,"missing held phases");
    std::cout<<"PASS round="<<round+1<<" road="<<roads[round].route<<"/"<<roads[round].point
        <<" countdown_steps="<<countdown<<" history_samples="<<samples<<" prerace_steps="<<prerace<<'\n';
    check_release(run,round,roads[round]);
    // Stop normally, then use the same select edge as the Switch Minus input.
    for(unsigned i=0;i<300&&run.session().car().owner_speeds.magnitude>10.F;++i)
        check(run.simulate(race_input_frame({1,gamepad_button_bit(GamepadButton::trigger_left),0},i+3000),error)&&run.commit(error),error);
    const auto before=run.session().telemetry().resets;
    check(run.session().car().owner_speeds.magnitude<11.F,"reset witness did not slow");
    check(run.simulate(race_input_frame({1,gamepad_button_bit(GamepadButton::select),0},4000),error)&&run.commit(error),error);
    const auto* selected=run.human_road_context();
    check(selected&&selected->selected&&selected->chain.count,"reset witness lost its road");
    const auto& point=selected->chain.cells[0].point;
    const auto& car=run.session().car();
    check(run.session().telemetry().resets==before+1&&
          std::abs(car.position.x-point.position[0])<.15&&std::abs(car.position.y-point.position[1])<.15&&
          std::abs(car.position.z-point.height)<2,"Minus missed the published controller road");
}
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    try {
        const auto root=nfsu::argument_path(argv[1]);
        check_raw_search(root,1005,1,100,11,25);
        check_raw_search(root,1002,0,106,29,57);
        for(unsigned round=0;round<3;++round)check_round(root,round);
    }
    catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
