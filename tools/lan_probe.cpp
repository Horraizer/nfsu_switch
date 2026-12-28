#include "nfsu/lan_link.h"
#include "nfsu/deko_speed_blur.h"
#include "nfsu/lan_race.h"
#include "nfsu/arg_path.h"
#include "nfsu/sha256.h"
#include "nfsu/lan_scene.h"
#include "nfsu/texture.h"
#include "nfsu/career.h"
#include "../switch/race_input.h"
#include "../tests/race_particle_batch_checks.h"
#include "../tests/race_particle_owner_checks.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <stdexcept>

namespace nfsu {
// FX-only witnesses after a real world step; no vehicle state is modified.
struct RaceWorldContactProbe {
    static void separate_scores(const RaceSession& session,const RaceHudAtlas& atlas) {
        auto& guest=const_cast<RaceSession&>(session.rival(0));
        if(session.player_name()!="PLAYER 1"||guest.player_name()!="PLAYER 2"||
           !session.style().ready()||!guest.style().ready())throw std::runtime_error("missing local player HUD data");
        auto snapshot=[&](unsigned player) {
            RaceHudFrame frame{};
            build_race_hud_frame(session,atlas,640,720,frame,false,player);
            return frame;
        };
        const auto identical=[](const RaceHudFrame& a,const RaceHudFrame& b) {
            return a.quads==b.quads&&!std::memcmp(a.vertices.data(),b.vertices.data(),4*a.quads*sizeof(TrackVertex));
        };
        const auto before=snapshot(0),other=snapshot(1);
        auto saved=guest.style_;
        // The launch may have already scored its one allowed bonus. Vary
        // the banked amount directly without re-triggering that limited rule.
        const_cast<RaceStyleItem&>(guest.style_.item(14)).total+=123;
        guest.style_.update(session.timing().now_ticks,0);
        if(guest.style_.total()!=saved.total()+123)throw std::runtime_error("P2 score witness was not banked");
        const bool independent=identical(before,snapshot(0))&&!identical(other,snapshot(1));
        guest.style_=std::move(saved);
        if(!independent)throw std::runtime_error("changing P2 style must update only P2 HUD");
    }
    static void crash_windows(RaceSession& driver,bool active) {
        driver.crash_windows_damaged_=active;
    }
    static void quiet_fx(RaceSession& driver) {
        for(auto& t:driver.track_telemetry_) {
            t.reset=VehicleTrackReset::none;t.model.owner_speeds.magnitude=0;t.audio_contact_count=0;
            for(auto& w:t.model.wheels){w.contact=false;w.effect_slip_velocity={};}
        }
    }
    static void wall_fx(RaceSession& driver,std::uint32_t polygon,unsigned owner) {
        quiet_fx(driver);const auto origin=driver.telemetry().position;
        for(auto& t:driver.track_telemetry_)for(unsigned i=0;i<2;++i) {
            auto& c=t.audio_contacts[t.audio_contact_count++];c={};c.polygon=polygon;
            c.point={origin.x+1+i,origin.y+i,origin.z};c.normal={0,0,1};c.impulse={15,0,0};
            c.audio_order=100*owner+i+1;c.event_step=static_cast<std::uint32_t>(driver.timing().step);
        }
    }
    static void reset_fx(RaceSession& driver,unsigned slice) {
        driver.track_telemetry_.at(slice).reset=VehicleTrackReset::manual;
    }
    static void slipping(RaceSession& session) {
        auto& t=session.track_telemetry_.back();
        t.reset=VehicleTrackReset::none;t.model.owner_speeds.magnitude=50;
        for(unsigned i=0;i<4;++i) {
            auto& w=t.model.wheels[i];w.contact=true;w.surface=1;
            w.ground_normal={0,0,1};
            w.ground_point={t.position.x+.2*i,t.position.y,t.position.z};
            w.effect_slip_velocity={80,0};
        }
    }
};
}
using namespace nfsu;
namespace {
std::uint64_t now_us(){return std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
void require(bool okay,const std::string& error){if(!okay)throw std::runtime_error(error);}
void check_split_effects(LanScene& scene,LanRaceWorld& world,RaceGpuFrame& frame,RaceHudFrame& hud,
                         std::string& error) {
    scene.begin_split_presentation(world);
    const auto& session=world.session();
    require(session.spec().damage_layout.ready() && session.rival(0).spec().damage_layout.ready(),
            "both local car damage layouts must be bound");
    auto windows=[](const RecordedCommands& commands) {
        std::array<std::vector<std::size_t>,2> textures;
        for(auto i=commands.static_track_draw_count();i<commands.draw_count();++i) {
            const auto& d=commands.draw_view(i).definition;
            if(d.window_slot<0)continue;
            if(d.name.find("race-car/")==0)textures[0].push_back(d.texture_resource);
            if(d.name.find("rival1/")==0)textures[1].push_back(d.texture_resource);
        }
        return textures;
    };
    const auto intact=windows(frame.commands);
    require(!intact[0].empty() && !intact[1].empty(),"both players need glass draws");
    for(unsigned pass=0;pass<8;++pass) {
        for(unsigned player=0;player<2;++player) {
            auto& actor=const_cast<RaceSession&>(player?session.rival(0):session);
            RaceWorldContactProbe::crash_windows(actor,pass==player+1);
        }
        for(unsigned player=0;player<2;++player) {
            const auto layout=pass<4?SplitLayout::stacked:SplitLayout::side_by_side;
            require(scene.split_frame(session,player,frame,hud,error,false,layout),error);
            const auto& c=frame.commands;
            require(validate_recorded_commands(c,error),error);
            const auto mask=pass?1U<<((pass-1)%6):63U;
            require(c.race_environment && (c.frame.options[2]&32U) && c.cube_face_mask==mask &&
                    !c.frontend_cube_draws.empty(),"split camera did not initialize or rotate its own environment");
            for(const auto& draw:c.frontend_cube_draws)
                require(draw.frontend_sprite_view>=10 && draw.frontend_sprite_view<16 &&
                        (mask&(1U<<(draw.frontend_sprite_view-10))),"split capture touched an inactive face");
            require((c.frame.options[2]&2U) && c.reflection_draw_count(),"wet road default missing");
            require(!deko_speed_blur_enabled(true,c.race_environment,false,true,c.borrowed()),"split speed blur enabled");
            const auto current=windows(c);
            for(unsigned i=0;i<2;++i)
                require((current[i]!=intact[i])==(pass==i+1),"window damage crossed local cars or did not reset");
            bool first=false,second=false,streak=false;
            for(auto i=c.static_track_draw_count();i<c.draw_count();++i) {
                const auto draw=c.draw_view(i);
                first|=draw.definition.name=="race-shadow/shadow silhouette";
                second|=draw.definition.name=="rival1/shadow silhouette";
                streak|=draw.submit && draw.material.alpha[3]==5.F;
            }
            require(first && second && streak,"split shadow or light-history commands missing");
        }
    }
    std::cout<<"PASS split independent environment cycles, glass, shadows, lights, wet road and no speed blur"<<std::endl;
}
void check_split_modes(const std::filesystem::path& root,const CareerCatalog& catalog,
                       const LanRaceOptions& selection,std::string& error) {
    for(const auto mode:{QuickRaceMode::drag,QuickRaceMode::drift}) {
        const bool drag=mode==QuickRaceMode::drag;
        const auto choices=catalog.quick_courses(mode);
        require(!choices.empty(),"split-screen drag/drift roster is empty");
        bool checked_hud=false;
        for(const auto index:choices) {
            const auto& route=catalog.free_courses().at(index);
            std::cout<<"Local "<<(drag?"drag":"drift")<<" track "<<route.track<<
                " direction "<<route.direction<<" (event "<<route.event<<")"<<std::endl;
            auto options=selection;
            options.laps=drag?1:2;
            const unsigned density=drag&&!checked_hud?2:0;
            LocalRaceTraffic traffic;
            require(traffic.load(root,route.event,route.round,density,error),error);
            LanRaceWorld world;
            require(world.load_local(root,route.event,route.round,mode,options,error,density,traffic.physics),error);
            const auto expected=drag?RaceSteering::recovered_predicate0:RaceSteering::recovered_predicate1;
            require(world.session().steering_mode()==expected&&world.session().rival(0).steering_mode()==expected,
                "both local drivers use the selected race mode's steering");
            const auto& session=world.session();
            const auto& guest=session.rival(0);
            require(session.human_rival()&&session.rival_count()==1&&session.timing_config().humans==2,
                "split drag/drift added an AI opponent");
            require(session.is_drag()==drag&&guest.is_drag()==drag&&session.is_drift()==!drag&&guest.is_drift()==!drag,
                "split drag/drift rules must reach both players");
            require((session.car().gearbox==VehicleGearbox::manual)==drag&&
                    (guest.car().gearbox==VehicleGearbox::manual)==drag,"split drag manual transmission");
            const auto no_virtual_opponents=[](const RaceSession& driver) {
                const auto& rows=driver.drift_competition().standings();
                return std::all_of(rows.begin(),rows.end(),[](const auto& entry){return entry.name.empty();});
            };
            if(!drag)require(session.camera().pov==4&&guest.camera().pov==4&&
                session.style().rule(0).enabled&&guest.style().rule(0).enabled&&
                no_virtual_opponents(session)&&no_virtual_opponents(guest),
                "split drift uses the per-player camera and scoring without simulated rivals");
            std::array<GamepadFrame,2> input{};
            const auto gas=gamepad_button_bit(GamepadButton::trigger_right);
            for(auto& player:input)player.pads[0].connected=true;
            unsigned steps=0;
            while(!world.snapshot().go&&steps++<480)require(world.advance(input,error),error);
            require(world.snapshot().go,"split drag/drift did not reach GO");
            input[0].pads[0].buttons=gas;
            for(unsigned i=0;i<24;++i)require(world.advance(input,error),error);
            require(world.snapshot().cars[0].throttle>.9F&&world.snapshot().cars[1].throttle==0,
                "split drag/drift did not keep the two inputs separate");
            if(drag) {
                // Folded X is the single Joy-Con's upshift. The other
                // player requests a new song on a full pad at the same time.
                input[0].pads[0].buttons|=switch_race_buttons(kNpadButtonX,true);
                input[1].pads[0].buttons=switch_race_buttons(kNpadButtonR);
                const int other=guest.car().gear;
                const int first=session.car().gear;
                require(world.advance(input,error),error);
                input[0].pads[0].buttons=gas;
                input[1].pads[0].buttons=0;
                for(unsigned i=0;i<20;++i)require(world.advance(input,error),error);
                require(session.car().gear==first+1&&guest.car().gear==other,
                    "a drag shift must advance only the selected controller's gearbox");
            }
            if(checked_hud)continue;
            auto scene=std::make_unique<LanScene>();
            require(scene->load_local(root,route.event,route.round,mode,options,world.models(),error,std::move(traffic.visuals)),error);
            require(scene->check_local_budget(session,0,error),error);
            scene->begin_split_presentation(world);
            require(drag?!scene->atlas().drag_objects.empty()&&!scene->atlas().second_drag_objects.empty():
                scene->atlas().drift_ready,"split drag/drift is missing its HUD assets");
            RaceGpuFrame frame;
            std::array<RaceHudFrame,2> hud;
            for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(session,player,frame,hud[player],error),error);
                require(frame.track_draws&&frame.car_draws&&hud[player].quads&&
                    validate_recorded_commands(frame.commands,error),error);
                require(std::abs(hud[player].readout.engine_rpm-world.snapshot().cars[player].rpm)<.1F,
                    "split drag/drift HUD reads a different player");
            }
            if(drag)require(hud[0].drag_gear!=hud[1].drag_gear,"split drag HUD shares gear state");
            for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(session,player,frame,hud[player],error,false,SplitLayout::side_by_side),error);
                require(frame.commands.width==1280&&frame.commands.height==720&&
                        std::abs(frame.commands.frame.projection[0]*640-frame.commands.frame.projection[1]*720)<.001F&&
                        hud[player].quads&&validate_recorded_commands(frame.commands,error),
                        "side-by-side drag/drift camera and HUD must use the narrow view");
            }
            // Use the existing finish probe to publish a legal course crossing
            // for P1. P2 still drives and has a separate finish and score.
            require(const_cast<RaceSession&>(session).arm_finish_probe(error),error);
            require(world.advance(input,error),error);
            require(session.timing().racers[0].finish_valid&&!session.timing().racers[1].finish_valid&&
                session.timing().outcome==RaceOutcome::running,
                "P1 finishing must not end the other player's race");
            if(!drag)require(session.style().item(0).total>0&&guest.style().item(0).total==0,
                "banked drift points must stay with the driver who earned them");
            input[0].pads[0].buttons=0;input[1].pads[0].buttons=gas;
            require(world.advance(input,error),error);
            require(world.snapshot().cars[1].throttle>.9F,"P2 lost control after P1 finished");
            require(scene->split_frame(session,0,frame,hud[0],error),error);
            checked_hud=true;
        }
    }
    std::cout<<"PASS local split-screen drag and drift"<<std::endl;
}
void check_split(const std::filesystem::path& root, std::string& error) {
    CareerCatalog catalog;
    require(catalog.load_free_drive(root,error),error);
    LanRaceOptions options;
    options.laps=1;options.tier=1;
    options.rides[0].car=bin_hash("CIVIC");
    options.rides[1].car=bin_hash("MIATA");
    for(const auto mode:{QuickRaceMode::circuit,QuickRaceMode::sprint}){
        const auto choices=catalog.quick_courses(mode);
        require(!choices.empty(),"split-screen race type has no tracks");
        const auto reverse=std::find_if(choices.begin(),choices.end(),[&](unsigned index){
            return catalog.free_courses()[index].direction==1;
        });
        const auto& route=catalog.free_courses().at(mode==QuickRaceMode::sprint&&reverse!=choices.end()?*reverse:choices.front());
        const unsigned density=mode==QuickRaceMode::sprint?3:0;
        LocalRaceTraffic traffic;
        require(traffic.load(root,route.event,route.round,density,error),error);
        LanRaceWorld world;
        require(world.load_local(root,route.event,route.round,mode,options,error,density,traffic.physics),error);
        if(density) {
            auto retry=std::make_unique<LanRaceWorld>();
            require(retry->load_local(root,route.event,route.round,mode,options,error,density,traffic.physics,true),error);
            std::array<GamepadFrame,2> pads{};
            for(auto& pad:pads)pad.pads[0].connected=true;
            const auto* road=retry->session().traffic();
            require(road&&!road->actors().empty(),"split retry needs traffic");
            std::vector<VehicleVec3> grid;
            for(const auto& actor:road->actors())grid.push_back(actor.car.position);
            unsigned held=0,live=0;
            bool moved=false;
            for(unsigned step=0;step<600&&live<30;++step) {
                require(retry->advance(pads,error),error);
                const bool parked=race_car_held(retry->session().timing());
                if(parked)++held;else ++live;
                for(unsigned i=0;i<grid.size();++i)if(road->actors()[i].active) {
                    const auto& p=road->actors()[i].car.position;
                    if(std::hypot(p.x-grid[i].x,p.y-grid[i].y)>.001) {
                        require(!parked,"split retry traffic advanced before GO");
                        moved=true;
                    }
                }
            }
            require(held&&live&&moved,"split retry must release traffic after GO");
        }
        require(world.models()[0]=="CIVIC"&&world.models()[1]=="MIATA","split-screen model mapping");
        require(world.session().leaderboard_ready(),"local road race needs a checkpoint time map");
        require(world.session().steering_mode()==RaceSteering::recovered_predicate0&&
            world.session().rival(0).steering_mode()==RaceSteering::recovered_predicate0,
            "both local road racers use ordinary countersteering");
        require(world.session().course().route.point_to_point==(mode==QuickRaceMode::sprint)&&
            world.session().course().route.laps==1,"split-screen route does not match selected mode");
        const auto* active_traffic=world.session().traffic();
        require(world.session().rival_count()==1&&world.session().timing().racers.size()==2,
            "split-screen must have two human racers and no AI opponents");
        require(density?(active_traffic&&!traffic.physics.empty()&&active_traffic->actors().size()==traffic.physics.size()):!active_traffic,
            "traffic selector did not control the civilian roster");
        require(world.session().props()!=nullptr,"split-screen world has no movable scenery");
        auto scene=std::make_unique<LanScene>();
        require(scene->load_local(root,route.event,route.round,mode,options,world.models(),error,std::move(traffic.visuals)),error);
        require(scene->check_local_budget(world.session(),0,error),error);
        const auto signal_frame=[](const RecordedCommands& commands){
            const auto& resources=commands.resource_table().resources;
            for(std::size_t n=0;n<commands.texture_alias_count();++n) {
                const auto alias=commands.texture_alias(n);
                if(resources.at(alias.resource).texture_hash==0x81792362U)
                    return resources.at(alias.frame).texture_hash;
            }
            return 0U;
        };
        RaceGpuFrame grid_frame;
        RaceHudFrame grid_hud;
        require(scene->split_frame(world.session(),0,grid_frame,grid_hud,error),error);
        check_split_effects(*scene,world,grid_frame,grid_hud,error);
        const auto first_signal=signal_frame(grid_frame.commands);
        require(first_signal!=0,"authored traffic light texture animation is absent");
        std::array<GamepadFrame,2> input{};
        for(auto& player:input)player.pads[0].connected=true;
        const auto gas=gamepad_button_bit(GamepadButton::trigger_right);
        const auto nos=switch_race_buttons(kNpadButtonA);
        for(auto& player:input)player.pads[0].buttons=gas|nos;
        require(world.advance(input,error),error);
        scene->advance_local_effects(world.session());
        require(world.session().nitrous_purging()&&world.session().rival(0).nitrous_purging(),
            "the A button must purge on both cars before GO");
        std::array<bool,2> purge_drawn{};
        for(unsigned step=1;step<=31;++step) {
            require(world.advance(input,error),error);
            scene->advance_local_effects(world.session());
            if(step%4!=0&&step!=31)continue;
            for(unsigned i=0;i<2;++i) {
                require(scene->split_frame(world.session(),i,grid_frame,grid_hud,error),error);
                if(step==31)require(signal_frame(grid_frame.commands)!=0&&signal_frame(grid_frame.commands)!=first_signal,
                    "split-screen traffic light animation did not advance");
                const auto batch=nfsu::test::check_particle_batches(grid_frame.commands,scene->particles());
                for(unsigned owner=0;owner<2;++owner)purge_drawn[owner]|=batch.owners[owner];
            }
        }
        require(purge_drawn[0]&&purge_drawn[1],"each car must produce visible purge particles");
        for(unsigned active:{0U,1U}){
            input[active].pads[0].buttons=gas;
            input[1-active].pads[0].buttons=0;
            for(unsigned step=0;step<(active?60U:300U);++step) {
                require(world.advance(input,error),error);
                scene->advance_local_effects(world.session());
            }
            const auto state=world.snapshot();
            require(state.go&&state.cars[active].throttle>.9F&&
                state.cars[1-active].throttle==0.F,"split-screen throttle reached the wrong racer");
            require(world.session().work().rival_driver_updates==0,"split-screen invoked a computer driver");
        }
        if(active_traffic)require(std::any_of(active_traffic->actors().begin(),active_traffic->actors().end(),
            [](const auto& actor){return actor.active&&std::abs(actor.car.velocity.x)+std::abs(actor.car.velocity.y)>0.5F;}),"local traffic did not move");
        input[0].pads[0].buttons=gas|nos;
        input[1].pads[0].buttons=gas|nos|switch_race_buttons(kNpadButtonX);
        for(unsigned step=0;step<6;++step) {
            require(world.advance(input,error),error);
            scene->advance_local_effects(world.session());
        }
        const auto state=world.snapshot();
        RaceWorldContactProbe::separate_scores(world.session(),scene->atlas());
        require(state.cars[0].nitrous_active&&state.cars[1].nitrous_active&&
                state.cars[0].nitrous_remaining<state.cars[0].nitrous_capacity&&
                state.cars[1].nitrous_remaining<state.cars[1].nitrous_capacity,
            "local boost must reach both powertrains");
        require(world.session().camera().pov==0&&world.session().rival(0).camera().pov!=0,
            "split-screen camera selection crossed player slots");
        std::array<RaceGpuFrame,2> frames;
        RaceHudFrame hud;
        for(unsigned i=0;i<2;++i) {
            auto& frame=frames[i];
            require(scene->split_frame(world.session(),i,frame,hud,error),error);
            require(frame.track_draws&&frame.car_draws&&frame.particle_draws>=kRaceVehicleParticleDraws&&
                validate_recorded_commands(frame.commands,error),error);
            unsigned flames=0;
            for(std::size_t draw=0;draw<frame.commands.draw_count();++draw) {
                const auto view=frame.commands.draw_view(draw);
                if(view.definition.name=="race-nitrous/flame"&&view.submit)++flames;
            }
            require(flames>=2,"both cars need visible exhaust flames");
            if(i) {
                std::vector<const RecordedDraw*> definitions;
                for(auto draw=frame.commands.static_track_draw_count();draw<frame.commands.draw_count();++draw)
                    definitions.push_back(&frame.commands.draw_view(draw).definition);
                RaceGpuFrame next;
                require(scene->split_frame(world.session(),0,next,hud,error)&&
                    validate_prepared_dynamic_prefix(definitions,next.commands,error),error);
                require(scene->split_frame(world.session(),i,frame,hud,error),error);
            }
            require(frame.commands.width==1280&&frame.commands.height==720&&
                std::abs(frame.commands.frame.projection[0]*1280-frame.commands.frame.projection[1]*360)<.001F,
                "split-screen projection must preserve square pixels");
            require(hud.quads&&std::abs(hud.readout.engine_rpm-state.cars[i].rpm)<.1,
                "split-screen HUD reads the wrong racer");
            for(unsigned v=0;v<hud.quads*4;++v){
                const auto& vertex=hud.vertices[v];
                require(std::isfinite(vertex.px)&&std::isfinite(vertex.py)&&
                    vertex.px>=-128&&vertex.px<=1408&&vertex.py>=-128&&vertex.py<=488,
                    "split-screen HUD geometry is outside the clipped view");
            }
            if(i)require(!frames[0].commands.generation_valid()&&
                frames[1].commands.package_identity()==frames[0].commands.package_identity(),
                "split-screen must reuse the immutable track and car package");
        }
        const auto& first=frames[0].commands.frame;
        const auto& second=frames[1].commands.frame;
        require(!std::equal(std::begin(first.eye),std::end(first.eye),std::begin(second.eye)),
            "split-screen cameras record identical views");
        // Exercise the real split owner, not two isolated particle objects.
        std::size_t peak_particles=0;std::array<bool,2> tyre_owners{};
        RaceParticle oldest;bool have_oldest=false;
        const auto first_fx_step=world.session().telemetry().step;
        for(unsigned step=0;step<120;++step) {
            require(world.advance(input,error),error);
            auto& primary=const_cast<RaceSession&>(world.session());
            RaceWorldContactProbe::slipping(primary);
            RaceWorldContactProbe::slipping(const_cast<RaceSession&>(primary.rival(0)));
            scene->advance_local_effects(primary);
            const auto& p=scene->particles();
            const auto live=p.smoke_count()+p.spark_count()+p.water_count()+
                p.environment_alpha_count()+p.environment_additive_count();
            require(live<=kRaceWaterPool,"split players and environment exceeded the global native1000 pool");
            peak_particles=std::max(peak_particles,live);
            for(std::size_t j=0;j<p.smoke_count();++j) {
                const auto& puff=p.smoke(j);
                if(puff.effect!=RaceParticleEffect::road)continue;
                if(puff.water_owner<2)tyre_owners[puff.water_owner]=true;
                if(!have_oldest && puff.born_step>first_fx_step){oldest=puff;have_oldest=true;}
            }
            // Both views and repeated callbacks consume the same world state.
            if(step%20==0 || step==119)for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(primary,player,grid_frame,hud,error),error);
                nfsu::test::check_particle_batches(grid_frame.commands,p);
                require(validate_recorded_commands(grid_frame.commands,error),error);
                scene->advance_local_effects(primary);
                require(live==p.smoke_count()+p.spark_count()+p.water_count()+
                    p.environment_alpha_count()+p.environment_additive_count(),"second split view emitted particles again");
            }
        }
        const auto& saturated=scene->particles();bool retained=false;
        for(std::size_t j=0;j<saturated.smoke_count();++j) {
            const auto& p=saturated.smoke(j);
            retained|=have_oldest && p.born_step==oldest.born_step && p.water_owner==oldest.water_owner &&
                p.origin.x==oldest.origin.x && p.effect==oldest.effect;
        }
        std::cout<<"split saturation witnesses: peak="<<peak_particles<<" owners="<<tyre_owners[0]<<tyre_owners[1]
                 <<" oldest="<<have_oldest<<" retained="<<retained<<std::endl;
        require(peak_particles==kRaceWaterPool && tyre_owners[0] && tyre_owners[1] && retained,
            "split saturation must retain both players and live smoke at the shared ceiling");
        require(scene->check_local_budget(world.session(),0,error),error);
        std::cout<<"PASS split shared-pool saturation mode="<<int(mode)<<" peak="<<peak_particles<<std::endl;
        for(unsigned owner=0;owner<2;++owner) {
            if(owner)for(unsigned i=0;i<12;++i) {
                require(world.advance(input,error),error);
                auto& driver=const_cast<RaceSession&>(world.session());
                RaceWorldContactProbe::quiet_fx(driver);
                RaceWorldContactProbe::quiet_fx(const_cast<RaceSession&>(driver.rival(0)));
                RaceWorldContactProbe::slipping(driver);
                RaceWorldContactProbe::slipping(const_cast<RaceSession&>(driver.rival(0)));
                scene->advance_local_effects(driver);
            }
            const auto before=nfsu::test::before_owner_reset(scene->particles(),owner,world.session().world_frame_seconds());
            require(before.owned_vehicle && !before.others.empty(),"split reset needs live particles from both players");
            require(world.advance(input,error),error);
            auto& driver=const_cast<RaceSession&>(world.session());
            auto& other=const_cast<RaceSession&>(driver.rival(0));
            RaceWorldContactProbe::quiet_fx(driver);RaceWorldContactProbe::quiet_fx(other);
            RaceWorldContactProbe::reset_fx(owner?other:driver,owner?1:3);
            scene->advance_local_effects(driver);
            nfsu::test::check_owner_reset(scene->particles(),owner,before);
            for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(driver,player,grid_frame,hud,error),error);
                nfsu::test::check_particle_batches(grid_frame.commands,scene->particles());
            }
            std::cout<<"PASS split addressable reset owner="<<owner<<" prior="<<before.owned_vehicle<<std::endl;
        }
        {
            require(world.advance(input,error),error);
            auto& driver=const_cast<RaceSession&>(world.session());
            const auto& polygons=driver.course().world.collision.polygons;
            const auto wall=std::find_if(polygons.begin(),polygons.end(),[](const auto& p){return p.unknown0[2]==20;});
            require(wall!=polygons.end(),"split wall event witness needs a solid-wall material");
            RaceWorldContactProbe::wall_fx(driver,std::uint32_t(wall-polygons.begin()),0);
            RaceWorldContactProbe::wall_fx(const_cast<RaceSession&>(driver.rival(0)),std::uint32_t(wall-polygons.begin()),1);
            scene->advance_local_effects(driver);
            std::array<unsigned,2> sparks{},glows{};
            for(std::size_t j=0;j<scene->particles().spark_count();++j) {
                const auto& p=scene->particles().spark(j);
                if(p.born_step!=driver.telemetry().step || p.water_owner>=2)continue;
                if(p.effect==RaceParticleEffect::wall_glow)++glows[p.water_owner];
                else if(p.effect==RaceParticleEffect::wall)++sparks[p.water_owner];
                else require(false,"split unexpected spark during isolated wall event");
            }
            require(sparks[0]==20 && sparks[1]==20,"split lost distinct wall events or duplicated held event aliases");
            require(glows==sparks,"split wall impact lost or duplicated its matching glow burst");
            const auto count=scene->particles().spark_count();
            for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(driver,player,grid_frame,hud,error),error);
                nfsu::test::check_particle_batches(grid_frame.commands,scene->particles());
                scene->advance_local_effects(driver);
                require(scene->particles().spark_count()==count,"second view emitted a collision again");
            }
            std::cout<<"PASS split wall events two contacts per owner, repeated aliases counted once"<<std::endl;
        }
        if(mode==QuickRaceMode::circuit) {
            // Run an independent A/B scene on the same world. World package
            // and references stay stable across the two narrower camera views.
            scene=std::make_unique<LanScene>();
            require(scene->load_local(root,route.event,route.round,mode,options,world.models(),error,{}, {false,true}),error);
            for(unsigned player=0;player<2;++player) {
                require(scene->split_frame(world.session(),player,grid_frame,hud,error,false,SplitLayout::side_by_side),error);
                require((grid_frame.commands.frame.options[2]&2U)&&
                    grid_frame.commands.reflection_draw_count()&&
                    std::abs(grid_frame.commands.frame.projection[0]*640-grid_frame.commands.frame.projection[1]*720)<.001F&&
                    validate_recorded_commands(grid_frame.commands,error),
                    "split wet road reflections or side-by-side geometry unavailable");
                for(unsigned quad=0;quad<hud.quads*4;++quad)
                    require(std::isfinite(hud.vertices[quad].px)&&std::isfinite(hud.vertices[quad].py),
                            "side-by-side HUD has an invalid vertex");
            }
            require(scene->check_local_budget(world.session(),0,error),error);
        }
    }
    std::cout<<"PASS local split-screen circuit and sprint"<<std::endl;
    check_split_modes(root,catalog,options,error);
}
std::string frame_hash(const LanRaceFrame& frame){LanMessage m;m.kind=LanMessageKind::snapshot;m.frame=frame;std::vector<std::uint8_t> bytes;std::string error;require(lan_encode(m,bytes,error),error);return sha256_hex(sha256(bytes.data(),bytes.size()));}
}
int main(int argc,char** argv){
    try {
        std::filesystem::path root,trace;std::string ip,error;bool host=false,fast=false,inspect=false,split=false;unsigned port=kLanPort,steps=1800;
        LanRaceOptions options;bool guest_view=false,list_cars=false,demo_body=false;
        for(int i=1;i<argc;++i){const std::string a=argv[i];
            if(a=="--inspect")inspect=true;
            else if(a=="--split-screen")split=true;
            else if(a=="--list-cars")list_cars=true;
            else if(a=="--demo-body")demo_body=true;
            else if(a=="--host")host=true;
            else if(a=="--join"&&i+1<argc)ip=argv[++i];
            else if(a=="--root"&&i+1<argc)root=std::filesystem::u8path(argv[++i]);
            else if(a=="--trace"&&i+1<argc)trace=std::filesystem::u8path(argv[++i]);
            else if(a=="--steps"&&i+1<argc)steps=unsigned(std::stoul(argv[++i]));
            else if(a=="--port"&&i+1<argc)port=unsigned(std::stoul(argv[++i]));
            else if(a=="--guest-view")guest_view=true;
            else if((a=="--car"||a=="--guest-car")&&i+1<argc)
                options.rides[a=="--car"?0:1].car=bin_hash(argv[++i]);
            else if((a=="--host-part"||a=="--guest-part")&&i+2<argc){
                const auto slot=std::stoul(argv[++i]);const auto hash=std::stoull(argv[++i],nullptr,0);
                auto& installed=options.rides[a=="--host-part"?0:1].installed;
                require(slot<installed.size()&&hash<=UINT32_MAX,"LAN cosmetic slot or hash out of range");
                installed[slot]=static_cast<std::uint32_t>(hash);
            }
            else if((a=="--course"||a=="--laps"||a=="--tier")&&i+1<argc){
                const auto value=std::stoul(argv[++i]);require(value<=255,"LAN option out of range");
                auto& field=a=="--course"?options.course:a=="--laps"?options.laps:options.tier;
                field=static_cast<std::uint8_t>(value);
            }
            else if(a=="--fast")fast=true;
            else throw std::runtime_error("unknown/incomplete LAN probe argument");
        }
        require(!root.empty()&&(split||inspect||list_cars||(host!=!ip.empty()))&&port<=65535&&steps>0&&steps<=120000,
            "use --root PATH and --inspect, --list-cars, --host or --join IP");
        if(split){check_split(root,error);return 0;}
        if(list_cars){
            std::vector<std::string> models;require(load_lan_car_names(root,models,error),error);
            for(const auto& model:models)std::cout<<model<<'\n';
            return 0;
        }
        std::ofstream output;
        if(!trace.empty()){require(!std::filesystem::exists(trace),"LAN trace already exists");output.open(trace,std::ios::binary);require(bool(output),"LAN trace cannot open");}
        if(demo_body){
            require(inspect,"cosmetic fixture requires --inspect");
            CareerCatalog catalog;require(catalog.load_free_drive(root,error),error);
            std::vector<std::string> models;require(load_lan_car_names(root,models,error),error);
            const auto& parts=catalog.tuning().parts().records;
            for(auto& ride:options.rides){
                const auto* car=find_lan_car_name(models,ride.car);require(car!=nullptr,"cosmetic fixture car unavailable");
                for(const unsigned slot:{1U,17U,30U,116U}){
                    const auto part=std::find_if(parts.begin(),parts.end(),[&](const auto& item){
                        return item.slot==static_cast<int>(slot)&&item.upgrade_level==1&&
                            catalog.tuning().find_part(*car,slot,item.part_name_hash)==&item;
                    });
                    require(part!=parts.end(),"cosmetic fixture part unavailable");
                    ride.installed[slot]=part->part_name_hash;
                }
            }
        }
        LanRaceWorld world;require(world.load(root,error,options),error);LanRaceView view;
        const unsigned local=inspect?unsigned(guest_view):unsigned(!host);
        require(view.open(world.session(),world.cameras(local),local,error,&world.host_hull()),error);
        require(view.apply(world.snapshot(),1./60,error),error);
        if(inspect){
            LanScene scene;require(scene.load(root,options,world.models(),local,error),error);RaceGpuFrame gpu;RaceHudFrame hud;
            require(scene.frame(view,gpu,hud,error)&&validate_recorded_commands(gpu.commands,error),error);
            require(gpu.track_draws>0&&gpu.car_draws>0&&gpu.triangles>0,"LAN scene has no actual track/car draws");
            require(world.session().course().route.laps==options.laps,"LAN route lap count differs from lobby");
            require(view.session().spec().nitrous.installed==(options.tier!=0)&&
                view.session().rival(0).spec().nitrous.installed==(options.tier!=0),"LAN boost tier is missing from a selected car");
            if(demo_body){
                unsigned neon=0;
                for(std::size_t i=0;i<gpu.commands.draw_count();++i)
                    if(gpu.commands.draw_view(i).definition.name.find("car underbody neon")!=std::string::npos)++neon;
                require(neon==2,"both configured cars must draw their own neon");
            }
            std::cout<<"LAN_SCENE_PASS track_draws="<<gpu.track_draws<<" car_draws="<<gpu.car_draws<<" triangles="<<gpu.triangles<<
                " course="<<kLanCourses[options.course].name<<" reverse="<<world.session().course().route.reverse<<
                " laps="<<world.session().course().route.laps<<" car="<<world.models()[local]<<
                " opponent="<<world.models()[1-local]<<" tier="<<unsigned(options.tier)<<"\n";
            return 0;
        }
        LanLink link;auto now=now_us();auto nonce=std::uint32_t(now)^std::uint32_t(now>>32);if(!nonce)nonce=1;
        require(host?link.host(std::uint16_t(port),nonce,now,error):link.join(ip,std::uint16_t(port),nonce,now,error),error);
        if(host)require(link.configure_race(options,false,error),error);
        std::cout<<"LAN_LISTEN role="<<(host?"host":"guest")<<" port="<<link.port()<<"\n"<<std::flush;
        RaceRouteDriver pilot(RaceDrivingLine::event1_forward);std::uint64_t next=now,last_send=0,finish_at=0;
        std::uint64_t snapshots=0,simulations=0,last_print=~std::uint64_t(0);double simulation_ms=0,maximum_ms=0;
        LanRaceFrame latest=world.snapshot();bool done=false,ready=false;std::uint32_t consumed_input=0;
        const auto log=[&](const LanRaceFrame& f){
            if(output)output<<f.step<<' '<<frame_hash(f)<<' '<<f.cars[0].position[0]<<' '<<f.cars[0].position[1]<<' '<<f.cars[1].position[0]<<' '<<f.cars[1].position[1]<<' '<<unsigned(f.cars[0].status)<<' '<<unsigned(f.cars[1].status)<<'\n';
            if(f.step/300!=last_print){last_print=f.step/300;std::cout<<"LAN_FRAME step="<<f.step<<" laps="<<f.cars[0].highest_lap<<","<<f.cars[1].highest_lap<<" status="<<unsigned(f.cars[0].status)<<","<<unsigned(f.cars[1].status)<<"\n"<<std::flush;}
        };
        while(now_us()-now<600000000ULL){
            const auto tick=now_us();
            if(!link.poll(tick,error)){if(done&&error=="LAN peer left")break;throw std::runtime_error(error);}
            if(link.paired()&&!link.race_launched()){
                if(host&&link.guest_ride_ready())require(link.configure_race(options,true,error),error);
                else if(!host&&!link.guest_ride_ready())require(link.confirm_guest_ride(options.rides[1],error),error);
            }
            if(!ready&&link.race_launched()){
                require(link.race_options()==options,"frozen room settings differ from prepared world");
                link.set_ready();ready=true;
            }
            if(link.connected()){
                if(host&&(fast||tick>=next)&&(done||!fast||link.input_ack()!=consumed_input)){
                    if(!done){
                        std::array<GamepadFrame,2> pads{{pilot.sample(world.session()),{}}};pads[1].pads[0]=link.remote_input(tick);
                        consumed_input=link.input_ack();
                        const auto begin=now_us();require(world.advance(pads,error),error);const double elapsed=double(now_us()-begin)*.001;
                        simulation_ms+=elapsed;maximum_ms=std::max(maximum_ms,elapsed);++simulations;latest=world.snapshot();
                        done=latest.step>=steps||latest.outcome==unsigned(RaceOutcome::finished);if(done)finish_at=tick;
                    }
                    if(fast||latest.step%2==0||done){require(link.publish(latest,error),error);log(latest);++snapshots;}
                    next=tick+16667;
                    if(done&&tick-finish_at>500000)break;
                }else if(!host){
                    LanRaceFrame received;bool fresh=false;
                    if(link.take_snapshot(received)){fresh=true;
                        latest=received;require(view.apply(latest,1./60,error),error);++snapshots;log(latest);
                        done=latest.step>=steps||latest.outcome==unsigned(RaceOutcome::finished);if(done)break;
                    }
                    if(!last_send||(fast?(fresh||tick-last_send>=100000):tick-last_send>=16667)){
                        auto input=pilot.sample(view.session());require(link.send_input(input.pads[0],error),error);last_send=tick;
                    }
                }
            }
            if(fast)std::this_thread::yield();
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(done&&snapshots>0,"LAN probe did not reach its requested boundary");
        if(output){output.flush();require(bool(output),"LAN trace write failed");}
        std::cout<<"LAN_DONE role="<<(host?"host":"guest")<<" step="<<latest.step<<" snapshots="<<snapshots
            <<" bytes_sent="<<link.sent_bytes()<<" bytes_received="<<link.received_bytes()<<" sim_mean_ms="<<(simulations?simulation_ms/double(simulations):0)
            <<" sim_max_ms="<<maximum_ms<<" finished="<<unsigned(latest.cars[0].finished)<<","<<unsigned(latest.cars[1].finished)<<"\n"<<std::flush;
        link.leave();return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL LAN probe: "<<e.what()<<'\n';return 1;}
}
