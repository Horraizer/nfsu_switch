#include "nfsu/intro_grid.h"
#include "nfsu/start_crowd.h"
#include "nfsu/race_run.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/arg_path.h"
#include "nfsu/ai_traffic_action.h"
#include "nfsu/race_random.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace nfsu;
namespace {
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
}
// GNDE69 input intervals in 1/3600 s, captured on WorldTime writes.
// No emulated positions, gear changes or random states are fed to the run.
void check_road_clock(RaceRun& run) {
    constexpr unsigned intervals[]={
        180,71,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,
        61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,
        60,61,61,61,61,61,61,60,61,61,61,61,61,60,62,60,61,61,61,61,61,60,
        61,61,61,61,61,60,61,61,61,61,61,61,61,61,60,61,61,61,61,60,61,61,
        61,61,61,61,60,61,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,
        61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,62,60,61,61,61,61,
        61,60,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,
        61,61,61,61,74,60,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,
        61,61,61,61,61,60,61,61,61,61,61,61,61,60,61,61,61,61,60,61,61,61,
        61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,
        61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,
        61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,
        60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,
        61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,
        60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,
        61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,62,60,61,61,61,
        61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,
        61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,61,
        61,60,61,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,
        61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,
        61,61,60,61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,
        61,61,61,61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,
        61,61,60,61,61,61,61,61,60,61,61,61,61,61,61,60,61,61,61,62,60,61,
        61,60,61,61,61,61,61,61,60,61,126,124,126,124,123,122,124,124,122,122,125,124,
        126,
    };
    auto& session=run.session();
    require(session.set_loading_elapsed_us(2699000),"clock fixture needs an authored road scene");
    GamepadFrame pad;pad.pads[0].connected=true;
    std::string error;
    unsigned tick=0;
    for(unsigned dt:intervals) {
        const auto prior=session.timing().stage;
        auto random=session.world_random_state();
        const auto position=session.traffic()->actors().at(0).car.position;
        require(run.simulate_frame(pad,float(dt)/3600.F,error)&&run.commit(error),error);
        if(tick==158)require(session.start_cinematic(),"incorrect first parked step");
        if(tick==173||tick==175) {
            const auto& p=session.traffic()->actors().at(0).car.position;
            require(prior==RaceStage::prerace&&session.start_cinematic()&&
                    position.x==p.x&&position.y==p.y&&position.z==p.z,"car moved during intro");
            require(session.world_random_state()==(tick==173?1588182068U:1355625831U),
                    "intersection action missing during intro");
        }
        // Audio has its own opportunity to consume randomness before release.
        // Test relative draw counts here, even when no mixer is attached.
        if(tick>=526) {
            const unsigned draws=tick==526?4U:tick==527?2U:0U;
            for(unsigned j=0;j<draws;++j)race_random_index(random,1);
            require(session.world_random_state()==random,"wrong gearbox reconstruction order");
            require(session.physical_selector()==1&&
                session.rival(0).physical_selector()==(tick==526?3U:1U),
                "incorrect release selector");
            require(tick==526?session.start_cinematic():session.timing().countdown_start_ticks==40681,
                    "release must precede the countdown");
        }
        if(tick==526) {
            const auto elapsed=session.start_scene_ticks();
            require(session.skip_start_cinematic()&&session.start_scene_ticks()==elapsed,
                    "late skip rewound released road actors");
        }
        ++tick;
    }
    require(tick==529,"incomplete input sequence");
    const auto& route=session.course().route;
    require(route.point_to_point&&route.laps==1&&route.event_laps==2,
            "sprint lost the setup lap count for AI timing");
    // 45AE10 asks the traffic strategy before reusing a Driver path.
    // 577FD0 selects a fresh path even when the road has not changed.
    // A retained prefix would leave the old trim cursor in the action.
    unsigned refreshed=0,nearest_starts=0;
    for(unsigned frame=0;frame<360;++frame) {
        require(run.simulate_frame(pad,1./60.,error)&&run.commit(error),error);
        for(const auto& actor:session.traffic()->actors()) {
            if(!actor.active||actor.action_owner.current.kind!=8)continue;
            const auto& path=actor.published_path;
            if(path.path.count<2)continue;
            require(path.cursor==0,"traffic carried the previous Driver cursor into a new plan");
            const auto& near=actor.neighbors;
            require(near.self_index>=0,"traffic plan has no self entry");
            const auto& chain=actor.road.chain;
            const auto cell=near.entries[unsigned(near.self_index)].cell;
            require(cell<chain.count,"traffic plan starts outside its road chain");
            // The forward predicate may reject a candidate. Look for a
            // positive witness where starting at projection+1 skips it.
            if(cell+1==actor.location.cell&&cell+2<chain.count) {
                const auto& next=chain.cells[cell+1];
                if(path.route[0]==next.point.route_index&&path.point[0]==next.point_index)++nearest_starts;
            }
            ++refreshed;
        }
    }
    require(nearest_starts>0,"no traffic plan started from the nearest cell before the projection");
    require(refreshed>0,"no active traffic plan at the start");
    DriveControls controls;
    controls.update(pad);
    for(int byte=0;byte<256;++byte) {
        const double direction=byte==255?1.:(byte-128)/128.;
        pad.pads[0].axes[0]=static_cast<int>(std::lround(27000*direction))+
            (direction==0?0:direction<0?-3000:3000);
        controls.update(pad);
        const auto input=controls.step(0,kVehicleGearFirst,VehicleGearbox::automatic,true);
        require(input.steer==-direction,"centered steering byte did not round trip");
    }
}
int main(int argc,char** argv) {try {
    require(argc>=3&&argc<=5,"expected retail root, case and optional traffic mode and round");
    const auto root=argument_path(argv[1]);
    const unsigned selection=unsigned(std::stoul(argv[2]));
    const std::string option=argc>=4?argv[3]:"";
    const bool fallback_start=option=="fallback-start";
    const bool retry=option=="retry";
    const bool clock_check=option=="clock-start";
    const bool reference=option=="reference-start"||clock_check;
    const bool ordinary_start=option=="ordinary-start"||retry||reference;
    const bool reference_road=reference&&(selection==5||selection==12||selection==78);
    const bool start_only=fallback_start||ordinary_start;
    const bool traffic_enabled=start_only||option=="traffic";
    require(argc==3||traffic_enabled,"unknown traffic option");
    require(ordinary_start||(fallback_start?(selection==70||selection==80||selection==98):selection<3),
            "invalid traffic case");
    const unsigned event=start_only?selection:9;
    const unsigned round=start_only?(argc==5?unsigned(std::stoul(argv[4])):0):selection;
    require(argc<5||ordinary_start||(fallback_start&&event==80&&(round==1||round==3)),
            "invalid startup round");
    IntroGrid grid;std::string error;
    if(reference) {
        require((reference_road||event==11||event==29||event==70)&&!round,"unknown traffic reference");
        const VehicleUpgradeLevels levels=event==5?VehicleUpgradeLevels{0,0,0,0,0,0,0,0,0,1,1}:
            (event==11||event==12)?VehicleUpgradeLevels{0,0,1,1,0,1,1,1,1,1,1}:
            event==29?VehicleUpgradeLevels{1,1,1,1,1,1,1,1,1,1,1}:VehicleUpgradeLevels{2,2,3,2,2,2,3,3,2,1,1};
        TournamentTrafficRoster roster{};
        require(load_race_grid(root,event,"CIVIC",2,grid,error,&levels,nullptr,round,
            GridPlayerVisuals::load_with_scene,nullptr,std::nullopt,480073511U,&roster),error);
        require(bool(grid.startup_random),"missing race seed");
    } else require(load_race_grid(root,event,"CIVIC",2,grid,error,nullptr,nullptr,round),error);
    const IntroGridActor* human=nullptr;std::vector<RaceRivalSetup> rivals;std::array<int,3> contexts{};
    for(const auto& actor:grid.actors) {
        if(actor.config.role==Event0Role::opponent) {
            require(rivals.size()<3,"unexpected rival count");
            contexts[rivals.size()]=actor.config.selected_context;
            rivals.push_back({actor.placement_spec,actor.pose,actor.hull,actor.config.event_label,
                actor.assets.car_type_name,actor.config.ai_mode,actor.config.config_id});
        }else human=&actor;
    }
    require(human&&(start_only?rivals.size()+1==grid.setup->racer_count:rivals.size()==3),
            "missing authored start grid");
    RaceRun run;require(run.set_event(event,error,round)&&run.set_car("CIVIC",error)&&run.set_difficulty(2,error),error);
    require(run.set_intro_grid(human->pose,human->hull,rivals,contexts,error,human->config.final_grid),error);
    // Human is deliberately idle. Empty-pool cases isolate closures;
    // pool cases also exercise real spawn admission and neighbor metadata.
    std::vector<RaceTrafficSetup> traffic;
    if(traffic_enabled)for(const auto& actor:grid.traffic)
        traffic.push_back({actor.placement_spec,actor.hull,actor.assets.car_type_name,unsigned(actor.assets.car_type)});
    if(reference) {
        require(run.set_intro_traffic(traffic,error,grid.startup_random->before_world),error);
        require(bool(human->config.performance),"missing reference performance");
        require(run.set_performance_levels(*human->config.performance,error),error);
    } else require(run.set_intro_traffic(traffic,error),error);
    TrackSlice track;
    require(load_track_slice(posix_file_system(),root,track,error,nullptr,nullptr,event,false,round),error);
    StartCrowd camera;
    RaceRun::RoadSceneLoader loader{posix_file_system(),[&](unsigned id,RaceStartClock& clock,std::string& why){
        SupportedRaceSelection race;
        return supported_race_selection(event,round,race)&&
            camera.load_camera(posix_file_system(),root,id,race.region,clock,why);
    }};
    require(run.start(root,track,error,nullptr,{},reference_road?&loader:nullptr,retry),error);
    if(clock_check) {
        check_road_clock(run);
        std::cout<<"PASS road intro clock, traffic decisions and steering bytes\n";
        return 0;
    }
    const bool check_grid=traffic_enabled;
    const auto active_count=[](const RaceTraffic& owner) {
        const auto& cars=owner.actors();
        return std::count_if(cars.begin(),cars.end(),[](const RaceTrafficActor& car){return car.active;});
    };
    if(check_grid)require(run.session().traffic()!=nullptr,"authored traffic pool unavailable");
    const auto initial_count=check_grid?active_count(*run.session().traffic()):0;
    if(check_grid)require(initial_count>=(start_only?1:2),"traffic must already be placed before countdown");
    if(check_grid)for(const auto& car:run.session().traffic()->actors())if(car.active)
        require(car.target_speed==0,"drag grid published speed before driver update");
    if(reference) {
        // PC 598BF0/5991A0/598C80 at the same world seed. Matched by
        // model and first published world position on GameCube GNDE69.
        struct Slot { unsigned model,route,point,lane; int crossing; };
        const std::vector<Slot> wanted=event==5?std::vector<Slot>{
            {27,23,22,1,-1},{28,21,15,1,-1},{31,34,56,7,-1},
            {23,35,65,6,-1},{24,35,75,7,-1},{21,34,65,6,-1}}:event==12?std::vector<Slot>{
            {27,32,30,1,-1},{28,41,10,1,-1},{31,40,19,1,-1},{23,32,83,6,-1},
            {24,32,39,0,-1},{21,43,11,1,-1},{24,42,24,0,-1},{21,34,74,7,-1},
            {28,34,42,6,-1},{28,38,11,0,-1},{28,34,32,7,-1},{31,45,13,1,-1}}:event==11?std::vector<Slot>{
            {27,2,0,3,-1},{28,2,6,2,-1},{31,2,9,3,-1},{23,2,15,1,-1},
            {24,2,12,3,-1},{21,2,23,1,-1},{24,2,26,2,-1},{21,2,29,0,-1},
            {28,2,34,3,-1},{28,3,26,3,-1},{28,3,29,3,-1},{31,2,37,0,-1},
            {27,2,40,1,-1},{28,3,37,0,-1}}:event==29?std::vector<Slot>{
            {27,20,0,0,-1},{28,24,10,1,-1},{31,24,2,1,-1},{23,21,21,1,-1},
            {24,23,16,0,-1},{21,23,12,0,-1},{24,21,16,1,-1},{21,103,11,0,0},{28,106,13,7,2}}:
            event==78?std::vector<Slot>{
            {27,102,17,7,2},{28,100,19,0,0},{31,101,15,1,1},{23,102,21,7,2},
            {24,1,87,6,-1},{21,18,51,7,-1},{24,6,8,8,-1},{21,1,99,2,-1},
            {28,23,45,0,-1},{28,18,35,1,-1},{28,25,7,0,-1},{31,18,41,7,-1}}:
            std::vector<Slot>{{27,113,7,0,1},{28,112,11,7,0},{31,114,10,6,2}};
        const auto& cars=run.session().traffic()->actors();
        require(cars.size()==(event==5?6U:event==11?14U:12U)&&std::size_t(initial_count)==wanted.size(),
                "traffic pool or accepted grid size changed");
        for(unsigned i=0;i<cars.size();++i) {
            const auto& car=cars[i];
            if(i>=wanted.size()) {
                require(!car.active&&!car.registration,"rejected placement became active");
                continue;
            }
            const auto& pin=wanted[i];
            require(car.active&&car.registration==i+1&&car.setup.car_type==pin.model&&
                    unsigned(car.cursor.route)==pin.route&&unsigned(car.cursor.point)==pin.point&&
                    unsigned(car.lane)==pin.lane&&car.authored_placement==pin.crossing,
                    "wrong initial traffic at slot "+std::to_string(i));
        }
        require(run.session().timing().stage==RaceStage::none,"missing live traffic lead-in");
    }
    if(retry) {
        auto& session=run.session();
        const auto& cars=session.traffic()->actors();
        std::vector<VehicleVec3> initial;
        for(const auto& car:cars)initial.push_back(car.car.position);
        unsigned held=0,live=0;
        bool target_resumed=false;
        for(unsigned frame=0;frame<600;++frame) {
            GamepadFrame pad;pad.pads[0].connected=true;
            require(run.simulate(pad,error)&&run.commit(error),error);
            const bool parked=race_car_held(session.timing());
            if(parked)++held;else ++live;
            unsigned moved=0;
            for(unsigned i=0;i<cars.size();++i)if(cars[i].active) {
                if(parked)require(cars[i].target_speed==0,"held retry advanced traffic controller");
                else if(cars[i].target_speed>0)target_resumed=true;
                const auto& p=cars[i].car.position;
                if(std::hypot(p.x-initial[i].x,p.y-initial[i].y)>.001)++moved;
            }
            if(parked)require(!moved&&active_count(*session.traffic())==initial_count&&
                session.traffic()->spawns==std::uint64_t(initial_count),"traffic changed before retry GO");
            if(live==60) {
                require(target_resumed,"retry traffic never received a driver speed after GO");
                // 34035 GO minus release spans 88, 113 and 113 scene frames
                // for these seeded grids. The HUD samples at 60 Hz.
                if(event==9||event==80) {
                    const unsigned frames=event==9&&!round?88U:113U;
                    require(held==2*frames||held+1==2*frames,"drag countdown lost its scene clock");
                }
                if(event==80)require(active_count(*session.traffic())==initial_count&&
                    session.traffic()->spawns==std::uint64_t(initial_count),"recycled before start scene ended");
                require(held>0&&moved>0,"retry needs a hold and moving traffic after GO");
                // Drive into a live traffic body before the original post-GO
                // camera tail would expire. A retry has no opening cut.
                const auto hit=std::find_if(cars.begin(),cars.end(),[](const auto& c){return c.active;});
                require(hit!=cars.end(),"no live traffic for retry contact");
                const auto before=hit->contacts;
                auto& player=const_cast<VehicleState&>(session.car());
                player.orientation=hit->car.orientation;
                const auto& q=player.orientation;
                const VehicleVec3 f{1-2*(q.y*q.y+q.z*q.z),2*(q.x*q.y+q.w*q.z),2*(q.x*q.z-q.w*q.y)};
                const auto p=hit->car.position;
                player.position={p.x-4*f.x,p.y-4*f.y,p.z-4*f.z};
                player.velocity={f.x*45,f.y*45,f.z*45};
                player.rigid_body_ready=false;
                player.body_rest_state=0;
                for(unsigned k=0;k<4&&hit->contacts==before;++k)
                    require(run.simulate(pad,error)&&run.commit(error),error);
                require(hit->contacts>before&&hit->pair_history[0].valid,"retry discarded player traffic contact");
                std::cout<<"PASS restart event "<<event<<" round "<<round<<" held "<<held
                         <<" frames, moving after GO "<<moved<<'\n';
                return 0;
            }
        }
        throw std::runtime_error("retry did not release");
    }
    if(fallback_start) {
        const auto& session=run.session();
        const auto& cars=session.traffic()->actors();
        unsigned registered=0;
        for(const auto& car:cars) {
            if(car.active)require(car.registration==++registered,"non-contiguous initial traffic order");
            else require(!car.registration&&!car.relocation_pending,"failed placement entered the recycle queue");
        }
        require(registered>0&&registered<cars.size(),"fallback test needs rejected slots");
        const float spacing=grid.setup->track.traffic_start_spacing[unsigned(grid.setup->race.direction)];
        const auto separated=[&](const VehicleState& a,const VehicleState& b) {
            return std::hypot(a.position.x-b.position.x,a.position.y-b.position.y)>=spacing;
        };
        for(unsigned i=0;i<cars.size();++i)if(cars[i].active) {
            require(separated(cars[i].car,session.car()),"fallback traffic overlaps the player");
            for(unsigned j=0;j<session.rival_count();++j)
                require(separated(cars[i].car,session.rival(j).car()),"fallback traffic overlaps a rival");
            for(unsigned j=0;j<i;++j)if(cars[j].active)
                require(separated(cars[i].car,cars[j].car),"fallback traffic violates initial spacing");
        }
    }
    if(start_only) {
        const auto& session=run.session();
        for(unsigned frame=0;frame<(reference_road?1200U:540U);++frame) {
            GamepadFrame pad;pad.pads[0].connected=true;
            const auto previous=session.timing().stage;
            auto random=run.session().world_random_state();
            require(run.simulate(pad,error)&&run.commit(error),error);
            if(reference&&event==29&&previous==RaceStage::none&&session.timing().stage==RaceStage::countdown) {
                // GC 80087BD8 -> 80076F5C/7C. Two neutral gearbox draws for
                // each occupied rank, before any later crossing decisions.
                unsigned rival=0;
                for(unsigned rank=1;rank<=session.rival_count()+1;++rank) {
                    const auto& state=rank==human->config.final_grid?session.car():session.rival(rival++).car();
                    race_random_index(random,1);
                    race_random_index(random,1);
                    require(state.transmission.rng_state==random,"missing drag release gearbox draw");
                }
            }
            if(reference&&session.timing().stage==RaceStage::countdown)
                require(session.timing().countdown_start_ticks>=kRaceWorldStartTicks+2*kRaceTicksPerSecond,
                        "skipped the moving world before countdown");
            if(session.timing().stage!=RaceStage::racing)continue;
            const auto& traffic_owner=*session.traffic();
            const auto at_go=active_count(traffic_owner);
            require(at_go>0,"no staged traffic survived to GO");
            if(reference&&event==12) {
                const auto& parked=traffic_owner.actors().at(6);
                require(at_go==initial_count&&parked.active&&parked.activations==1&&
                        parked.relocation_pending&&std::abs(parked.car.position.x-1160.F)<3,
                        "registered mover was lost or respawned before GO");
            }
            if(reference&&event==78) {
                // GNDE69: the car leaves the end of road 23 without a wall
                // hit and resumes on road 18. This is not a new spawn.
                const auto& recovered=traffic_owner.actors().at(8);
                const auto& p=recovered.car.position;
                require(recovered.active&&!recovered.crash_stop&&!recovered.impacted&&
                        recovered.cursor.route==18&&recovered.activations==2&&
                        traffic_owner.spawns==std::uint64_t(initial_count)&&
                        std::hypot(p.x+176.216,p.y+913.906)<5.,
                        "traffic failed to recover onto the retained road before GO");
            }
            if(reference&&event==29) {
                // GNDE69 slot 54 is at X=99.24 at GO. A controller using
                // feeder 23 instead of the upcoming road 24 brakes at X=42.
                const auto& feeder=traffic_owner.actors().at(4);
                require(feeder.active&&std::abs(feeder.car.position.x-99.24)<8.,
                        "traffic stopped at the feeder instead of using the junction road");
                // The next car sees the same lane over 60 m ahead. A
                // stop query with the avoidance search range gives it
                // zero time to impact even at this non-closing gap.
                const auto& follower=traffic_owner.actors().at(5);
                require(follower.active&&feeder.car.position.x-follower.car.position.x>60.&&
                        follower.target_speed>18.F&&follower.car.owner_speeds.magnitude>18.F,
                        "stop controller braked for distant same-lane traffic");
            }
            if(fallback_start)require(at_go==initial_count,"drag fallback field changed before GO");
            require(std::uint64_t(initial_count)==traffic_owner.spawns,"recycler ran during the start grid");
            std::cout<<"PASS start event "<<event<<" round "<<round<<" with "<<initial_count
                     <<" staged and "<<at_go<<" active at GO"<<'\n';
            return 0;
        }
        throw std::runtime_error("traffic startup check never reached GO");
    }
    bool checked_go=false;
    std::vector<unsigned char> road_image;RacingLineTrack roads;
    const auto raw_road=load_race_route_track(root/"Tracks"/grid.course.name,road_image);
    require(raw_road.ok()&&parse_racing_line_image(road_image.data(),road_image.size(),{},roads),
            "raw traffic spawn admission input unavailable");
    std::vector<std::uint64_t> admitted_epochs(grid.traffic.size());
    if(traffic_enabled) {
        const auto read_word=[](const unsigned char* bytes) {
            return unsigned(bytes[0])|(unsigned(bytes[1])<<8);
        };
        const auto read_dword=[&](const unsigned char* bytes) {
            return read_word(bytes)|(read_word(bytes+2)<<16);
        };
        std::array<bool,kRouteMaxIndex+1> fallback_roads{};
        for(std::size_t offset=0;offset+8<=road_image.size();) {
            const auto id=read_dword(road_image.data()+offset);
            const auto size=read_dword(road_image.data()+offset+4);
            offset+=8;
            require(size<=road_image.size()-offset,"invalid traffic road chunk length");
            if(id==0x34124) {
                require(size%0x108==0,"invalid authored fallback road chunk");
                for(std::size_t pos=offset;pos<offset+size;pos+=0x108) {
                    const auto road=read_dword(road_image.data()+pos);
                    if(road<fallback_roads.size())fallback_roads[road]=true;
                }
            }
            offset+=size;
        }
        const auto& cars=run.session().traffic()->actors();
        for(std::size_t i=0;i<cars.size();++i)if(cars[i].active&&cars[i].cursor.route>=99) {
            const auto& car=cars[i];
            require(unsigned(car.cursor.route)<fallback_roads.size()&&fallback_roads[car.cursor.route],
                    "staged fallback traffic must use an authored fallback road");
            const auto* road=roads.find(car.cursor.route);
            require(road&&car.cursor.point<road->points.size()&&
                    ai_traffic_spawn_point_allowed(road->points[car.cursor.point].unknown_84,car.lane<6),
                    "staged fallback traffic must use an allowed authored point");
            admitted_epochs[i]=car.activations;
        }
    }
    bool completed=false,staged_traffic=false,staged_motion=false;
    std::vector<VehicleVec3> held_positions;
    std::vector<std::uint64_t> held_epochs;
    for(unsigned frame=0;frame<4200;++frame) {
        GamepadFrame pad;pad.pads[0].connected=true;
        require(run.simulate(pad,error),error);
        const auto& race=run.session();completed=true;
        if(check_grid&&!checked_go&&race.timing().stage==RaceStage::racing) {
            require(active_count(*race.traffic())==initial_count,"drag grid traffic was removed during countdown");
            checked_go=true;
        }
        if(traffic_enabled&&race.traffic()) {
            const auto& cars=race.traffic()->actors();
            for(std::size_t i=0;i<cars.size();++i)if(cars[i].active&&admitted_epochs[i]!=cars[i].activations) {
                const auto& car=cars[i];const auto* route=roads.find(car.cursor.route);
                require(route&&car.cursor.point<route->points.size(),"spawn point exists in authored road");
                require(ai_traffic_spawn_point_allowed(route->points[car.cursor.point].unknown_84,car.lane<6),
                        "header-enabled race-only lane must not admit a traffic activation");
                require(route->index>=0&&route->index<99,"drag spawns use original599B20 table range");
                require(ai_traffic_drag_spawn_margin(car.cursor.point,unsigned(route->points.size()),car.lane<6),
                        "drag spawns retain native authored endpoint margin");
                admitted_epochs[i]=car.activations;
            }
        }
        if(traffic_enabled&&race_car_held(race.timing())&&race.traffic()) {
            const auto& cars=race.traffic()->actors();
            held_positions.resize(cars.size());held_epochs.resize(cars.size());
            for(std::size_t i=0;i<cars.size();++i)if(cars[i].active) {
                const auto& car=cars[i];staged_traffic=true;
                const auto& old=held_positions[i];const auto& now=car.car.position;
                if(held_epochs[i]==car.activations&&
                   (std::abs(old.x-now.x)>.001||std::abs(old.y-now.y)>.001))staged_motion=true;
                held_positions[i]=now;held_epochs[i]=car.activations;
            }
        }
        for(unsigned i=0;i<3;++i) {
            const auto status=race.timing().racers[i+1].status;
            //465D00 can legitimately total a selector1 drag rival too;
            //the original recording confirms all three use selector1.
            //No-traffic cases retain the strict three-finish path witness.
            const bool native_crash=traffic_enabled&&status==RacerStatus::totalled&&
                race.rival(i).car().drag_totalled;
            if(status!=RacerStatus::not_finished&&status!=RacerStatus::normal_completion&&!native_crash) {
                const auto& p=race.rival(i).car().position;
                std::cerr<<"FAIL rival="<<i<<" status="<<unsigned(status)<<" frame="<<frame
                    <<" position="<<p.x<<','<<p.y<<','<<p.z<<'\n';
                throw std::runtime_error("rival failed in fixed tournament path regression");
            }
            completed&=status==RacerStatus::normal_completion||native_crash;
        }
        require(run.commit(error),error);
        if(completed)break;
    }
    require(completed,"not all rivals reached the finish");
    require(!check_grid||checked_go,"drag traffic grid check never reached GO");
    if(traffic_enabled) {
        require(run.session().traffic()&&run.session().traffic()->spawns>0,"traffic regression spawned no cars");
        require(staged_traffic&&staged_motion,"native traffic must spawn and move before GO");
        unsigned finishers=0;
        for(unsigned i=0;i<3;++i)finishers+=run.session().timing().racers[i+1].status==RacerStatus::normal_completion?1U:0U;
        require(finishers>0,"traffic witness has no completed driving path");
    }
    std::cout<<"PASS tournament9 round "<<round<<": rival paths terminate with authored props, traffic="<<traffic_enabled<<'\n';
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
