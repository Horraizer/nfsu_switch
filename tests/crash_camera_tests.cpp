#include "nfsu/race_session.h"
#include "nfsu/race_particles.h"
#include "nfsu/race_result.h"
#include <cmath>
#include <iostream>
using namespace nfsu;
namespace {
unsigned failures=0;
void check(bool b,const char* label){if(!b){std::cerr<<"FAIL: "<<label<<'\n';++failures;}}
struct World:CrashCameraWorld {
    bool ground(const AiDriverPoint&,float& h)const override{h=0;return true;}
};
struct Road:CrashCameraRoadSource {
    bool available=true;
    bool prepare(const VehicleState& c,float,AiRoadChain& chain,int& category)const override {
        if(!available)return false;
        chain={};chain.count=12;category=0;
        for(unsigned j=0;j<chain.count;++j){auto& p=chain.cells[j];p.distance=j*10.F;
            p.point.position[0]=float(c.position.x)-1.F+j*10.F;p.point.position[1]=float(c.position.y);
            p.point.height=float(c.position.z);p.point.forward[0]=1;p.point.forward[1]=0;p.point.unknown_24=p.point.unknown_28=10;p.lower[0]=-10;p.upper[0]=10;}
        return true;
    }
    bool progress_at(const AiDriverPoint&,float& p)const override{p=90;return true;}
};
}
namespace nfsu {
struct RaceWorldContactProbe {
    static void rollover_clock(const VehicleTrackCourse& course) {
        // Hold a slow inverted pose. Isolate the frame policy from roof
        // bounce, wheel support, camera placement and solver subdivision.
        auto race=std::make_unique<RaceSession>(course);
        auto& v=race->vehicle_;
        for(unsigned hz:{20U,30U,60U,150U,0U}) {
            check(v.start(course.start),"rollover clock setup");
            auto car=v.state_;car.position.z+=2;car.velocity={};
            car.orientation={0,1,0,0};
            VehicleInput input;input.world_clock_valid=true;
            const auto frame=[&](float dt) {
                input.world_frame_seconds=dt;
                VehicleTrackTelemetry t{};
                v.run_tick(car,input,t);
                return t.reset;
            };
            // A brief upright interval cancels the previous exposure.
            for(int i=0;i<8;++i)frame(1.F/20.F);
            car.orientation={1,0,0,0};frame(1.F/60.F);
            car.orientation={0,1,0,0};
            const unsigned count=hz?hz:40;
            bool early=false;
            for(unsigned i=0;i<count;++i) {
                const float dt=hz?1.F/hz:(i%2?1.F/30.F:1.F/60.F);
                early|=frame(dt)!=VehicleTrackReset::none;
            }
            check(!early&&v.pending_==VehicleTrackReset::upside_down,
                  "one world second queues rollover recovery at every frame rate");
            check(frame(1.F/60.F)==VehicleTrackReset::upside_down&&v.last_reset().performed,
                  "rollover recovery remains deferred until the next tick");
        }
    }

    static void clean_contact(const VehicleTrackCourse& course,unsigned first,unsigned second,
                              float impulse,unsigned kind,bool clean) {
        auto s=std::make_unique<RaceSession>(course);
        std::string error;
        if(!s->start(error)){check(false,"clean-contact fixture starts");return;}
        std::array<RaceStyleRule,kRaceStyleKinds> rules{};
        for(unsigned i:{17U,18U,19U}) {rules[i].enabled=true;rules[i].rate=1;}
        s->style_.configure(rules);
        auto& t=s->timing_;auto& row=t.racers[0];
        t.stage=RaceStage::racing;t.outcome=RaceOutcome::running;
        row.new_checkpoint=row.new_lap=true;s->update_style();
        row.new_checkpoint=row.new_lap=false;
        auto& pair=s->pair_frame_.pairs[0];s->pair_frame_.count=1;
        pair.first=first;pair.second=second;pair.other_kind=std::uint8_t(kind);
        pair.contact.applied=true;pair.contact.impulse[0]=impulse;
        s->update_style();
        s->pair_frame_.count=0;
        row.new_checkpoint=row.new_lap=true;row.status=RacerStatus::normal_completion;
        row.finish_valid=true;row.position=1;t.outcome=RaceOutcome::finished;s->update_style();
        for(unsigned i:{17U,18U,19U})check(s->style().item(i).total==(clean?1:0),
            "clean section/lap/race uses either car slot but ignores unrelated and weak impacts");
    }
    static void knockout_statistics(const VehicleTrackCourse& course,const RaceRivalSetup& rival) {
        const auto& route=course.route;
        for(unsigned winner:{0U,1U})for(bool equal:{false,true}) {
            auto s=std::make_unique<RaceSession>(course);
            std::string error;
            if(!s->set_lap_knockout(true,error,1)||!s->set_rivals({rival},error)||!s->start(error)) {
                check(false,"two-driver knockout starts");return;
            }
            auto& t=s->timing_;
            t.stage=RaceStage::racing;t.go_valid=t.race_start_valid=true;
            t.step=100;t.race_start_ticks=4000;t.now_ticks=204000;
            RaceProgressEvent events[2][2]{};
            RaceTimingInput inputs[2]{};
            for(unsigned i=0;i<2;++i) {
                auto& r=t.racers[i];r.crossing_valid[0]=true;r.crossing_ticks[0]=t.race_start_ticks;
                // The slower car can cross earlier but be behind at the cut.
                const float metres=equal?(i==winner?.14F:.12F):(i==winner?.8F:.4F);
                const float percent=route.boundaries.at(route.finish).percent+100*metres/route.spline.path_length;
                auto& p=const_cast<RaceProgress&>((i?s->rival(0):*s).progress());
                p.lap=p.max_lap=1;p.previous_percent=percent;
                events[i][0].kind=RaceEventKind::crossed_forward;
                events[i][0].index=route.finish;events[i][0].lap=1;events[i][0].percent=percent;
                events[i][1]=events[i][0];events[i][1].kind=RaceEventKind::lap_complete;
                inputs[i]={events[i],2,equal?40.F:i==winner?80.F:20.F};
            }
            s->update_standings();
            auto config=s->timing_config_;config.ticks_per_step=133;
            std::vector<RaceTimingEvent> notices;
            if(!step_race_timing(route,config,t,inputs,notices,error,s->standings_.order.data())) {
                check(false,"same-step knockout timing");return;
            }
            const auto& lead=t.racers[winner];const auto& out=t.racers[1-winner];
            check(lead.position==1&&lead.finish_valid&&out.position==2&&!out.finish_valid&&
                out.status==RacerStatus::knocked_out&&out.lap_ticks[1]>0&&
                (equal?lead.lap_ticks[1]==out.lap_ticks[1]:lead.lap_ticks[1]>out.lap_ticks[1]),
                "classification by progress despite tied or earlier eliminated crossing");
            RaceResultStatistics stats;stats.observe(*s);
            const auto a=stats.values(*s,"winner",winner),b=stats.values(*s,"out",1-winner);
            check(a.at("PositionAfterEachLap_1")=="1"&&a.at("Data_7")=="1"&&
                b.at("PositionAfterEachLap_1")=="2"&&b.at("Data_7")=="0"&&
                b.at("Data_2")=="Knocked Out"&&b.at("AllLapTimes_1")==format_race_ticks(out.lap_ticks[1]),
                "knockout has one final lap leader and preserves the losing split and status");
        }
    }
    static void knockout_intermediate_statistics(const VehicleTrackCourse& course,const RaceRivalSetup& rival) {
        auto third=rival;third.pose.ground.y+=8;third.name="third";
        const auto& route=course.route;
        for(unsigned scenario:{0U,1U,2U}) {
            auto s=std::make_unique<RaceSession>(course);
            std::string error;
            if(!s->set_lap_knockout(true,error,2)||!s->set_rivals({rival,third},error)||!s->start(error)) {
                check(false,"three-driver knockout starts");return;
            }
            auto& t=s->timing_;
            t.stage=RaceStage::racing;t.go_valid=t.race_start_valid=true;
            t.step=100;t.race_start_ticks=4000;
            auto config=s->timing_config_;config.ticks_per_step=133;
            const unsigned last=scenario?2:0,first=scenario?0:1,second=first+1;
            RaceResultStatistics stats;
            for(int lap:{1,2}) {
                t.now_ticks=t.race_start_ticks+lap*200000;
                RaceProgressEvent events[3][2]{};
                RaceTimingInput inputs[3]{};
                for(unsigned i=0;i<3;++i) {
                    auto& r=t.racers[i];
                    if(lap==1){r.crossing_valid[0]=true;r.crossing_ticks[0]=t.race_start_ticks;}
                    else if(i==last||(scenario==2&&i==first))continue;
                    const bool behind=i==(lap==1?last:first);
                    const bool tie=lap==1&&scenario==0;
                    const float metres=tie?(behind?.12F:.14F):(behind?.4F:.8F);
                    const float percent=route.boundaries.at(route.finish).percent+100*metres/route.spline.path_length;
                    auto& p=const_cast<RaceProgress&>((i?s->rival(i-1):*s).progress());
                    p.lap=p.max_lap=lap;p.previous_percent=percent;
                    events[i][0].kind=RaceEventKind::crossed_forward;
                    events[i][0].index=route.finish;events[i][0].lap=lap;events[i][0].percent=percent;
                    events[i][1]=events[i][0];events[i][1].kind=RaceEventKind::lap_complete;
                    inputs[i]={events[i],2,tie?40.F:behind?20.F:80.F};
                }
                s->update_standings();
                std::vector<RaceTimingEvent> notices;
                if(!step_race_timing(route,config,t,inputs,notices,error,s->standings_.order.data())) {
                    check(false,"three-driver knockout timing");return;
                }
                stats.observe(*s);
                const auto stamp=t.racers[first].lap_ticks[1];
                check(t.racers[last].position==3&&t.racers[last].status==RacerStatus::knocked_out&&
                      stamp==t.racers[second].lap_ticks[1]&&
                      (scenario?t.racers[last].lap_ticks[1]<stamp:t.racers[last].lap_ticks[1]==stamp),
                      "third place despite a tied or earlier first lap");
                check(stats.sample(first).positions[1]==1&&stats.sample(second).positions[1]==2&&
                      stats.sample(last).positions[1]==3&&stats.values(*s,"out",last).at("Data_7")=="0",
                      "first cut reserves third and ranks tied survivors without duplicates");
            }
            check(stats.sample(second).positions[2]==1&&stats.sample(first).positions[2]==(scenario==2?0U:2U)&&
                  stats.values(*s,"first",first).at("Data_7")=="1"&&stats.values(*s,"second",second).at("Data_7")=="1",
                  "second cut preserves the first leader even when it loses before the finish line");
            RaceResultStatistics late;late.observe(*s);
            for(unsigned i=0;i<3;++i)check(late.sample(i).positions==stats.sample(i).positions,
                "later elimination does not change a previous lap when sampling at the finish");
        }
    }
    static void knockout_mass_cut(const VehicleTrackCourse& course,const RaceRivalSetup& rival) {
        auto third=rival,fourth=rival;third.pose.ground.y+=8;fourth.pose.ground.y+=16;
        third.name="third";fourth.name="fourth";
        auto s=std::make_unique<RaceSession>(course);
        std::string error;
        if(!s->set_lap_knockout(true,error,3)||!s->set_rivals({rival,third,fourth},error)||!s->start(error)) {
            check(false,"four-driver knockout starts");return;
        }
        auto& t=s->timing_;
        t.stage=RaceStage::racing;t.go_valid=t.race_start_valid=true;
        t.step=100;t.now_ticks=t.race_start_ticks=4000;
        for(auto& r:t.racers){r.crossing_valid[0]=true;r.crossing_ticks[0]=t.race_start_ticks;}
        RaceResultStatistics stats;
        const auto cross=[&](std::array<int,4> laps) {
            t.now_ticks+=100000;
            RaceProgressEvent events[4][2]{};
            RaceTimingInput inputs[4]{};
            for(unsigned i=0;i<4;++i)if(laps[i]) {
                const int finish=course.route.finish;
                events[i][0]={RaceEventKind::crossed_forward,0,finish,laps[i],course.route.boundaries.at(finish).percent};
                events[i][1]=events[i][0];events[i][1].kind=RaceEventKind::lap_complete;
                inputs[i]={events[i],2,40.F};
            }
            const unsigned order[]={1,2,3,0};
            std::vector<RaceTimingEvent> notices;
            if(!step_race_timing(course.route,s->timing_config_,t,inputs,notices,error,order))return false;
            stats.observe(*s);return true;
        };
        // No cut until the winner finishes. Both stragglers cross lap one
        // on that tick, ahead of its original leader but two laps down.
        check(cross({1,0,0,0})&&cross({0,1,0,0})&&cross({0,2,0,0})&&
              stats.sample(0).positions[1]==1&&!t.racers[0].position,"lap one led before mass cut");
        check(cross({0,3,1,1})&&t.racers[0].position==4&&t.racers[1].position==1&&
              t.racers[2].position==2&&t.racers[3].position==3,"three eliminations at the final cut");
        RaceResultStatistics late;late.observe(*s);
        for(unsigned i=0;i<4;++i)check(stats.sample(i).positions[1]==i+1&&late.sample(i).positions[1]==i+1,
            "final mass cut preserves all first lap ranks when late crossings trigger a recount");
        check(stats.values(*s,"fourth",0).at("Data_7")=="1"&&stats.values(*s,"winner",1).at("Data_7")=="2",
              "lapped first leader keeps its lap led");
    }
    static void result_consistency(const VehicleTrackCourse& course,const RaceRivalSetup& rival) {
        auto third=rival;third.pose.ground.y+=8;third.name="third";
        auto session=std::make_unique<RaceSession>(course);
        auto& s=*session;
        std::string error;
        if(!s.set_rivals({rival,third},error)||!s.start(error)){check(false,"three-driver result fixture");return;}
        auto& t=s.timing_;auto& a=t.racers[0];auto& b=t.racers[1];auto& c=t.racers[2];
        statistics_clock(s);t.step=100;
        RaceResultStatistics stats;
        b.lap_ticks[1]=b.lap_total_ticks[1]=200000;stats.observe(s);
        a.lap_ticks[1]=a.lap_total_ticks[1]=200000;++t.step;stats.observe(s);
        check(stats.sample(0).positions[1]==1&&stats.sample(1).positions[1]==2,
            "equal intermediate totals in adjacent updates use authority order");
        t.race_start_valid=true;t.race_start_ticks=0;t.now_ticks=400000;
        t.outcome=RaceOutcome::finished;
        a.status=RacerStatus::normal_completion;a.finish_valid=true;a.position=1;a.finish_ticks=400000;
        s.gap_map_.valid=true;s.gap_map_.rate.fill(1);s.gap_map_.lap_seconds=50;
        s.gap_actors_[0]={2,true,2,400000};s.gap_actors_[1]={1,false,1,0};
        const auto rows=s.result_rows();
        const auto table=post_race_report(s,{},{},0);
        const auto details=stats.values(s,"other",1);
        check(rows.size()==3&&rows[1].total_estimated&&!rows[1].total_valid&&
            details.at("Data_1")==format_race_ticks(rows[1].total_ticks)&&
            details.at("Data_2")==table.at("Lead2")&&details.at("RaceFinishedPosition")=="02",
            "projected rival keeps total, place and gap in Statistics");
        // The second car crosses earlier by clock but loses by progress.
        b.status=RacerStatus::normal_completion;b.position=2;b.finish_valid=true;b.finish_ticks=399920;
        s.drag_=true;
        check(stats.values(s,"other",1).at("Data_2")==post_race_time(0,true),
            "negative drag gap clamps just like the standings");
        s.drag_=false;
        c.status=RacerStatus::normal_completion;c.position=3;c.finish_valid=true;c.finish_ticks=440000;
        check(stats.values(s,"third",2).at("Data_2")==post_race_time(40000,true),
            "third driver measures gap from classified winner rather than minimum stamp");
        a.highest_lap=b.highest_lap=2;
        a.lap_ticks[2]=200000;b.lap_ticks[2]=199920;
        a.lap_total_ticks[2]=a.finish_ticks;b.lap_total_ticks[2]=b.finish_ticks;
        ++t.step;stats.observe(s);
        const auto winner=stats.values(s,"winner"),loser=stats.values(s,"other",1);
        check(winner.at("Data_7")=="2"&&loser.at("Data_7")=="0"&&
            winner.at("PositionAfterEachLap_2")=="1"&&loser.at("PositionAfterEachLap_2")=="2"&&
            loser.at("PositionAfterEachLap_1")=="2","unique intermediate ranks and classified final lap");
    }
    static void statistics_clock(RaceSession& s) {
        s.frame_seconds_=double(1.F/60.F*.4F);s.timing_.go_valid=true;s.timing_.go_step=0;
        const_cast<VehicleState&>(s.car()).velocity={400,0,0};
    }
    static void impact_placement(RaceSession& s) {
        auto a=s.car(),b=s.rival(0).car();a.orientation={1,0,0,0};a.velocity={40,0,0};
        b.orientation=a.orientation;b.velocity={-40,0,0};b.position=a.position;b.position.x+=4.2;
        a.rigid_body_ready=b.rigid_body_ready=false;a.collision_state=b.collision_state=0;
        check(s.vehicle_.start(a)&&s.rivals_[0]->vehicle_.start(b),"head-on queue fixture placed");
    }
    static void stop_crash(RaceSession& s,const Road& road) {
        ChaseCameraView result;
        s.crash_camera_.update(s.timing_.now_ticks,s.timing_.step,false,s.car(),s.spec_.handling,0,0,road,s.camera_world_,s.view_,result);
    }
    static void begin_crash(RaceSession& s,const Road& r) {
        auto c=s.car();c.position.z+=20;c.collision_state=1;c.published_support=0;c.rigid_body_ready=false;
        check(s.vehicle_.start(c),"airborne session placement accepted");
        s.crash_camera_.contact(35,true,s.timing_.now_ticks,true,c,0,r,s.camera_world_);
    }
    static void contact_direction(RaceSession& run,unsigned before,unsigned after) {
        auto& v=run.vehicle_;
        auto& car=v.state_;
        car.position={80,40,12};car.velocity={-40,0,0};
        car.owner_motion.heading=32768;car.owner_speeds.forward=40;
        car.published_support=before;
        v.defer_body_contacts(true);
        VehicleTrackTelemetry t{};
        v.run_tick(car,{},t);
        check(!v.progress().wrong_way,"no transient direction before shared contacts");
        car.published_support=after;
        v.publish_world_direction();
        check(v.progress().wrong_way==(after==4),"wrong way reads final contact count");
        unsigned on=0,off=0;
        for(const auto& e:v.events()) {
            on+=e.kind==RaceEventKind::wrong_way_on;
            off+=e.kind==RaceEventKind::wrong_way_off;
        }
        check(on==unsigned(after==4)&&!off,"no stale direction events");
    }
    static void flight_direction(RaceSession& s,bool wrong,bool backwards,bool accelerate=false) {
        auto c=s.car();
        c.position={80,40,22};c.velocity={backwards?-40.:40.,0,3};
        if(backwards)c.orientation={0,0,0,1};else c.orientation={1,0,0,0};
        c.collision_state=0;c.published_support=0;c.rigid_body_ready=false;
        if(accelerate) {
            c.wheels[0].spin=150;
            c.wheels[0].prepared_torque=800;
            c.wheels[0].prepared_sliding=true;
        }
        check(s.vehicle_.start(c),"flight direction placement");
        s.vehicle_.progress_.wrong_way=wrong;
    }
    static void split_flight(RaceSession& s) {
        // P2 just turned back on course. Its own clock runs before the
        // shared contact pass that clears the world's wrong-way flag.
        for(auto* driver:{&s,s.rivals_[0].get()}) {
            auto c=driver->car();
            c.position={80,driver==&s?40.:52.,42};c.velocity={40,0,10};
            c.orientation={1,0,0,0};
            c.collision_state=0;c.published_support=0;c.rigid_body_ready=false;
            c.owner_speeds.magnitude=41;
            check(driver->vehicle_.start(c),"split airborne actor placement accepted");
        }
        s.rivals_[0]->vehicle_.progress_.wrong_way=true;
        s.rivals_[0]->timing_.racers[0].wrong_way=true;
        s.timing_.racers[1].wrong_way=true;
    }
};
}
int main(){
    {
        // PC1.4 483640, drag table 6B6F08, speed 40, clock 42200,
        // far view FOV 13020. Check the matrix and the optical centre.
        for(bool nitrous:{false,true}) {
            ChaseCameraView view;
            view.fov=13020;
            apply_drag_camera_motion(view,{{40,0,0}},42200,nitrous);
            check(std::abs(view.forward.z-(nitrous?.0034513:-.0050813))<.00001 &&
                  std::abs(view.eye.y-(nitrous?-.0002406:.0005439))<.00001,
                  "drag camera speed noise matches the original matrix with and without nitrous");
        }
        ChaseCameraView stopped;
        apply_drag_camera_motion(stopped,{{0,0,0}},60016,false);
        check(stopped.forward.z==0 && stopped.eye.y==0,"stationary drag camera stays still");
    }
    {
        CameraImpactShake shake;
        ChaseCameraView quiet,first,silent,second,expired;
        shake.observe({0,0,125.F});
        shake.apply(quiet);
        check(quiet.forward.z==0,"native impact-shake threshold is strict");
        shake.observe({0,0,3000.F});
        shake.apply(first);
        // Authenticated 575200 -> 575040, straight view, scale 1.
        check(std::abs(first.forward.z-.01840684562921524)<.00001,
            "impact pulse rotates the rendered view in the native direction");
        shake.advance(.05F);
        shake.apply(silent);
        check(silent.forward.z==0,"the original odd half-wave does not shake");
        shake.advance(.04F);
        shake.apply(second);
        check(second.forward.z>0&&second.forward.z<first.forward.z,
            "next visible pulse decays with world time");
        shake.advance(1.F);
        shake.apply(expired);
        check(expired.forward.z==0,"expired shake leaves the camera unchanged");
    }
    World world;Road road;VehicleState c;c.collision_state=1;c.published_support=0;c.position={0,0,2};c.velocity={20,0,0};
    RaceCrashCamera camera;camera.configure(1003,128);ChaseCameraView view;
    camera.contact(34.999F,true,4000,true,c,0,road,world);
    check(camera.event()==0,"current impulse below35 does not request a shot");
    camera.contact(35,false,4000,true,c,0,road,world);
    check(camera.event()==0,"persistent contact is not another crash transition");
    camera.contact(35,true,4000,true,c,0,road,world);
    check(camera.event()==6&&camera.scale(1.F/60.F)==.4F,"threshold equality requests event6 and slow world time");
    check(camera.update(4000,0,true,c,stock_240sx_handling(),0,0,road,world,{},view),"active camera produces a view");
    check(view.fov==3640&&view.near_plane==.5&&view.far_plane==10000,"original camera lens and clip planes");
    OrbitCamera rendered;std::string render_error;CameraFrame render_frame;
    check(drive_render_camera(view,ChaseFovMode::vertical_4_3,1280,720,rendered,render_error)&&
        make_camera_frame(rendered,1280,720,render_frame,render_error),"cinematic view reaches the actual renderer adapter");
    check(std::abs(render_frame.forward.x-view.forward.x)<.0002&&std::abs(render_frame.forward.y-view.forward.z)<.0002&&
        std::abs(render_frame.forward.z+view.forward.y)<.0002,"renderer uses cinematic orientation rather than retained chase words");
    {
        AiRoadChain road_strip;int category=0;road.prepare(c,0,road_strip,category);
        check(crash_camera_road_visible(road_strip,{-2,0,2},{85,0,2},0,7),"original strip predicate accepts a line through every road width");
        check(!crash_camera_road_visible(road_strip,{-2,0,2},{85,50,2},0,7),"original strip predicate rejects a line cutting across road edges");
        struct RaisedTerrain:CrashCameraWorld {
            bool ground(const AiDriverPoint& p,float& h)const override{h=2.5F;return p[2]>=h;}
        } terrain;
        CrashCameraShot shot;
        check(crash_camera_road_shot(road_strip,category,1003,c,terrain,shot),"eye is raised before original terrain lookup");
    }
    c.published_support=4;
    check(camera.update(6000,1,true,c,stock_240sx_handling(),0,0,road,world,{},view),"half-second equality retains shot");
    check(!camera.update(6001,2,true,c,stock_240sx_handling(),0,0,road,world,{},view)&&camera.scale(1.F/60.F)==1,"four-wheel support after half-second restores time and view");
    check(camera.consume_damage_reset()&&!camera.consume_damage_reset(),"ordinary return clears damage once");
    c.published_support=0;
    camera.contact(50,true,23999,true,c,0,road,world);check(camera.event()==0,"five-second cooldown rejects just below boundary");
    camera.contact(50,true,24000,true,c,0,road,world);check(camera.event()==6,"five-second cooldown equality accepts");
    auto falling=c;falling.position.z=12;falling.velocity.z=-1;
    check(camera.update(35999,5,true,falling,stock_240sx_handling(),0,20,road,world,{},view)&&camera.event()==6,
        "sample below converted three-second threshold retains first shot");
    check(camera.update(36000,6,true,c,stock_240sx_handling(),0,20,road,world,{},view)&&camera.event()==6,
        "an unsampled frame cannot switch to the second shot");
    check(camera.update(36400,13,true,c,stock_240sx_handling(),0,20,road,world,{},view,false,true)&&camera.event()==7,
        "wrong way does not block an active impact shot from switching to the second view");
    check(!camera.consume_damage_reset(),"second shot preserves the cracked glass");
    check(view.eye.z==12,"second shot retains the falling car height sampled during the first shot");
    check(!camera.update(36002,2,false,c,stock_240sx_handling(),0,20,road,world,{},view)&&camera.event()==0,"finish or disabled mode restores ordinary view immediately");
    camera.reset();camera.contact(35,true,4000,true,c,0,road,world);
    check(camera.update(4100,1,false,c,stock_240sx_handling(),0,0,road,world,{},view,true)&&camera.event()==6,
        "finishing retains an airborne shot already active at the line");
    check(camera.update(16001,5,false,c,stock_240sx_handling(),0,0,road,world,{},view,true)&&camera.event()==7,
        "the original driving phase of the finish hold permits the follow-up shot");
    auto grounded=c;grounded.published_support=4;
    check(!camera.update(16002,6,false,grounded,stock_240sx_handling(),0,0,road,world,{},view,true)&&camera.event()==0,
        "landing during the finish hold still restores the ordinary view immediately");
    camera.reset();
    camera.contact(35,true,4000,true,c,0,road,world);
    camera.begin_frame(8.F);check(camera.event()==6,"timeout equality preserves event");
    check(camera.scale(.001F)==1,"expiring frame uses unscaled world dt");
    camera.begin_frame(.001F);check(camera.event()==0,"timeout callback clears shot");
    check(camera.consume_damage_reset(),"camera timeout clears damage");
    road.available=false;camera.reset();camera.contact(50,true,4000,true,c,0,road,world);check(camera.event()==0,"missing valid road never invents a camera");road.available=true;
    // Real RaceSession: change slice count4->2->4 without losing a publication.
    std::string error;VehicleTrackCourse course;
    check(build_vehicle_proving_ground(course,error),"shared-world fixture loads");
    RaceWorldContactProbe::rollover_clock(course);
    for(unsigned other:{1U,50U}) {
        RaceWorldContactProbe::clean_contact(course,0,other,11,0,false);
        RaceWorldContactProbe::clean_contact(course,other,0,11,0,false);
        RaceWorldContactProbe::clean_contact(course,other,0,10,0,true);
    }
    RaceWorldContactProbe::clean_contact(course,1,2,11,0,true);
    RaceWorldContactProbe::clean_contact(course,1,0,11,1,true);
    RaceCameraWorld native_ground(course.world);float ground_height=99.F;
    check(native_ground.ground({{100000.F,100000.F,20.F}},ground_height)&&ground_height==0.F,
        "original valid no-hit returns height zero instead of aborting camera prediction");
    TrackContactWorld invalid_ground;RaceCameraWorld invalid_camera_ground(invalid_ground);
    check(!invalid_camera_ground.ground({{0,0,1}},ground_height),"invalid ground adapter remains an error");
    check(!native_ground.ground({{std::numeric_limits<float>::infinity(),0,1}},ground_height),
        "nonfinite camera input remains an error");
    {
        auto airborne=c;airborne.position={100000,100000,3};airborne.velocity={40,0,0};
        airborne.owner_speeds.magnitude=40;airborne.published_support=0;airborne.collision_state=0;
        CrashCameraFlight predicted;
        check(crash_camera_predict(airborne,stock_240sx_handling(),2.24F,native_ground,predicted),
            "original jump prediction survives valid terrain misses along its flight");
        RaceCrashCamera jump;jump.configure(1003,kCrashCameraDefaultIntensity);
        check(jump.update(4000,5,true,airborne,stock_240sx_handling(),0,0,road,native_ground,{},view)&&jump.event()==6,
            "airborne periodic update requests a jump cinematic through the real ground adapter");
    }
    // 430E00 on the eastbound straight. Heading and motion need not agree.
    const auto direction=[&](bool was_wrong,std::uint16_t heading,float forward,float vx,unsigned wheels){
        RaceProgress progress;
        const float xy[]{80,40};
        start_race_progress(course.route,course.track,xy,progress);
        progress.wrong_way=was_wrong;
        const RaceRouteMotion motion{heading,vx,0,forward,12,wheels};
        std::vector<RaceProgressEvent> events;
        RaceDirectionCheck pending;
        step_race_progress(course.route,course.track,progress,xy,1.F/60.F,events,&pending);
        publish_race_direction(pending,progress,motion,events);
        return progress.wrong_way;
    };
    check(!direction(false,0,40,40,4),"normal approach");
    check(direction(false,32768,40,-40,4),"backwards approach latches wrong way");
    check(!direction(false,32768,40,-40,3),"partial contact cannot latch wrong way");
    check(!direction(false,0,-40,-40,4),"reversing with nose forward");
    check(!direction(false,32768,-40,40,4),"sliding with nose backwards");
    check(direction(true,32768,2,-2,4),"slow wrong-way approach retains the flag");
    check(direction(true,32768,40,-40,0),"wrong-way flag survives takeoff");
    check(!direction(true,0,40,40,0),"realignment clears wrong way in the air");
    for(unsigned before:{3U,4U}) {
        RaceSession contact(course);
        check(contact.start(error),"contact direction setup");
        RaceWorldContactProbe::contact_direction(contact,before,7-before);
    }
    {
        RaceSession run(course);
        check(run.start(error),"wheel derivative setup");
        while(race_car_held(run.timing()))check(run.advance({},error),"wheel derivative countdown");
        RaceWorldContactProbe::flight_direction(run,false,false,true);
        const float initial_phase=float(run.animation().wheel_phase[0]);
        const float initial_spin=float(run.car().wheels[0].spin);
        check(run.advance({},error),"wheel derivative flight");
        float phase=initial_phase, spin=initial_spin;
        for(const auto& slice:run.physics_telemetry()) {
            phase=float(double(phase)+double(float(slice.model.solver_dt))*spin);
            spin=float(slice.model.wheels[0].spin);
        }
        check(std::abs(spin-initial_spin)>.01F,"wheel accelerated during the frame");
        check(std::abs(run.animation().wheel_phase[0]-phase)<1e-6,
              "jump prediction reads the pre-acceleration integral of wheel zero");
    }
    // 420E3D runs the actor before the view writes its next wrong-way flag.
    for(bool previous:{false,true})for(bool backwards:{false,true}) {
        RaceSession run(course);
        check(run.set_crash_camera(&road,128,1003,error)&&run.start(error),"jump direction setup");
        while(race_car_held(run.timing())||((run.timing().step+3)&7)!=0)
            check(run.advance({},error),"jump direction alignment");
        RaceWorldContactProbe::flight_direction(run,previous,backwards);
        check(run.advance({},error)&&!run.car().published_support,"jump recorded in flight");
        check(run.crash_camera_event()==(previous?0U:6U),"jump uses previous wrong-way flag");
        check(run.progress().wrong_way==(previous&&backwards),"airborne turn cannot arm wrong way");
        for(unsigned j=1;j<=8;++j){
            check(run.advance({},error),"airborne follow-up advances");
            const bool blocked=previous&&(backwards||j<8);
            check(run.crash_camera_event()==(blocked?0U:6U),"jump retry follows the eight-frame cadence");
        }
    }
    RaceSession session(course);
    std::vector<RaceRivalSetup> rivals(3);
    for(unsigned i=0;i<3;++i){rivals[i].spec=stock_240sx_vehicle_spec();rivals[i].pose=course.start;
        rivals[i].pose.ground.y+=8.F*(i+1);rivals[i].hull=stock_240sx_hull();rivals[i].name="rival"+std::to_string(i);}
    check(session.set_rivals(rivals,error),"three physical rivals configured");
    check(session.set_crash_camera(&road,128,1003,error)&&session.start(error),"production camera config starts");
    while(race_car_held(session.timing()))check(session.advance({},error),"grid advances");
    RaceWorldContactProbe::begin_crash(session,road);
    check(session.crash_camera_event()==6,"production owner accepts crash");
    const auto before=session.timing().now_ticks;const auto steps=session.work().physics_steps;
    const auto rival_steps=session.rival(0).work().physics_steps;
    for(unsigned i=0;i<8;++i){check(session.advance({},error),"slowed session advances every frame");check(session.telemetry().tick,"variable slice frame publishes route telemetry");}
    check(session.timing().now_ticks-before==8*27,"shared world advances27 ticks each slowed display frame");
    check(session.work().physics_steps-steps==8*2,"selector1 solves two smaller slices per slowed display frame");
    for(unsigned i=0;i<3;++i) {
        check(session.rival(i).timing().now_ticks==session.timing().now_ticks,"all rivals share the scaled world clock");
        check(session.rival(i).work().physics_steps-rival_steps==16,"all rival bodies retain per-display solver updates");
    }
    check(std::abs(session.world_frame_seconds()-float(1.F/60.F*.4F))<1e-9,"scaled world dt is retained by owner");
    for(float v:session.camera_velocity())check(std::abs(v)<.1F,"stationary roadside camera does not inherit a moving car's blur velocity");
    check(session.advance(race_input_frame({1,0,0},session.timing().step),error),"neutral pad connects before the held R3 edge");
    auto rear=race_input_frame({1,gamepad_button_bit(GamepadButton::stick_right),0},session.timing().step);
    check(session.advance(rear,error)&&session.crash_camera_event()==6,"held R3 does not replace the active cinematic");
    const auto return_clock=session.timing().now_ticks;const auto return_work=session.work().physics_steps;
    RaceWorldContactProbe::stop_crash(session,road);
    check(session.advance(rear,error),"ordinary world resumes after camera restoration");
    check(session.camera_velocity()==std::array<float,3>{},"cinematic return resets original view derivative");
    check(session.timing().now_ticks-return_clock==67&&session.work().physics_steps-return_work==4,"return restores normal world ticks and four solver slices");
    check(session.telemetry().tick&&session.camera().fov!=3640,"return publishes a normal chase view without dropping a route tick");
    check(session.camera().forward.x*chase_subject(session.car(),session.spec()).forward.x+session.camera().forward.y*chase_subject(session.car(),session.spec()).forward.y<0,"held R3 is restored as the current rear view");
    check(session.advance(race_input_frame({1,0,0},session.timing().step),error)&&session.camera().forward.x*chase_subject(session.car(),session.spec()).forward.x+session.camera().forward.y*chase_subject(session.car(),session.spec()).forward.y>0,"releasing R3 restores the selected follow view");
    {
        RaceSession impact(course);std::vector<RaceRivalSetup> one{rivals.front()};
        check(impact.set_rivals(one,error)&&impact.set_crash_camera(&road,128,1003,error)&&impact.start(error),"contact camera session starts");
        while(race_car_held(impact.timing()))check(impact.advance({},error),"contact fixture countdown");
        RaceWorldContactProbe::impact_placement(impact);
        check(impact.advance({},error),"actual contact queue advances");
        std::cout<<"CONTACT_CAMERA event="<<impact.crash_camera_event()<<" pairs="<<impact.pair_contacts().count<<" state="<<impact.car().collision_state<<'\n';
        check(impact.pair_impulses()>0&&impact.crash_camera_event()==6,"real car-pair response requests cinematic without a supplied trigger");
    }
    for(unsigned scenario=0;scenario<2;++scenario) {
        RaceSession local(course);const auto table=stock_240sx_chase_camera_table();
        RaceRivalSetup human;human.spec=stock_240sx_vehicle_spec();human.hull=stock_240sx_hull();
        human.pose=course.start;human.pose.ground.y+=12;human.name="HUMAN TWO";
        check(local.set_camera_table(table,error)&&local.set_human_rival(human,error,&table)&&
              local.set_local_crash_cameras(road,road,1003,error)&&local.start(error),"split camera gate fixture starts");
        std::array<GamepadFrame,2> pads{};for(auto& pad:pads)pad.pads[0].connected=true;
        while(race_car_held(local.timing()))check(local.advance_humans(pads,error),"split camera gate countdown");
        if(scenario==0)RaceWorldContactProbe::impact_placement(local);
        else RaceWorldContactProbe::split_flight(local);
        bool normal=true;
        for(unsigned frame=0;frame<(scenario?16U:1U);++frame) {
            check(local.advance_humans(pads,error),"split camera gate advances the physical world");
            normal=normal&&local.crash_camera_event()==0&&local.rival(0).crash_camera_event()==0;
            if(scenario&&frame==0) {
                const auto& p2=local.rival(0).timing().racers[0];
                const auto& world=local.timing().racers[1];
                check(!world.wrong_way&&!p2.wrong_way&&p2.wrong_way_steps==world.wrong_way_steps,
                      "guest and world agree on the first aligned frame");
            }
        }
        if(!scenario)check(local.pair_impulses()>0,"split camera gate includes a real eligible car-pair impulse");
        // PC42DA40 and retail GC8002D494 reject NumPlayers==2 before
        // accepting an event. Neither player may replace a local split view.
        check(normal,scenario?"two local players reject the periodic airborne cinematic":
                              "two local players reject the car-impact cinematic");
    }
    {
        RaceParticles particles;VehicleTrackTelemetry t;t.velocity={10,0,0};t.orientation.w=1;
        t.model.solver_dt=1.0/240;
        for(auto& wheel:t.model.wheels){wheel.contact=true;wheel.surface=1;wheel.effect_slip_velocity={10,0};}
        constexpr unsigned smoke_step=48; // Sustain slip past the original .15 s admission delay.
        for(unsigned i=1;i<=smoke_step;++i){t.step=i;particles.advance(t,stock_240sx_vehicle_spec());}
        check(particles.smoke_count()>0,"particle fixture emitted smoke");
        const auto before_particle=particles.smoke(0);t.step=smoke_step+1;t.model.solver_dt=double(1.F/60.F*.4F)/2;
        for(auto& wheel:t.model.wheels)wheel.contact=false;
        particles.advance(t,stock_240sx_vehicle_spec());
        const double expected=double(smoke_step-before_particle.born_step)*before_particle.solver_dt+t.model.solver_dt;
        check(std::abs(particles.smoke(0).elapsed_seconds-expected)<1e-12,"existing smoke ages by actual slowed solver time across the transition");
    }
    {
        RaceSession sample(course);check(sample.start(error),"statistics timing fixture starts");
        RaceWorldContactProbe::statistics_clock(sample);RaceResultStatistics stats;
        for(unsigned i=1;i<=100;++i){const_cast<RaceTimingState&>(sample.timing()).step=i;stats.observe(sample);}
        const auto values=stats.values(sample,"240SX");
        check(values.at("Data_6")=="0.17 MI","post-race distance uses actual slowed physics time rather than display frames");
    }
    {
        RaceSession sample(course);RaceRivalSetup rival;
        rival.spec=stock_240sx_vehicle_spec();rival.hull=stock_240sx_hull();rival.pose=course.start;rival.pose.ground.y+=8;rival.name="statistics-rival";
        check(sample.set_rivals({rival},error)&&sample.start(error),"independent rival statistics fixture starts");
        RaceWorldContactProbe::statistics_clock(sample);
        const_cast<VehicleState&>(sample.rival(0).car()).velocity={100,0,0};RaceResultStatistics stats;
        for(unsigned i=1;i<=100;++i){auto& timing=const_cast<RaceTimingState&>(sample.timing());timing.step=i;stats.observe(sample);stats.observe(sample);}
        const auto human=stats.values(sample,"240SX"),other=stats.values(sample,"240SX",1);
        check(human.at("Data_4")=="894.80 MPH"&&other.at("Data_4")=="223.70 MPH","each racer has its own measured top speed");
        check(human.at("Data_6")=="0.17 MI"&&other.at("Data_6")=="0.04 MI","rival distance does not copy human or count repeated observations");
        check(other.at("RacerName")=="statistics-rival - 240SX","selected racer identity comes from its roster");
        auto& timing=const_cast<RaceTimingState&>(sample.timing());timing.racers[1].status=RacerStatus::totalled;
        const auto terminal=stats.values(sample,"240SX",1);
        check(terminal.at("Data_1")=="--:--.--"&&terminal.at("Data_2")=="Totaled","native49D4C0/49D5B0 no-time placeholder and terminal reason");
        course.route.laps=2;
        RaceWorldContactProbe::result_consistency(course,rival);
        RaceWorldContactProbe::knockout_intermediate_statistics(course,rival);
        course.route.laps=3;
        RaceWorldContactProbe::knockout_mass_cut(course,rival);
        course.route.laps=1;
        RaceWorldContactProbe::knockout_statistics(course,rival);
    }
    std::cout<<"crash camera tests: "<<failures<<" failures\n";return failures?1:0;
}
