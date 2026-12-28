#include "nfsu/start_crowd.h"
#include "nfsu/race_events.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/track_ground.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/intro_grid.h"
#include "nfsu/draw_execution.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using namespace nfsu;
void require(bool value,const std::string& error) {
    if(!value)throw std::runtime_error(error);
}
VehicleVec3 rotated(const VehicleQuat& q,const VehicleVec3& v) {
    const VehicleVec3 a{q.y*v.z-q.z*v.y,q.z*v.x-q.x*v.z,q.x*v.y-q.y*v.x};
    const VehicleVec3 b{q.y*a.z-q.z*a.y,q.z*a.x-q.x*a.z,q.x*a.y-q.y*a.x};
    return {v.x+2*(q.w*a.x+b.x),v.y+2*(q.w*a.y+b.y),v.z+2*(q.w*a.z+b.z)};
}
double clearance(const VehicleTrackCourse& course,const VehicleSpec& spec,const VehicleState& car) {
    double worst=0;
    const auto& h=spec.handling;
    for(const auto& wheel:h.wheels) {
        const auto p=rotated(car.orientation,{wheel.longitudinal-h.centre_of_mass[0],
            wheel.lateral-h.centre_of_mass[1],wheel.vertical-h.centre_of_mass[2]-wheel.radius});
        const VehicleVec3 bottom{car.position.x+p.x,car.position.y+p.y,car.position.z+p.z};
        TrackGroundCache cache;TrackContact road;
        require(query_track_ground(course.world,bottom,cache,road),"NIS wheel has no road");
        worst=std::max(worst,std::abs(bottom.z-road.point[2]));
    }
    return worst;
}
double crowd_penetration(const RecordedCommands& commands,const VehicleTrackCourse& course) {
    double worst=0;
    unsigned supported=0;
    for(std::size_t di=0;di<commands.draw_count();++di) {
        const auto view=commands.draw_view(di);const auto& d=view.definition;
        if(d.name!="start-crowd/actor"||!view.submit)continue;
        const auto& resource=commands.resource_table().resources.at(d.vertex_resource);
        const auto* vertices=reinterpret_cast<const MeshVertex*>(resource.data)+d.first_vertex;
        TrackGroundCache cache;
        for(unsigned i=0;i<d.vertex_count;++i) {
            if(vertices[i].py>.1F)continue;
            const auto p=placed_vertex(vertices[i],view.placement.rows);
            TrackContact road;
            if(query_track_ground(course.world,{p.x,-p.z,p.y},cache,road)) {
                ++supported;worst=std::max(worst,double(road.point[2])-p.y);
            }
        }
    }
    require(supported>100,"authored foot vertices not sampled on road");
    return worst;
}
std::uint64_t actor_hash(const RecordedCommands& commands) {
    std::uint64_t hash=14695981039346656037ULL;
    const auto bytes=[&](const unsigned char* p,std::size_t n) {
        for(std::size_t i=0;i<n;++i)hash=(hash^p[i])*1099511628211ULL;
    };
    for(const auto& resource:commands.resource_table().resources)if(resource.streamed_vertices)
        bytes(resource.data,resource.bytes);
    for(std::size_t i=0;i<commands.draw_count();++i) {
        const auto view=commands.draw_view(i);
        if(view.definition.name=="start-crowd/actor")
            bytes(reinterpret_cast<const unsigned char*>(view.placement.rows),sizeof view.placement.rows);
    }
    return hash;
}
std::vector<PreparedInstance> stock_instances(const std::filesystem::path& root,const CarAssets& car) {
    std::string error;StockFrameInputs inputs;StockFrame frame;
    require(read_car_frame_inputs(root,car,inputs,false,error),error);
    require(prepare_race_car_frame(inputs,root,stock_car_request(car.car_type_name),
        stock_car_skin(car.car_type_name),frame,error),error);
    return frame.scene.instances;
}
void normal_frame(const std::filesystem::path& root,unsigned event,unsigned round,unsigned seed=1) {
    std::string error;auto& files=posix_file_system();
    SupportedRaceSelection selection;
    require(supported_race_selection(event,round,selection),"normal frame event absent");
    CarAssets car;require(load_car_assets(root/"Global/GLOBALB.BUN","RSX",car,error),error);
    const auto base=stock_instances(root,car);
    RaceRun run;require(run.set_event(event,error,round)&&run.set_car("RSX",error)&&run.set_difficulty(2,error),error);
    IntroGrid grid;
    if(selection.type!=RaceType::drift) {
        VehicleUpgradeLevels levels;
        require(load_race_grid(root,event,"RSX",2,grid,error,&levels,nullptr,round,
            GridPlayerVisuals::load_with_scene,nullptr,1U,1U),error);
        const auto human=std::find_if(grid.actors.begin(),grid.actors.end(),
            [](const auto& a){return a.config.role==Event0Role::human;});
        require(human!=grid.actors.end()&&human->config.performance.has_value(),"authored human absent");
        std::vector<RaceRivalSetup> rivals;std::array<int,3> contexts{};
        for(const auto& actor:grid.actors)if(actor.config.role==Event0Role::opponent) {
            contexts[rivals.size()]=actor.config.selected_context;
            rivals.push_back({actor.placement_spec,actor.pose,actor.hull,actor.config.event_label,
                actor.config.visual.car,actor.config.ai_mode,actor.config.config_id});
        }
        require(run.set_performance_levels(*human->config.performance,error)&&
            run.set_intro_grid(human->pose,human->hull,rivals,contexts,error,human->config.final_grid),error);
        std::vector<RaceTrafficSetup> traffic;
        for(const auto& actor:grid.traffic)traffic.push_back({actor.placement_spec,actor.hull,actor.assets.car_type_name});
        require(run.set_intro_traffic(traffic,error,seed),error);
    }
    require(run.prepare_metadata(root,error),error);
    auto scene=std::make_unique<RaceGpuScene>();require(scene->set_original_draw_distance(true),"normal draw-distance setup");
    const bool drift=selection.type==RaceType::drift;
    scene->set_race_visuals(drift);
    require(scene->load(files,root,error,nullptr,nullptr,false,false,drift,&car,nullptr,event,false,round),error);
    unsigned selected=kFirstDriftStartScene;
    RaceRun::RoadSceneLoader loader{files,[&](unsigned id,RaceStartClock& timing,std::string& why) {
        selected=id;return scene->load_road_start_scene(files,root,id,selection.region,timing,why);
    }};
    require(run.start(root,scene->track(),error,nullptr,{},selection.type==RaceType::drift?nullptr:&loader),error);
    if(event==69&&seed==2)require(selected==2301,"native ground fixture selected another cut");
    for(auto& actor:grid.actors)if(actor.config.role==Event0Role::opponent)
        require(scene->add_rival(std::move(actor.frame->scene),std::move(actor.base_instances),
            actor.frame->skin_binding.source,std::move(actor.shadow),error,false,actor.glow_anchors,&actor.hull),error);
    for(auto& actor:grid.traffic)
        require(scene->add_rival(std::move(actor.frame->scene),std::move(actor.base_instances),
            kNoHandle,std::move(actor.shadow),error,true,actor.glow_anchors,&actor.hull),error);
    StartCrowd expected;
    require(expected.load(files,root,error,selected,selection.slot.track,selection.region),error);
    RaceGpuFrame frame;UploadTable uploads;std::vector<const RecordedDraw*> definitions;
    unsigned witnessed=0,cinematic_ticks=0;double wheel_error=0,feet_error=0;
    bool uploaded=false;
    std::array<double,4> offset{};
    bool bad_beam=false,bad_cube=false,released=false;
    for(unsigned tick=0;tick<600&&(drift||cinematic_ticks<180);++tick) {
        require(run.simulate(race_input_frame({0,0,0},tick),error)&&run.commit(error),error);
        expected.frame(run.session());
        if(!run.session().start_cinematic()) {
            if(witnessed&&drift) {
                auto animation=run.session().animation();
                require(std::abs(offset[0])>.01,"no Drift release phase witness");
                for(unsigned w=0;w<4;++w)animation.wheel_phase[w]+=offset[w];
                std::vector<PreparedInstance> placed(base.size());
                require(drive_place_instances(base,run.session().car(),run.session().spec(),placed,&animation),"released wheels");
                require(scene->frame(run.session(),frame,error),error);
                unsigned wheels=0;
                for(std::size_t i=0;i<frame.commands.draw_count();++i) {
                    const auto view=frame.commands.draw_view(i);
                    if(!view.submit||view.definition.name.rfind("race-car/",0)!=0||view.instance>=placed.size())continue;
                    const auto& part=placed[view.instance];
                    if(part.part_slot!=kSlotWheel)continue;
                    if(!std::equal(part.transform,part.transform+16,view.placement.rows,
                        [](float a,float b){return std::abs(a-b)<1e-5F;}))continue;
                    wheels|=1U<<part.copy;
                }
                std::cout<<"DRIFT_RELEASE phase="<<offset[0]<<" wheel_mask="<<wheels
                         <<" beam_error="<<bad_beam<<" cube_error="<<bad_cube<<'\n';
                require(!bad_beam&&!bad_cube,"Drift lighting did not follow presented car");
                require(wheels==15,"Drift wheel phase lost on release");
                released=true;
            }
            if(witnessed)break;
            continue;
        }
        require(scene->frame(run.session(),frame,error),error);
        if(!uploaded) {
            uploads=frame.commands.resource_table();
            for(std::size_t i=frame.commands.static_track_draw_count();i<frame.commands.draw_count();++i)
                definitions.push_back(&frame.commands.draw_view(i).definition);
            uploaded=true;
        }

        auto state=run.session().car();auto animation=run.session().animation();
        expected.car(run.session(),state,&animation);
        if(drift) {
            for(unsigned w=0;w<4;++w)offset[w]=animation.wheel_phase[w]-run.session().animation().wheel_phase[w];
            const auto origin=drive_body_origin(state,run.session().spec());
            const auto& q=state.orientation;
            const double up[]={2*(q.x*q.z+q.w*q.y),1-2*(q.x*q.x+q.y*q.y),-2*(q.y*q.z-q.w*q.x)};
            const double body[]={origin.x,origin.z,-origin.y};
            require(frame.commands.cube_face_mask==63,"missing Drift environment capture");
            for(unsigned k=0;k<3;++k) {
                bad_beam|=std::abs(frame.commands.headlight_frame.eye[k]-(body[k]+.75*up[k]))>.001;
                for(const auto& face:frame.commands.frontend_cube_frames)
                    bad_cube|=std::abs(face.eye[k]-(body[k]+(k==1?.95:0)))>.001;
            }
        }
        if(cinematic_ticks++%30!=0)continue;
        wheel_error=std::max(wheel_error,clearance(run.session().course(),run.session().spec(),state));
        feet_error=std::max(feet_error,crowd_penetration(frame.commands,run.session().course()));
        std::vector<PreparedInstance> placed(base.size());
        require(drive_place_instances(base,state,run.session().spec(),placed,&animation),"normal wheel placement");
        unsigned wheels=0,crowd_draws=0;
        for(std::size_t i=0;i<frame.commands.draw_count();++i) {
            const auto view=frame.commands.draw_view(i);const auto& d=view.definition;
            crowd_draws+=view.submit&&d.name=="start-crowd/actor";
            if(d.name.rfind("race-car/",0)!=0||view.instance>=placed.size())continue;
            const auto& instance=placed[view.instance];
            if(instance.part_slot!=kSlotWheel)continue;
            for(unsigned k=0;k<16;++k)
                require(std::abs(instance.transform[k]-view.placement.rows[k])<1e-5F,"grounded NIS wheel pose did not reach normal frame");
            if(view.submit)wheels|=1U<<instance.copy;
        }
        require(wheels==15&&crowd_draws>=20,"normal frame omitted original wheels/crowd");
        DrawExecutionPlan plan;require(plan_draw_execution(frame.commands,plan,error)&&
            validate_prepared_dynamic_prefix(definitions,frame.commands,error)&&
            validate_draw_update(uploads,frame.commands,scene->draw_capacity(),error),error);
        const auto first=actor_hash(frame.commands);
        require(scene->frame(run.session(),frame,error),error);
        require(first==actor_hash(frame.commands),"duplicate render changed starter ground history");
        ++witnessed;
    }
    if(drift)require(released,"missing Drift handover");
    require(witnessed>=3,"normal frame did not reach authored cinematic");
    std::cout<<"NORMAL_START event="<<event<<" round="<<round<<" scene="<<selected
        <<" seed="<<seed<<" views="<<witnessed<<" rivals="<<run.session().rival_count()<<" wheel_error="<<wheel_error
        <<" crowd_penetration="<<feet_error<<'\n';
    require(wheel_error<=.10&&feet_error<=.10,"normal start frame road clearance");
}
}
int main(int argc,char** argv) {
    if(argc!=2&&argc!=3)return 2;
    try {
        using namespace nfsu;
        const auto root=std::filesystem::u8path(argv[1]);
        if(argc==3) {normal_frame(root,69,1,unsigned(std::stoul(argv[2])));return 0;}
        auto& files=posix_file_system();std::string error;
        bool failed=false;
        for(unsigned index=0;index<6;++index) {
            const unsigned event=index<3?std::array<unsigned,3>{{3,64,65}}[index]:69;
            const unsigned round=index<3?0:index-3;
            SupportedRaceSelection selection;
            require(supported_race_selection(event,round,selection),"missing event");
            VehicleTrackCourse course;
            require(load_vehicle_track_course(root/"Tracks"/("TRACKB"+std::to_string(selection.slot.track)+".LZC"),
                selection.slot.laps,selection.slot.direction,selection.lap_skip,0,course,error),error);
            StartCrowd crowd;
            unsigned scene=kFirstDriftStartScene;
            if(selection.type!=RaceType::drift)
                require(select_road_start_scene(files,root,4,1,0,scene,error),error);
            require(crowd.load(files,root,error,scene,selection.slot.track,selection.region),error);
            const auto clock=crowd.clock();VehiclePose pose;
            if(selection.type==RaceType::drift)
                require(load_drift_start_pose(root,course,pose,error,selection.region),error);
            RaceSession session(course);
            require(session.start(error,selection.type==RaceType::drift?&pose:nullptr,1.F,float(clock.release)/30.F),error);
            auto motion=selection.type!=RaceType::drift&&clock.car_keys?make_road_start_motion(course,clock.car_keys,error):nullptr;
            unsigned samples=0;double car_error=0,crowd_error=0;
            std::uint64_t initial=0;
            const unsigned ticks=clock.release*2+4;
            for(unsigned tick=0;tick<ticks;++tick) {
                crowd.frame(session);
                auto car=session.car();
                bool has_car=crowd.car(session,car);
                if(motion && session.start_cinematic()) {
                    PlayerRigidMatrix axes;
                    require(motion->sample(0,float(session.start_scene_ticks())/kRaceTicksPerSecond,
                        session.spec(),car.position,axes,error),error);
                    car.orientation=vehicle_orientation_from_axes(axes);has_car=true;
                }
                if(has_car) {
                    ++samples;car_error=std::max(car_error,clearance(course,session.spec(),car));
                    if(tick==0)initial=actor_hash(crowd.commands());
                    if(tick%30==0) {
                        crowd_error=std::max(crowd_error,crowd_penetration(crowd.commands(),course));
                        const auto first=actor_hash(crowd.commands());crowd.frame(session);
                        require(first==actor_hash(crowd.commands()),"duplicate frame changed NIS pose/ground history");
                    }
                }else if(samples)break;
                require(session.advance(race_input_frame({0,0,0},tick),error),error);
            }
            require(samples>1,"NIS did not present moving car");
            require(!session.start_cinematic(),"fixture did not reach countdown handover");
            const auto check_streams=[&](bool live) {
                unsigned checked=0;
                for(const auto& r:crowd.commands().resource_table().resources)if(r.streamed_vertices) {
                    require(r.streamed_elements&&*r.streamed_elements==(live?r.elements:0),
                        "crowd vertex stream does not follow scene lifetime");
                    ++checked;
                }
                require(checked!=0,"missing crowd vertex stream witness");
            };
            check_streams(true);
            // Jump to the authored retirement boundary with the race
            // still running. GO by itself must keep post-GO actors alive.
            auto& timing=const_cast<RaceTimingState&>(session.timing());
            timing.stage=RaceStage::racing;
            timing.go_valid=true;
            timing.go_ticks=timing.now_ticks;
            const auto post=clock.end-clock.go;
            if(post) {
                crowd.frame(session);
                check_streams(true);
            }
            timing.now_ticks+=std::int32_t((std::int64_t(post)*kRaceTicksPerSecond+29)/30);
            for(unsigned slot=0;slot<2;++slot) {
                crowd.frame(session);
                require(!crowd.draw_count(),"retired crowd still submits actors");
                check_streams(false);
            }
            RaceSession restarted(course);
            require(restarted.start(error,selection.type==RaceType::drift?&pose:nullptr,1.F,float(clock.release)/30.F),error);
            crowd.frame(restarted);
            check_streams(true);
            require(initial==actor_hash(crowd.commands()),"restarted NIS retained previous ground history");
            const_cast<RaceTimingState&>(restarted.timing()).outcome=RaceOutcome::finished;
            crowd.frame(restarted);
            check_streams(false);
            std::cout<<std::setprecision(9)<<"START_GROUND event="<<event<<" track="<<selection.slot.track
                <<" round="<<round<<" scene="<<scene<<" samples="<<samples<<" wheel_error="<<car_error
                <<" crowd_penetration="<<crowd_error<<'\n';
            if(car_error>.10) {std::cerr<<"FAIL: sloped start car does not rest on road event="<<event<<'\n';failed=true;}
            if(crowd_error>.10) {std::cerr<<"FAIL: sloped start crowd intersects road event="<<event<<" round="<<round<<'\n';failed=true;}
        }
        for(const auto& test:std::array<std::array<unsigned,2>,3>{{{{3,0}},{{65,0}},{{69,1}}}}) {
            try {normal_frame(root,test[0],test[1],test[0]==69?2U:1U);}
            catch(const std::exception& e) {
                failed=true;std::cerr<<"FAIL: normal start event="<<test[0]<<" round="<<test[1]<<' '<<e.what()<<'\n';
            }
        }
        if(failed)return 1;
        std::cout<<"PASS: authored start car road clearance\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
