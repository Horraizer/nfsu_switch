#include "nfsu/race_run.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/lan_scene.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/track_visibility.h"
#include "nfsu/race_setup.h"
#include "nfsu/texture.h"
#include "nfsu/car_collision_hull.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>

namespace {
using namespace nfsu;
#include "race_prop_visibility_native.inc"
using Placements=std::set<std::pair<unsigned,unsigned>>;
void need(bool okay,const std::string& error) {if(!okay)throw std::runtime_error(error);}
Placements hidden(const RaceProps& props) {
    Placements result;
    for(const auto& p:props.excluded_spawners())result.emplace(p.section,p.instance);
    return result;
}
unsigned admission(const std::filesystem::path& root) {
    std::set<unsigned> tracks;unsigned failures=0,checked=0;
    for(const auto& row:kNativeUnspawnedPlacements)tracks.insert(row[0]);
    for(unsigned track:tracks)for(unsigned direction:{0U,1U}) {
        auto props=std::make_unique<RaceProps>();std::string error;
        need(props->load(root,error,"TRACKB"+std::to_string(track)+".lzc",int(track),int(direction)),error);
        const auto excluded=hidden(*props);Placements expected;
        for(const auto& row:kNativeUnspawnedPlacements)if(row[0]==track) {
            expected.emplace(row[1],row[2]);++checked;
        }
        if(track==1201&&direction==1)for(const auto& row:kNativeReverseRouteExcluded)expected.emplace(row[0],row[1]);
        if(excluded!=expected) {
            std::cerr<<"FAIL native unspawned scenery track="<<track<<" direction="<<direction
                <<" expected="<<expected.size()<<" actual="<<excluded.size()<<'\n';++failures;
        }
        need(!props->objects().empty(),"missing existing prop control");
        for(const auto& object:props->objects())
            need(!excluded.count({object.section,object.instance}),"live collision prop also hidden as unspawned");
    }
    need(checked==102,"native missing-definition fixture coverage changed");
    std::cout<<"ADMISSION original_placements=51 directions=2 checked="<<checked<<'\n';return failures;
}
unsigned inspect(const TrackSlice& track,const RaceGpuFrame& frame,const char* label) {
    Placements observed;std::set<std::size_t> targets,controls;unsigned failures=0;
    for(std::size_t h=0;h<track.scene.instances.size();++h) {
        const auto& p=track.scene.instances[h];const auto& section=track.objects.sections.at(p.section_index);
        if(section.number==203&&p.instance_index>=13&&p.instance_index<=22) {
            observed.emplace(section.number,unsigned(p.instance_index));targets.insert(h);
            if(!(p.instance_flags&0x10U)||!(section.instances.at(p.instance_index).flags&0x10U))++failures;
            for(unsigned view:{1U,2U,4U,10U,11U,12U,13U,14U,15U}) {
                const auto pass=view==4?0x800U:view>=10?0x1000U:0x2000U;
                const auto mask=std::uint8_t(track_view_context_mask(pass,view,1,1));
                if(!track_instance_masked_out(p.instance_flags,mask))++failures;
            }
        }
        if((section.number==203&&p.instance_index==24)||
           (section.number==2601&&p.instance_index==1)) {
            controls.insert(h);
            need(!(p.instance_flags&0x10U)&&!(section.instances.at(p.instance_index).flags&0x10U),
                 "existing sign hidden by unspawned policy");
        }
        if(section.number==2601&&(p.instance_index==7||p.instance_index==11||p.instance_index==13||p.instance_index==16))
            need((p.instance_flags&0x10U)!=0,"old reverse cone exclusion no longer hidden");
    }
    need(observed.size()==10,"recorded newspaper controls absent from prepared scene");
    need(controls.size()==2,"existing native sign controls absent from prepared scene");
    unsigned extra=0,existing=0;
    for(std::size_t d=0;d<frame.track_draws;++d) {
        const auto draw=frame.commands.draw_view(d);
        extra+=targets.count(draw.instance)!=0;
        existing+=controls.count(draw.instance)!=0;
    }
    if(extra)++failures;
    need(existing>0,"recorded view lost its existing sign draws");
    for(std::size_t d=0;d<frame.commands.reflection_draw_count();++d)
        if(targets.count(frame.commands.reflection_draw(d).instance))++failures;
    for(const auto& d:frame.commands.frontend_cube_draws)
        if(d.name.rfind("track group ",0)==0&&targets.count(d.instance))++failures;
    std::cout<<"FRAME "<<label<<" newspaper_instances="<<targets.size()<<" newspaper_draws="<<extra
        <<" existing_sign_draws="<<existing<<" cache_failures="<<failures<<'\n';
    return failures;
}
unsigned frames(const std::filesystem::path& root) {
    std::string error;CarAssets car;
    need(load_car_assets(root/"Global/GLOBALB.BUN","RSX",car,error),error);
    auto scene=std::make_unique<RaceGpuScene>();
    scene->set_start_scenes_enabled(false);scene->set_particles_enabled(false);
    scene->set_original_draw_distance(true);scene->set_race_visuals(true);
    scene->set_wet_road_reflections(true);
    need(scene->load(posix_file_system(),root,error,nullptr,nullptr,false,false,true,&car,nullptr,63),error);
    auto run=std::make_unique<RaceRun>();const VehicleUpgradeLevels levels{2,2,2,2,2,2,2,2,2,0,0};
    need(run->set_event(63,error)&&run->set_car("RSX",error)&&run->set_difficulty(2,error)&&
        run->set_performance_levels(levels,error)&&run->set_intro_traffic({},error)&&
        run->start(root,scene->track(),error),error);
    // Original attempt07,VI929,GO-relative45157/4000 seconds. Same view-only
    // snapshot as the independent frame-witness-02; no physics advancement.
    VehiclePose pose;pose.ground={334.405029296875,1.2097604274749756,-18.151243209838867};
    pose.heading=std::atan2(.044697728008031845,-.9984569549560547);
    VehicleModel model(run->session().spec());VehicleState resting;VehiclePose origin;
    need(model.reset(resting,origin),"recorded pose height control failed");pose.ground.z-=resting.position.z;
    std::ifstream input(root/car.geometry_path,std::ios::binary);
    std::vector<unsigned char> geometry((std::istreambuf_iterator<char>(input)),{});
    VehicleHull hull;need(decode_car_collision_hull(geometry,bin_hash("RSX_CV"),hull),"recorded RSX hull absent");
    auto snapshot=std::make_unique<RaceSession>(run->session().course(),run->session().spec(),RaceSteering::baseline,hull);
    ChaseCameraTable table;need(load_race_camera_table(root/"Global/GLOBALB.BUN",car,table,error),error);
    need(snapshot->set_camera_table(table,error)&&snapshot->set_drag(true,error)&&
        snapshot->set_traffic(root,{},error,1,nullptr,1201)&&snapshot->start(error,&pose),error);
    auto frame=std::make_unique<RaceGpuFrame>();need(scene->frame(*snapshot,*frame,error),error);
    unsigned failures=inspect(scene->track(),*frame,"solo-recorded-pose");
    // Movement can reuse the fixed camera's order. Expiry must invalidate
    // that order exactly once, without reordering any surviving groups.
    using Key=std::pair<std::size_t,std::size_t>;
    auto order=[&] {
        std::vector<Key> result;
        for(std::size_t i=0;i<frame->track_draws;++i) {
            const auto v=frame->commands.draw_view(i);
            result.emplace_back(v.instance,v.definition.group);
        }
        return result;
    };
    const auto keys=order();
    const auto triangles=frame->triangles;
    need(!keys.empty()&&snapshot->props(),"missing track or prop control");
    need(scene->frame(*snapshot,*frame,error)&&order()==keys&&frame->triangles==triangles,
         "repeated frame changed selected order");
    bool sampled=false;
    for(const auto& prop:snapshot->props()->objects()) {
        std::size_t i=0;
        for(;i<keys.size();++i) {
            const auto id=keys[i].first;
            if(id>=scene->track().scene.instances.size())continue;
            const auto& x=scene->track().scene.instances[id];
            if(x.section_number==prop.section&&x.instance_index==prop.instance)break;
        }
        if(i==keys.size())continue;
        auto& moving=const_cast<RaceProp&>(prop);
        moving.moved=true;
        for(unsigned j=0;j<3;++j) {
            moving.state.rigid_body.position[0]+=.5F;
            const auto target=race_prop_visual_position(prop);
            need(scene->frame(*snapshot,*frame,error)&&order()==keys,"moved visible prop duplicated");
            const auto draw=frame->commands.draw_view(i);
            for(unsigned k=0;k<3;++k)need(draw.placement.rows[12+k]==target[k],"stale moved prop placement");
        }
        const auto retired=[&](std::size_t id) {
            if(id>=scene->track().scene.instances.size())return false;
            const auto& x=scene->track().scene.instances[id];
            return x.section_number==prop.section&&x.instance_index==prop.instance;
        };
        std::vector<Key> survivors;
        auto remaining=frame->triangles;
        for(std::size_t k=0;k<keys.size();++k) {
            if(retired(keys[k].first))remaining-=frame->commands.draw_view(k).definition.index_count/3;
            else survivors.push_back(keys[k]);
        }
        need(survivors.size()<keys.size()&&remaining<frame->triangles,"missing retirement control");
        std::vector<Key> cube_survivors;
        for(const auto& d:frame->commands.frontend_cube_draws)
            if(!retired(d.instance))cube_survivors.emplace_back(d.instance,d.group);
        need(cube_survivors.size()<frame->commands.frontend_cube_draws.size(),"missing moved cube prop control");
        const auto reflections=[&](bool survivors_only) {
            std::vector<Key> wet;
            for(std::size_t d=0;d<frame->commands.reflection_draw_count();++d) {
                const auto& draw=frame->commands.reflection_draw(d);
                if(!survivors_only||!retired(draw.instance))wet.emplace_back(draw.instance,draw.group);
            }
            return wet;
        };
        const auto wet_survivors=reflections(true);
        need(!wet_survivors.empty()&&wet_survivors.size()<frame->commands.reflection_draw_count(),
             "missing moved wet road prop or surviving reflection control");
        moving.expired=true;
        for(unsigned j=0;j<2;++j) {
            need(scene->frame(*snapshot,*frame,error),error);
            need(order()==survivors&&frame->triangles==remaining,"expired prop retained or live draw order changed");
            std::vector<Key> cube;
            for(const auto& d:frame->commands.frontend_cube_draws)cube.emplace_back(d.instance,d.group);
            need(cube==cube_survivors,"expired prop in cube or live cube draw order changed");
            need(reflections(false)==wet_survivors,"expired prop in wet road or live reflection order changed");
        }
        sampled=true;break;
    }
    need(sampled,"no visible moving prop");
    const auto camera=snapshot->camera();
    scene.reset();snapshot.reset();run.reset();frame.reset();

    // Real local entry and viewport recorder. Only the diagnostic camera
    // inputs are copied from the recorded-pose control; the world never steps.
    auto world=std::make_unique<LanRaceWorld>();auto local=std::make_unique<LanScene>();
    LanRaceOptions options;options.laps=1;options.tier=2;
    options.rides[0].car=options.rides[1].car=bin_hash("RSX");
    need(world->load_local(root,63,0,QuickRaceMode::drag,options,error),error);
    need(local->load_local(root,63,0,QuickRaceMode::drag,options,world->models(),error,{},SplitEffects{false,true}),error);
    for(unsigned player:{0U,1U}) {
        const auto& actor=player?world->session().rival(0):world->session();
        const_cast<ChaseCameraView&>(actor.camera())=camera;
    }
    for(const auto layout:{SplitLayout::stacked,SplitLayout::side_by_side})for(unsigned player:{1U,0U,1U}) {
        auto image=std::make_unique<RaceGpuFrame>();auto hud=std::make_unique<RaceHudFrame>();
        need(local->split_frame(world->session(),player,*image,*hud,error,false,layout),error);
        const auto label=std::string(layout==SplitLayout::stacked?"stacked-P":"side-P")+std::to_string(player+1);
        failures+=inspect(local->track(),*image,label.c_str());
    }
    return failures;
}
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    try {
        const std::filesystem::path root(argv[1]);
        const auto failures=admission(root)+frames(root);
        std::cout<<"race prop visibility tests: "<<failures<<" failures\n";return failures?1:0;
    } catch(const std::exception& e) {
        std::cerr<<"FAIL race prop visibility: "<<e.what()<<'\n';return 1;
    }
}
