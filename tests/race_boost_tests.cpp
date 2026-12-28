#include "nfsu/race_hud.h"
#include "race_particle_batch_checks.h"
#include "nfsu/race_setup.h"
#include "nfsu/player_powertrain.h"
#include "nfsu/freeride_skyline.h"
#include "nfsu/posix_file_system.h"
#include <cmath>
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <cstring>
namespace nfsu {
struct RaceWorldContactProbe {
    static void damage_windows(const RaceSession& session,bool damaged) {
        const_cast<RaceSession&>(session).crash_windows_damaged_=damaged;
    }
};
}
using namespace nfsu;
void check(bool ok,const std::string& label) { if(!ok)throw std::runtime_error(label); }
// Mirror the prepared dynamic tail invariants enforced by deko_renderer
// open/update, using actual scene definitions across real input transitions.
void check_nitrous_gpu_package(const std::filesystem::path& root) {
    std::cout<<std::unitbuf;
    FreeDriveSkyline dress;std::string error;
    check(resolve_free_drive_skyline(root,dress,error),error);
    check(dress.performance.induction==1&&dress.performance.nitrous==3,"owner selected turbo one / nitrous three");
    for(const unsigned event:{1U,8U}) {
        std::cout<<"event="<<event<<" loading actual package\n";
        RaceGpuScene gpu;gpu.set_race_visuals(true);gpu.set_wet_road_reflections(true);
        const bool authored_purge=event==1;
        gpu.set_crash_windows(event==1);
        gpu.set_particles_enabled(authored_purge);
        check(gpu.set_original_draw_distance(true),"original distance selection");
        check(gpu.load(posix_file_system(),root,error,nullptr,nullptr,false,true,true,
                       &dress.car,&dress.dress,event,true),error);
        RaceRun run;check(run.set_event(event,error),error);
        check(run.set_free_drive(true,error)&&run.set_car("SKYLINE",error)&&
              run.set_performance_levels(dress.performance,error),error);
        check(run.prepare_metadata(root,error)&&run.start(root,gpu.track(),error),error);
        gpu.bind_damage_layouts(run.session());
        RaceGpuFrame first;check(gpu.frame(run.session(),first,error),error);
        check(validate_recorded_commands(first.commands,error),error);
        const auto* package=first.commands.package_identity();
        if(event==1) {
            const auto verify_windows=[&](const RecordedCommands& commands,std::uint32_t parts) {
                const auto& resources=commands.resource_table().resources;
                unsigned seen=0;
                for(auto i=commands.static_track_draw_count();i<commands.draw_count();++i) {
                    const auto& draw=commands.draw_view(i).definition;
                    if(draw.window_slot<0) continue;
                    const unsigned layer=draw.window_slot/6,level=car_window_level(parts,draw.window_slot%6);
                    const auto expected=level?kCrashWindowHashes[2*(level-1)+layer]:kIntactCrashWindowHashes[layer];
                    check(resources.at(draw.texture_resource).texture_hash==expected,"individual window texture");
                    seen|=1u<<(draw.window_slot%6);
                }
                check((seen&1) && (seen&~1u),"Skyline has front and other glass draws");
            };
            verify_windows(first.commands,false);
            auto& car=const_cast<VehicleState&>(run.session().car());
            for(unsigned level:{1u,2u,3u}) {
                car.panel_damage.parts=level<<16;
                check(gpu.frame(run.session(),first,error),error);
                verify_windows(first.commands,level<<16);
            }
            car.panel_damage={};
            RaceWorldContactProbe::damage_windows(run.session(),true);
            check(gpu.frame(run.session(),first,error),error);
            check(validate_recorded_commands(first.commands,error)&&first.commands.package_identity()==package,
                  "crash glass keeps prepared package identity");
            check((run.session().window_damage_parts()>>16)==0xFFF,"Skyline has six damage markers");
            verify_windows(first.commands,run.session().window_damage_parts());
            RaceWorldContactProbe::damage_windows(run.session(),false);
            check(gpu.frame(run.session(),first,error),error);
            verify_windows(first.commands,false);
        }
        const auto width=first.commands.width,height=first.commands.height;
        unsigned char clear[4];std::copy(std::begin(first.commands.clear_color),std::end(first.commands.clear_color),clear);
        std::vector<const RecordedDraw*> dynamic;
        for(auto i=first.commands.static_track_draw_count();i<first.commands.draw_count();++i)
            dynamic.push_back(&first.commands.draw_view(i).definition);
        unsigned flame_cells=0,checks=0;
        auto validate=[&](bool lit,const RaceSession* fresh=nullptr,bool purge_visible_now=false) {
            RaceGpuFrame frame;check(gpu.frame(fresh?*fresh:run.session(),frame,error),error);
            const auto& c=frame.commands;check(validate_recorded_commands(c,error),error);
            check(c.generation_valid()&&c.package_identity()==package&&c.width==width&&c.height==height&&
                  std::memcmp(c.clear_color,clear,4)==0,"prepared package identity/viewport changed");
            const auto track=c.static_track_draw_count();
            check(c.draw_count()<=gpu.draw_capacity()&&c.draw_count()-track==dynamic.size(),
                  "NOS activation changed prepared dynamic capacity");
            unsigned flames=0,visible=0,purge_slots=0,purge_visible=0;
            for(std::size_t i=0;i<dynamic.size();++i) {
                const auto view=c.draw_view(track+i);
                check(!view.track_instance && &view.definition==dynamic[i],"NOS changed prepared definition address/order");
                if(view.definition.name=="race-nitrous/purge") {
                    ++purge_slots;if(view.material.alpha[0]>0)++purge_visible;continue;
                }
                if(view.definition.name!="race-nitrous/flame")continue;
                ++flames;
                const auto& d=view.definition;
                const auto& buffer=c.resource_table().resources.at(d.vertex_resource);
                check(view.material.fallback[3]==9 && view.material.alpha[3]==0 &&
                      buffer.streamed_vertices && buffer.streamed_elements &&
                      *buffer.streamed_elements<=buffer.elements,"NOS world particle material and stream");
                unsigned born=0,quads=0;
                const auto& ps=gpu.particles();
                for(std::size_t j=0;j<ps.exhaust_count();++j) {
                    const auto& p=ps.exhaust(j);
                    check(p.water_owner==0 && p.water_node==0 && p.initial_cell<4 &&
                          p.life_ticks>=40 && p.life_ticks<=204,"stock XES_NOS_FlameA birth");
                    if(p.elapsed_seconds==0)++born;
                    flame_cells|=1U<<p.initial_cell;
                    VehicleVec3 at;double diameter,opacity;std::array<unsigned,3> tint{};
                    if(ps.visual(p,at,diameter,opacity,tint) && opacity>0)++quads;
                }
                check(born==(lit?9U:0U),"one PC 428E4F burst per tick, including the initial particle");
                check(*buffer.streamed_elements==4*quads && d.first_index==0 &&
                      d.index_count==6*std::max(1U,quads),"live flame vertex and index counts");
                check(view.submit==(quads!=0),"empty pipe must not submit stale vertices");
                if(view.submit) {
                    ++visible;
                    const auto* v=reinterpret_cast<const MeshVertex*>(buffer.data);
                    for(unsigned j=0;j<quads;++j,v+=4) {
                        check(v[0].color[3] && v[0].color[3]<128 &&
                              v[1].u-v[0].u==.5F && v[2].v-v[1].v==.5F,"flame opacity and 2x2 atlas");
                        const auto& f=c.frame.forward;
                        for(int k:{1,3})check(std::abs((v[k].px-v[0].px)*f[0]+(v[k].py-v[0].py)*f[1]-
                            (v[k].pz-v[0].pz)*f[2])<.002F,"exhaust must face camera even on a straight");
                    }
                }
            }
            check(flames==1 && (!lit || visible==1),"one stable, camera-facing exhaust batch");
            check(purge_slots==2&&purge_visible==(!authored_purge&&purge_visible_now?2U:0U),
                  "legacy purge smoke slots stay fixed");
            if(authored_purge) {
                const auto batch=nfsu::test::check_particle_batches(c,gpu.particles());
                std::size_t purge=0;
                for(std::size_t i=0;i<gpu.particles().smoke_count();++i) {
                    const auto effect=gpu.particles().smoke(i).effect;
                    purge+=effect==RaceParticleEffect::purge_first || effect==RaceParticleEffect::purge_right;
                }
                check(purge_visible_now ? purge>=12 && batch.alpha>=12 : purge==0,
                      "both authored purge descriptors feed the complete packed alpha pass");
            }
            ++checks;
        };
        validate(false);std::cout<<"initial inactive package PASS\n";
        unsigned tick=0;
        auto step=[&](std::uint32_t buttons) {
            const auto pad=race_input_frame({1,buttons,0},tick++);
            check(run.simulate(pad,error)&&run.commit(error),error);
            gpu.advance_particles(run.session());
        };
        const auto purge_button=gamepad_button_bit(GamepadButton::shoulder_left);
        while(run.session().timing().stage!=RaceStage::countdown&&tick<300)step(0);
        step(0); // An already-held button on the first input frame is latched.
        const auto grid=run.session().car().position;
        const auto eye=run.session().camera().eye;
        step(purge_button);step(purge_button);
        check(run.session().nitrous_purging()&&!run.session().nitrous_boosting(),"held grid uses purge, not boost");
        check(run.session().nitrous().remaining<run.session().nitrous().capacity,"purge uses the NOS resource");
        check(run.session().car().position.x==grid.x&&run.session().car().position.y==grid.y,"purge cannot launch the car");
        const auto grid_view_distance=[&] {
            const auto moved=run.session().camera().eye;
            return std::hypot(moved.x-eye.x,moved.y-eye.y,moved.z-eye.z);
        };
        check(grid_view_distance()>.011&&grid_view_distance()<.014,"purge moves the stationary chase view");
        if(authored_purge) {
            const auto& particles=gpu.particles();
            check(particles.smoke_count()==12,"two frames emit three puffs from both purge descriptors");
            const auto& subject=run.session();
            const auto pose=chase_subject(subject.car(),subject.spec());
            const auto& wheels=subject.spec().handling.wheels;
            const double expected=.5*(wheels[0].longitudinal+wheels[1].longitudinal)+.5944;
            for(unsigned i=0;i<2;++i) {
                const auto& point=particles.smoke(i).origin;
                const double along=(point.x-pose.origin.x)*pose.forward.x+
                    (point.y-pose.origin.y)*pose.forward.y+(point.z-pose.origin.z)*pose.forward.z;
                check(std::abs(along-expected)<.001,"purge emitter follows the native front-axle anchor");
            }
        }
        validate(true,nullptr,true);
        if(authored_purge) {
            for(unsigned i=0;i<6;++i)step(purge_button);
            check(gpu.particles().smoke_count()>16,"authored purge retained the old shared16-slot cap");
            validate(true,nullptr,true);
        }
        step(0);validate(false,nullptr,authored_purge);
        check(grid_view_distance()<.001,"released purge restores the chase view");
        while(race_car_held(run.session().timing())&&tick<300)step(0);
        check(!race_car_held(run.session().timing()),"countdown did not complete within 300 input frames");
        std::cout<<"countdown complete step="<<tick<<"\n";
        const auto gas=gamepad_button_bit(GamepadButton::trigger_right);
        const auto nos=gamepad_button_bit(GamepadButton::shoulder_left);
        step(gas);validate(false);std::cout<<"launch package PASS\n";
        for(unsigned i=0;i<8;++i){step(gas|nos);check(run.session().nitrous().active,"actual L activation");validate(true);}
        std::cout<<"activation/atlas package PASS\n";
        check(flame_cells==15,"all four atlas cells exercised without package change");
        step(gas);check(!run.session().nitrous().active,"actual L release");validate(false);
        check(gpu.particles().exhaust_count()>0,"living exhaust must fade after release");
        for(unsigned i=0;i<13;++i)step(gas);
        validate(false);
        check(gpu.particles().exhaust_count()==0,"exhaust expires within its authored lifetime");
        step(gas|nos);validate(true);
        const auto drain_frames=unsigned(std::ceil(run.session().spec().nitrous.capacity_seconds*60))+4;
        for(unsigned i=0;i<drain_frames;++i){step(gas|nos);validate(run.session().nitrous().active);}
        std::cout<<"depletion package PASS\n";
        check(run.session().nitrous().remaining==0&&!run.session().nitrous().active,"actual depletion");
        validate(false);
        step(gamepad_button_bit(GamepadButton::select));validate(false);
        // Keep the second full simulation off the Windows debug stack while
        // the first still owns its contact and rendering fixtures.
        auto fresh=std::make_unique<RaceRun>();
        check(fresh->set_event(event,error)&&fresh->set_free_drive(true,error)&&
            fresh->set_car("SKYLINE",error)&&fresh->set_performance_levels(dress.performance,error),error);
        check(fresh->prepare_metadata(root,error)&&fresh->start(root,gpu.track(),error),error);
        validate(false,&fresh->session());
        std::cout<<"event="<<event<<" prepared NOS package: "<<checks
                 <<" updates PASS; inactive/active/4cells/release/depletion/reset/re-entry\n";
    }
}

int main(int argc,char** argv) { try {
    if (argc==2 && std::string(argv[1])=="--turbo") {
        float induction,rpm,idle,maximum,effective;bool cutoff;std::uint32_t clock;
        TurboDisplayState t;
        while(std::cin>>induction>>rpm>>idle>>maximum>>effective>>cutoff>>clock
              >>t.mode>>t.value>>t.previous_seconds>>t.decay_seconds>>t.decay_start>>t.crossing_value) {
            t.update(induction,rpm,idle,maximum,effective,cutoff,clock);
            std::cout<<std::setprecision(9)<<t.mode<<' '<<t.value<<' '<<t.previous_seconds<<' '
                     <<t.decay_seconds<<' '<<t.decay_start<<' '<<t.crossing_value<<'\n';
        }
        return 0;
    }
    auto spec=stock_240sx_vehicle_spec();
    spec.nitrous={true,2,0.5F,2};
    PlayerEngineState engine;engine.angular_speed=4000.0F/9.549304F;
    VehicleInput input;input.nitrous_active=true;input.nitrous_clock=20000;
    const auto base=player_engine_torque(spec.handling,engine,kVehicleGearFirst,1);
    const auto boost=player_engine_torque(spec.handling,engine,kVehicleGearFirst,1,&input,spec.nitrous.rate);
    check(boost>base,"active nitrous must add crank torque");
    const auto idle=player_engine_torque(spec.handling,engine,kVehicleGearFirst,0,&input,spec.nitrous.rate);
    check(idle>player_engine_torque(spec.handling,engine,kVehicleGearFirst,0),"original additive term survives throttle release");
    input.nitrous_active=false;
    check(player_engine_torque(spec.handling,engine,kVehicleGearFirst,1,&input,spec.nitrous.rate)==base,
          "inactive torque must be unchanged");
    VehicleTrackCourse course;std::string error;
    check(build_vehicle_proving_ground(course,error),"course");
    // Several simultaneous full sessions otherwise consume almost the entire
    // 2 MiB Windows debug stack before the real contact solver is entered.
    auto a_owner=std::make_unique<RaceSession>(course,spec);
    auto b_owner=std::make_unique<RaceSession>(course,spec);
    auto& a=*a_owner;auto& b=*b_owner;
    check(a.start(error)&&b.start(error),"boost sessions");
    unsigned tick=0;
    while(race_car_held(a.timing())) {
        const auto p=race_input_frame({1,0,0},tick++);
        check(a.advance(p,error)&&b.advance(p,error),"countdown");
        check(a.nitrous().remaining==8000 && !a.nitrous().active,"countdown preserves charge");
    }
    const auto gas=gamepad_button_bit(GamepadButton::trigger_right),nos=gamepad_button_bit(GamepadButton::shoulder_left);
    auto grid_stock_owner=std::make_unique<RaceSession>(course,spec);
    auto grid_purge_owner=std::make_unique<RaceSession>(course,spec);
    auto& grid_stock=*grid_stock_owner;auto& grid_purge=*grid_purge_owner;
    check(grid_stock.start(error)&&grid_purge.start(error),error);
    unsigned grid_tick=0;
    while(grid_stock.timing().stage!=RaceStage::countdown) {
        const auto neutral=race_input_frame({1,0,0},grid_tick++);
        check(grid_stock.advance(neutral,error)&&grid_purge.advance(neutral,error),error);
    }
    const auto neutral=race_input_frame({1,0,0},grid_tick++);
    check(grid_stock.advance(neutral,error)&&grid_purge.advance(neutral,error),error);
    const auto press=race_input_frame({1,nos,0},grid_tick);
    check(grid_stock.advance(race_input_frame({1,0,0},grid_tick),error)&&grid_purge.advance(press,error),error);
    check(grid_purge.nitrous_purging()&&grid_purge.car().gear==kVehicleGearNeutral,
          "pre-GO NOS stays in neutral");
    check(grid_purge.physics_telemetry()[0].model.engine_torque>
          grid_stock.physics_telemetry()[0].model.engine_torque,"purge adds torque to the held engine");
    check(grid_purge.car().position.x==grid_stock.car().position.x&&
          grid_purge.car().position.y==grid_stock.car().position.y&&
          grid_purge.car().position.z==grid_stock.car().position.z,"purge leaves grid pose fixed");
    auto p=race_input_frame({1,gas,0},tick++);check(a.advance(p,error)&&b.advance(p,error),"launch");
    p=race_input_frame({1,gas,0},tick++);auto boosted=p;boosted.pads[0].buttons|=nos;
    check(a.advance(boosted,error)&&b.advance(p,error),"L activation");
    check(a.nitrous().active,"L enables nitrous");
    check(a.physics_telemetry()[0].model.engine_torque>b.physics_telemetry()[0].model.engine_torque,
          "boost must reach actual physics crank torque");
    check(a.car().gear==b.car().gear,"L must not also downshift");
    std::cout<<"crank before="<<b.physics_telemetry()[0].model.engine_torque
             <<" boosted="<<a.physics_telemetry()[0].model.engine_torque<<" Nm\n";
    check(a.advance(boosted,error),"held boost");
    check(a.nitrous().remaining<8000,"held charge consumption");
    check(a.advance(p,error)&&!a.nitrous().active,"release stops boost");
    const auto left=a.nitrous().remaining;
    auto reset=p;reset.pads[0].buttons=gamepad_button_bit(GamepadButton::select);
    check(a.advance(reset,error)&&a.nitrous().remaining==left,"pose reset must not refill nitrous");
    auto fresh=std::make_unique<RaceSession>(course,spec);
    check(fresh->start(error)&&fresh->nitrous().remaining==8000,"new session fills charge");
    for(unsigned i=0;i<160;++i)check(a.advance(boosted,error),"depletion");
    check(!a.nitrous().active&&a.nitrous().remaining==0,"empty bottle cannot boost");
    if(argc==2) {
        auto purge_owner=std::make_unique<RaceSession>(course,spec);auto& purge=*purge_owner;
        check(purge.prepare_style(argv[1],error)&&purge.start(error),error);
        unsigned purge_tick=0;
        const auto step_purge=[&](std::uint32_t buttons) {
            check(purge.advance(race_input_frame({1,buttons,0},purge_tick++),error),error);
        };
        while(purge.timing().stage!=RaceStage::countdown&&purge_tick<300)step_purge(0);
        step_purge(0);step_purge(nos);step_purge(nos);
        check(purge.style().total()==150&&purge.style().notice()&&purge.style().notice()->kind==14,"original NOS Purge style award");
        step_purge(0);step_purge(nos);
        check(purge.style().total()==150&&purge.style().item(14).count==1,"purge award is limited to one");
        check_nitrous_gpu_package(std::filesystem::path(argv[1]));
        VehicleUpgradeLevels stock,levels;levels.induction=levels.nitrous=1;
        VehicleSpec before,after;
        const auto global=std::filesystem::path(argv[1])/"Global/GLOBALB.BUN";
        check(load_race_vehicle_spec(global,"SKYLINE",stock,before,error),error);
        check(load_race_vehicle_spec(global,"SKYLINE",levels,after,error),error);
        check(after.nitrous.installed&&after.nitrous.capacity_seconds>0&&after.nitrous.rate>0,"Skyline nitrous installed");
        check(after.nitrous.count==2,"level one selects original two-bar NOS indicator");
        check(after.handling.torque!=before.handling.torque,"Skyline turbo changes original torque curve");
        check(after.handling.mass==before.handling.mass&&after.handling.gear_ratios==before.handling.gear_ratios,
              "boost upgrades preserve mass and gearbox");
        RaceHudAtlas atlas;check(load_race_hud_atlas(argv[1],atlas,error,true,true),error);
        check(atlas.boost_ready&&atlas.lap_ready,"retail boost artwork loads");
        RaceHudFrame empty,full;
        build_race_hud_frame_for_car(a.car(),spec.handling.max_rpm,spec.handling.redline_rpm,1280,720,empty);full=empty;
        append_race_boost_hud(atlas,{8000,0,false,false},true,0,1280,720,empty,after.nitrous.count);
        append_race_boost_hud(atlas,{8000,8000,false,true},true,0,1280,720,full,after.nitrous.count);
        check(empty.quads==full.quads&&std::memcmp(empty.vertices.data(),full.vertices.data(),sizeof(empty.vertices))!=0,
              "charge must visibly change original NOS artwork");
        // Original SR_NOS_Text is independent of charge and turbo presence.
        // Its diagonal lettering is in the original texture, not font glyphs.
        for(unsigned bars:{2U,6U}) {
            RaceHudFrame charged,depleted,absent;
            append_race_boost_hud(atlas,{8000,8000,false,true},false,0,1280,720,charged,bars);
            append_race_boost_hud(atlas,{8000,0,false,false},false,0,1280,720,depleted,bars);
            append_race_boost_hud(atlas,{},false,0,1280,720,absent,bars);
            check(charged.quads==bars+1 && depleted.quads==bars+1 && absent.quads==0,
                  "N2O present with installed empty/full bottle, absent when uninstalled");
            const auto* a=charged.vertices.data()+bars*4;
            const auto* b=depleted.vertices.data()+bars*4;
            check(std::memcmp(a,b,4*sizeof(*a))==0,"N2O label does not fade as charge drains");
            check(std::abs(a[0].px-1084.6685F)<.001F && std::abs(a[0].py-547.6676F)<.001F &&
                  std::abs(a[2].px-1191.3352F)<.001F && std::abs(a[2].py-654.3342F)<.001F,
                  "N2O uses original 64x64 SAT relative to gauge needle");
        }
        VehicleUpgradeLevels turbo_only;turbo_only.induction=1;
        VehicleSpec civic;
        check(load_race_vehicle_spec(global,"CIVIC",turbo_only,civic,error),error);
        check(!civic.nitrous.installed,"Civic turbo-only witness must have no NOS");
        RaceHudAtlas civic_atlas;
        check(load_race_hud_atlas(argv[1],civic_atlas,error,true,race_hud_uses_boost_atlas(civic)),error);
        check(civic_atlas.boost_ready,"Civic turbo without NOS must load boost artwork");
        auto civic_race_owner=std::make_unique<RaceSession>(course,civic);auto& civic_race=*civic_race_owner;
        check(civic_race.start(error),error);
        for(unsigned width:{960U,1280U}) {
            RaceHudFrame frame;
            build_race_hud_frame(civic_race,civic_atlas,width,width*9/16,frame);
            bool needle=false;
            for(unsigned q=0;q<frame.quads;++q) {
                const auto& v=frame.vertices[q*4];
                if(std::abs(v.u*kRaceHudAtlasWidth-704.F)<.01F &&
                   std::abs(v.v*civic_atlas.height-270.F)<.01F)needle=true;
            }
            check(needle,"turbo needle must be drawn for Civic without NOS");
        }
        std::cout<<"Skyline capacity="<<after.nitrous.capacity_seconds<<" s count="<<after.nitrous.count
                 <<" rate="<<after.nitrous.rate<<" turbo max="<<*std::max_element(after.induction.begin(),after.induction.end())<<'\n';
    }
    std::cout<<"PASS: integrated boost, resource lifecycle and HUD\n";return 0;
} catch(const std::exception& e) {std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;} }
