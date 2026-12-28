#include "nfsu/career_ride.h"
#include "nfsu/frontend_scene.h"
#include "nfsu/lan_scene.h"
#include "nfsu/race_events.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>

namespace {
using namespace nfsu;
void require(bool ok,const std::string& error) {
    if(!ok)throw std::runtime_error(error);
}

// Install garage choices, then prepare an independent full-archive reference.
void reference(const std::filesystem::path& root,LanRaceOptions& options,StockFrame& frame,bool custom) {
    std::string error;
    auto catalog=std::make_unique<CareerCatalog>();
    CareerProfile profile;
    require(catalog->load_free_drive(root,error)&&catalog->free_profile(custom?"SKYLINE":"CIVIC",profile,error),error);
    profile.page=CareerPage::garage;
    const auto& tuning=catalog->tuning();
    if(custom)for(unsigned slot:{17u,15u,34u}) {
        const auto& records=tuning.parts().records;
        const auto found=std::find_if(records.begin(),records.end(),[&](const auto& part) {
            if(!part.upgrade_level||part.slot!=int(tuning.source_slot_for(slot)))return false;
            if(slot==17&&(part.car_type_hash!=bin_hash("WHEELS")||part.upgrade_level!=1||
                          !tuning.wheel_fits(profile.car,part)))return false;
            if(slot==15&&part.lod_mesh_hashes[0]!=bin_hash("EXHAUST_STYLE07_LEVEL1_A"))return false;
            if(slot==34&&part.byte_12!=7)return false;
            return tuning.find_part(profile.car,slot,part.part_name_hash)==&part;
        });
        require(found!=records.end(),"missing garage part for slot "+std::to_string(slot));
        require(catalog->buy_part(profile,slot,found->part_name_hash,error),error);
    }
    auto& selected=options.rides[custom?1:0];
    selected.car=bin_hash(profile.car);
    selected.installed=profile.ride.installed;
    const auto global=root/"Global/GLOBALB.BUN";
    std::vector<unsigned char> globals;
    std::vector<RaceTableIssue> issues;
    CareerRideSetup ride;
    CarAssets car;
    StockFrameInputs inputs;
    require(load_race_image(global,globals,issues)&&resolve_career_ride(globals,*catalog,profile,ride,error)&&
            load_car_assets(global,profile.car,car,error)&&read_car_frame_inputs(root,car,inputs,true,error)&&
            read_exhaust_family_inputs(root,inputs)&&prepare_stock_frame(inputs,ride.request,ride.skin,frame,error,true)&&
            bind_frontend_runtime_skin(frame,ride.request,error)&&
            bind_frontend_sponsors(inputs,ride.request.installed_parts,frame,error),error);
    if(!custom) {
        const auto& wheel=frame.report.slots[17];
        require(wheel.outcome==StockSlotOutcome::drawn&&wheel.geometry_source==0&&wheel.instance_count==4,
                "stock reference needs four factory wheels");
        return;
    }
    for(unsigned slot:{17u,15u}) {
        const auto& part=frame.report.slots[slot];
        require(part.outcome==StockSlotOutcome::drawn&&part.geometry_source>0&&part.hash==part.requested_hash&&
                part.instance_count==(slot==17?4u:1u),"reference shared mesh missing in slot "+std::to_string(slot));
    }
    const auto& layers=frame.skin_plan.inputs;
    require(std::any_of(layers.begin(),layers.end(),[](const auto& l) {
        return l.usable&&l.source.source_kind==SkinSourceKind::car_vinyls&&l.mask.source_kind==SkinSourceKind::car_vinyls;
    }),"reference must use the car vinyl archive");
}

void compare(const StockFrame& frame,const RecordedCommands& commands,bool primary,bool custom) {
    const std::string prefix=primary?"race-car/":"rival1/";
    const auto& resources=commands.resource_table().resources;
    const auto& wheel=frame.report.slots[17];
    const auto& pipe=frame.report.slots[15];
    UploadTable expected;
    std::string error;
    require(build_car_upload_table(frame.scene,frame.skin_binding.source,expected,error),error);
    unsigned meshes=0,rims=0,skins=0;
    for(const auto& src:expected.resources) {
        if(src.kind==UploadResourceKind::texture) {
            if(src.lifetime==UploadLifetime::generated)++skins;
            else if(std::any_of(frame.scene.draws.begin(),frame.scene.draws.end(),[&](const auto& d) {
                return d.mesh==wheel.mesh&&d.texture==src.source&&(!custom||d.texture_source==3);
            }))++rims;
            else continue;
        } else if(src.source!=wheel.mesh&&(!custom||src.source!=pipe.mesh))continue;
        const auto name=prefix+src.name;
        const auto it=std::find_if(resources.begin(),resources.end(),[&](const auto& r){return r.name==name;});
        require(it!=resources.end()&&it->kind==src.kind&&it->bytes==src.bytes&&it->texture_hash==src.texture_hash&&
                !std::memcmp(it->data,src.data,src.bytes),"missing or different "+name);
        if(src.kind!=UploadResourceKind::vertex_buffer)continue;
        ++meshes;
        std::set<std::size_t> instances;
        for(std::size_t i=0;i<commands.draw_count();++i) {
            const auto v=commands.draw_view(i);
            if(v.definition.vertex_resource==std::size_t(it-resources.begin()))instances.insert(v.instance);
        }
        require(instances.size()==(src.source==wheel.mesh?wheel:pipe).instance_count,"wrong instance count "+name);
    }
    if(custom)require(meshes==2&&rims&&skins,"expected shared rims, exhaust and a composed body");
    else require(meshes==1&&rims,"expected factory wheel and texture");
}
}

int main(int argc,char** argv) try {
    require(argc==2,"expected retail root");
    const std::filesystem::path root=argv[1];
    std::string error;
    LanRaceOptions options;
    auto frame=std::make_unique<StockFrame>();
    auto stock=std::make_unique<StockFrame>();
    reference(root,options,*frame,true);
    reference(root,options,*stock,false);
    auto hud=std::make_unique<RaceHudFrame>();
    for(bool split:{false,true})for(unsigned local=0;local<2;++local) {
        auto world=std::make_unique<LanRaceWorld>();
        auto scene=std::make_unique<LanScene>();
        RaceGpuFrame gpu;
        const auto check=[&] {
            compare(*frame,gpu.commands,local==1,true);
            compare(*stock,gpu.commands,local==0,false);
        };
        if(split) {
            auto pair=options;
            if(local)std::swap(pair.rides[0],pair.rides[1]);
            require(world->load_local(root,1,0,QuickRaceMode::circuit,pair,error)&&
                    scene->load_local(root,1,0,QuickRaceMode::circuit,pair,world->models(),error),error);
            for(unsigned eye=0;eye<2;++eye) {
                require(scene->split_frame(world->session(),eye,gpu,*hud,error),error);
                check();
            }
            require(scene->check_local_budget(world->session(),0,error),error);
        } else {
            LanRaceView view;
            require(world->load(root,error,options)&&
                    view.open(world->session(),world->cameras(local),local,error,&world->host_hull())&&
                    scene->load(root,options,world->models(),local,error)&&view.apply(world->snapshot(),1./60,error)&&
                    scene->frame(view,gpu,*hud,error)&&scene->check_local_budget(view.session(),0,error),error);
            check();
        }
        std::cout<<"PASS shared rims, exhaust, vinyl and stock control "
                 <<(split?(local?"split P1":"split P2"):(local?"LAN local":"LAN peer"))<<"\n";
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"FAIL "<<e.what()<<"\n";
    return 1;
}
