#include "../src/grid_car_bank.h"
#include <set>

namespace {
void verify_golf_spoilers(const std::filesystem::path& root,const CareerCatalog& career,
                          const std::filesystem::path& base) {
    std::string error;
    const auto require=[&](bool ok,const std::string& what){
        if(!ok)throw std::runtime_error("Golf spoiler "+what+" "+error);
    };
    const auto open=[](const CareerCatalog& shop,CareerProfile& p) {
        CareerGarage menu;menu.reset(shop,p);
        std::string why;bool bought=false;
        for(const std::string name:{"Visual","Body","Spoiler"}) {
            const auto& rows=menu.entries();
            const auto row=std::find_if(rows.begin(),rows.end(),[&](const auto& e){return e.name==name;});
            if(row==rows.end())throw std::runtime_error("missing garage entry "+name);
            menu.move(int(row-rows.begin())-int(menu.selected()));
            if(!menu.accept(shop,p,bought,why)||bought)throw std::runtime_error("open "+name+" "+why);
        }
        return menu;
    };
    CareerProfile owned;owned.page=CareerPage::garage;owned.car="GOLF";
    owned.customization_seen=true;owned.bank=1000000;
    for(const auto& event:career.events().records)
        if(event.number<=kCareerLastEvent)owned.status[event.number]=kEventStatusWon;
    const auto& tuning=career.tuning();
    const auto& records=tuning.parts().records;
    const auto part=[&](const std::string& car,const std::string& name)->const CarPartRecord& {
        auto it=std::find_if(records.begin(),records.end(),[&](const auto& r){
            return r.slot==11&&r.car_type_hash==bin_hash(car)&&r.name==name;
        });
        require(it!=records.end(),car+" "+name);
        return *it;
    };
    // Catalog order differs from the numbered geometry styles.
    struct Wing {const char* name;unsigned level,unlock;const char* style;bool painted;};
    const Wing wings[]={{"Stock",0,0,"",false},{"FLYTE",1,0,"05",true},
        {"DRAG",2,45,"10",true},{"TOURING",2,45,"04",true},{"TRIVO",3,94,"01",true},
        {"CARBON X",3,94,"02",false},{"DOWNFORCE",3,94,"06",true},
        {"ALUMINUM GT",3,94,"07",false},{"BOOMERANG",3,94,"09",true},
        {"DUAL GT",4,77,"03",true},{"DUOTEK",4,77,"08",true}};
    for(unsigned event:{0U,44U,45U,93U,94U}) {
        auto profile=owned;profile.status={};
        for(unsigned i=0;i<=event;++i)profile.status[i]=kEventStatusWon;
        const auto menu=open(career,profile);
        require(menu.entries().size()==9,"unowned unique rows excluded");
        for(unsigned i=0;i<menu.entries().size();++i) {
            const auto& e=menu.entries()[i];
            require(e.name==wings[i].name&&e.available==(event>=wings[i].unlock)&&
                    menu.preview(profile,i).ride.installed[11]==(e.available?e.part:0),"event gate "+e.name);
        }
    }
    for(unsigned i=0;i<2;++i) {
        auto reward=owned;reward.page=CareerPage::unique_reward;reward.pending_unique=77;
        CareerGarage menu;menu.reset_unique(career,reward);bool bought=false;
        require(menu.entries().size()==2&&menu.accept(career,reward,bought,error)&&!bought,"event 77 choices");
        menu.move(int(i)-int(menu.selected()));const auto entry=menu.entries()[i];
        require(entry.name==wings[9+i].name&&menu.preview(reward).ride.installed[11]==entry.part&&
                menu.accept(career,reward,bought,error)&&!bought&&menu.accept(career,reward,bought,error)&&bought&&
                reward.ride.installed[11]==entry.part&&reward.bank==owned.bank,"event 77 "+entry.name);
        reward.page=CareerPage::garage;
        require(career.buy_part(reward,11,0,error),"restore stock");
        const auto menu2=open(career,reward);
        require(menu2.entries().size()==10&&menu2.entries().back().part==entry.part&&
                menu2.entries().back().owned&&career.buy_part(reward,11,entry.part,error)&&
                reward.bank==owned.bank,"owned unique reinstall");
    }
    for(const std::string car:{"GOLF","FOCUS","PEUGOT"}) {
        const auto& flyte=part(car,"FLYTE");const auto& grifter=part(car,"GRIFTER");
        for(const auto* name:{"FLYTE","GRIFTER"}) {
            auto p=owned;p.car="MIATA";
            require(career.buy_part(p,11,part(p.car,name).part_name_hash,error),"trade source");
            CareerProfile candidate;int cost=0;
            require(career.prepare_trade(p,car,candidate,cost,error)&&candidate.ride.installed[11]==flyte.part_name_hash&&
                    career.trade(p,car,error)&&p.ride.installed==candidate.ride.installed&&
                    p.ride.owned==candidate.ride.owned&&career.valid(p,error),"level one trade "+car);
        }
        auto old=owned;old.car=car;old.ride.installed[11]=grifter.part_name_hash;
        old.ride.owned[8][0]=tuning.ownership_key(grifter);
        auto path=base;path+="-old-spoiler-"+car;
        CareerProfile restored;
        require(save_career(path,career,old,error)&&load_career(path,career,restored,error)&&
                restored.ride.installed[11]==flyte.part_name_hash&&restored.bank==old.bank&&
                career.owns(restored,8,tuning.ownership_key(grifter))&&
                career.owns(restored,8,tuning.ownership_key(flyte))&&career.valid(restored,error),"legacy fit "+car);
        CareerProfile again;
        require(save_career(path,career,restored,error)&&load_career(path,career,again,error)&&
                again.ride.installed==restored.ride.installed&&again.ride.owned==restored.ride.owned,"stable repair");
        // NG+ omits owned rewards. A free DUAL GT on load would remove the
        // last offer even though DUOTEK already fits the hatch.
        const auto& katana=part(car,"KATANA");const auto& duotek=part(car,"DUOTEK");
        const auto& dual=part(car,"DUAL GT");
        auto pending=owned;pending.car=car;pending.carried_unlocks=pending.status;
        pending.page=CareerPage::unique_reward;pending.pending_unique=77;
        pending.ride.installed[11]=katana.part_name_hash;
        pending.ride.owned[8][0]=tuning.ownership_key(katana);
        pending.ride.owned[8][1]=tuning.ownership_key(duotek);
        require(save_career(path,career,pending,error)&&load_career(path,career,restored,error),"pending load "+car);
        require(restored.ride.installed[11]==duotek.part_name_hash&&restored.ride.owned==pending.ride.owned&&
                restored.pending_unique==77&&restored.page==CareerPage::unique_reward,"NG+ retain DUOTEK "+car);
        CareerGarage reward;reward.reset_unique(career,restored);bool bought=false;
        require(reward.entries().size()==1&&reward.entries().front().part==dual.part_name_hash&&
                reward.accept(career,restored,bought,error)&&!bought&&reward.accept(career,restored,bought,error)&&!bought&&
                reward.accept(career,restored,bought,error)&&bought,"claim remaining DUAL GT "+car);
        auto expected=pending.ride.owned;expected[8][2]=tuning.ownership_key(dual);
        require(save_career(path,career,restored,error)&&load_career(path,career,again,error)&&
                !again.pending_unique&&again.page==CareerPage::menu&&again.bank==pending.bank&&
                again.ride.installed[11]==dual.part_name_hash&&again.ride.owned==expected,"NG+ award saved "+car);
        // A legacy pending selector can also arrive with both hatch choices
        // already owned. Resume the normal post-reward path, including covers.
        pending.ride.owned=expected;
        for(bool unread:{false,true}) {
            if(unread) {
                pending.ride.installed[11]=dual.part_name_hash;
                pending.magazine_covers.emplace_back().car=car;
            }
            require(save_career(path,career,pending,error)&&load_career(path,career,again,error)&&
                    !again.pending_unique&&again.page==(unread?CareerPage::magazines:CareerPage::menu)&&
                    again.ride.owned==expected&&again.bank==pending.bank&&career.valid(again,error)&&
                    save_career(path,career,again,error),"NG+ exhausted reward "+car);
        }
        for(const auto* suffix:{".0",".1"}){auto file=path;file+=suffix;std::filesystem::remove(file);}
    }

    CareerCatalog practice;CareerProfile p;
    require(practice.load_free_drive(root,error)&&practice.free_profile("GOLF",p,error),"free profile");
    p.page=CareerPage::garage;const auto menu=open(practice,p);
    std::vector<unsigned char> globals;std::vector<RaceTableIssue> issues;
    require(load_race_image(root/"Global/GLOBALB.BUN",globals,issues),"globals");
    // The only other retail mixed body skins occur on these two bumpers.
    // Check the actual material references and leave the cached source intact.
    for(const std::string car:{"S2000","240SX"}) {
        const bool honda=car=="S2000";
        const auto donor=bin_hash(honda?"CELICA_SKIN1":"350Z_SKIN1");
        const auto local=bin_hash(car+"_SKIN1");
        const auto stem=car+(honda?"_KIT06_FRONT_BUMPER_":"_KIT12_FRONT_BUMPER_");
        const auto& parts=practice.tuning().parts().records;
        const auto bumper=std::find_if(parts.begin(),parts.end(),[&](const auto& r){
            return r.slot==1&&r.lod_mesh_hashes[0]==bin_hash(stem+"A");
        });
        CareerProfile test;CareerRideSetup ride;CarAssets car_assets;
        require(bumper!=parts.end()&&practice.free_profile(car,test,error),"bumper source "+car);
        test.page=CareerPage::garage;
        require(practice.buy_part(test,1,bumper->part_name_hash,error)&&
                resolve_career_ride(globals,practice,test,ride,error)&&
                load_car_assets(root/"Global/GLOBALB.BUN",car,car_assets,error),"bumper selection "+car);
        StockFrameInputs inputs;StockFrameGeometryCache cache;
        require(read_car_frame_inputs(root,car_assets,inputs,true,error)&&read_exhaust_family_inputs(root,inputs)&&
                build_stock_frame_geometry_cache(inputs,cache,error),"bumper cache "+car);
        for(unsigned lod=honda?0:2;lod<=2;++lod) {
            const auto name=stem+char('A'+lod);
            ride.request.lod=lod;
            const auto mesh=std::find_if(cache.car.meshes.begin(),cache.car.meshes.end(),
                [&](const auto& m){return m.name==name;});
            require(mesh!=cache.car.meshes.end()&&mesh->materials.at(1).index_count>0,"mixed mesh "+name);
            const auto donor_slot=mesh->materials.at(1).texture_slot;
            require(mesh->texture_hashes.at(donor_slot)==donor,"foreign skin "+name);
            for(bool indexed:{false,true}) {
                StockFrame frame;StockFrameInputs streamed;
                if(indexed)require(read_race_car_inputs(root,car_assets,streamed,true,true,error)&&
                    read_exhaust_family_inputs(root,streamed)&&
                    prepare_race_car_frame(streamed,root,ride.request,ride.skin,frame,error,true),"race "+name);
                else require(prepare_stock_frame(inputs,ride.request,ride.skin,frame,error,true,&cache),"garage "+name);
                require(bind_frontend_runtime_skin(frame,ride.request,error),"bind "+name);
                const auto& slot=frame.report.slots[1];
                require(slot.instance_count==1&&frame.scene.meshes.at(slot.mesh).name==name,"selected "+name);
                unsigned groups=0;
                for(const auto& draw:frame.scene.draws)if(draw.mesh==slot.mesh) {
                    const auto& material=mesh->materials.at(draw.material_index);
                    const auto original=mesh->texture_hashes.at(material.texture_slot);
                    require(draw.drawable&&draw.binding==BindingKind::resolved&&
                            draw.material_key_hash==mesh->material_key_hashes.at(material.material_key_slot)&&
                            draw.texture_hash==(original==donor?local:original),"texture group "+name);
                    ++groups;
                }
                require(groups==mesh->materials.size()&&mesh->texture_hashes.at(donor_slot)==donor,"unchanged source "+name);
            }
            if(lod==2) {
                // In-memory negative controls. A standalone donor and an
                // unknown texture alongside a local skin must stay missing.
                auto& names=mesh->texture_hashes;
                if(honda)std::replace(names.begin(),names.end(),local,donor);
                else names.at(donor_slot)=bin_hash("UNKNOWN_BUMPER_TEXTURE");
                StockFrame missing;
                require(prepare_stock_frame(inputs,ride.request,ride.skin,missing,error,true,&cache)&&
                        std::any_of(missing.scene.draws.begin(),missing.scene.draws.end(),[&](const auto& d){
                            return d.mesh==missing.report.slots[1].mesh&&d.material_index==1&&
                                d.texture_hash==names.at(donor_slot)&&d.binding==BindingKind::unresolved;
                        }),"limited fallback "+name);
            }
        }
    }
    std::vector<CareerRideSetup> variants;std::vector<unsigned> indices;
    require(menu.entries().size()==std::size(wings)&&menu.prepare_previews(globals,practice,p,variants,indices,error)&&
            variants.size()==std::size(wings)&&std::set<unsigned>(indices.begin(),indices.end()).size()==std::size(wings),
            "one resident variant per row");
    {
        // One unresolved group previously prevented the entire bank loading.
        FrontendGpuScene scene;
        require(scene.load_garage(root,1280,720,variants,error),"complete garage bank");
        for(auto index:indices)require(scene.select_part(index,error)&&scene.frame(0,0,error),"select resident wing");
    }
    {
        auto profile=owned;
        require(career.buy_part(profile,11,part("GOLF","DOWNFORCE").part_name_hash,error),"buy Downforce");
        CareerGarage colors;colors.reset(career,profile);bool bought=false;
        const auto enter=[&](){require(colors.accept(career,profile,bought,error),"paint navigation");};
        enter();colors.move(3);enter();colors.move(2);enter();
        require(colors.slot()==38&&colors.page()==GaragePage::colors,"spoiler paint menu");
        std::vector<CareerRideSetup> swatches;std::vector<unsigned> palette;
        require(colors.prepare_previews(globals,career,profile,swatches,palette,error),"paint variants");
        FrontendGpuScene scene;
        require(scene.load_garage(root,1280,720,swatches,error),"cached spoiler paints");
        scene.focus_part(colors.focus_slot());
        for(unsigned i=0;i<100;++i)require(scene.frame(1.F/60,1000,error),"paint camera");
        const auto render=[&](unsigned row){
            std::vector<unsigned char> pixels;
            require(scene.select_part(palette.at(row),error)&&scene.frame(0,1000,error)&&
                    scene.render_reference(pixels,error),"render swatch");
            return pixels;
        };
        const auto before=render(colors.preview_index());
        colors.move_color(1,0);
        require(render(colors.preview_index())!=before,"second swatch changes visible pixels");
        const auto paint=colors.entries().at(colors.preview_index()).part;
        enter();enter();
        auto path=base;path+="-painted-spoiler";CareerProfile read;
        require(bought&&save_career(path,career,profile,error)&&load_career(path,career,read,error)&&
                read.ride.installed[38]==paint&&read.ride.installed[11]==profile.ride.installed[11],
                "paint and wing persist");
        for(const auto* suffix:{".0",".1"}){auto file=path;file+=suffix;std::filesystem::remove(file);}
    }
    CarAssets assets;
    require(load_car_assets(root/"Global/GLOBALB.BUN","GOLF",assets,error),"assets");
    for(unsigned i=0;i<std::size(wings);++i) {
        const auto& w=wings[i];const auto& e=menu.entries()[i];
        require(e.available&&e.name==w.name,"free selection "+e.name);
        const auto& ride=variants.at(indices.at(i));
        StockFrameInputs inputs;StockFrame frame;
        require(read_race_car_inputs(root,assets,inputs,true,true,error)&&!inputs.archive_root.empty()&&
                read_exhaust_family_inputs(root,inputs)&&prepare_race_car_frame(inputs,root,ride.request,ride.skin,frame,error,true)&&
                bind_frontend_runtime_skin(frame,ride.request,error)&&
                bind_frontend_sponsors(inputs,ride.request.installed_parts,frame,error),"indexed race "+e.name);
        const auto& slot=frame.report.slots[11];
        const auto& record=frame.parts.records.at(slot.record);
        require(record.upgrade_level==w.level,"level "+e.name);
        if(!i){require(!slot.instance_count&&slot.outcome==StockSlotOutcome::mesh_absent,"bare stock hatch");continue;}
        const std::string stem=std::string("GOLF_STYLE")+w.style+"_SPOILER_";
        require(slot.instance_count==1&&slot.placement==StockPlacement::car_matrix&&
                slot.model==PartModelSource::requested&&record.part_name_hash==e.part&&
                frame.scene.meshes.at(slot.mesh).name==stem+"A","selected model "+e.name);
        for(unsigned lod=0;lod<4;++lod) {
            const auto name=stem+char('A'+lod);
            require(record.lod_mesh_hashes[lod]==bin_hash(name)&&
                    std::count_if(frame.car_geometry.meshes.begin(),frame.car_geometry.meshes.end(),
                        [&](const auto& mesh){return mesh.name==name;})==1,"single LOD "+name);
        }
        const auto& copy=frame.scene.instances.at(slot.first_instance);
        for(unsigned j=0;j<16;++j)require(copy.transform[j]==float(j%5==0),"authored placement "+e.name);
        RenderOptions options;options.car_shading=true;options.material_state=MaterialStateMode::retail;
        RecordedCommands commands;
        require(record_car_commands(frame.scene,options,{},frame.skin_binding.source,commands,error)&&
                validate_recorded_commands(commands,error),"world commands "+e.name);
        unsigned submitted=0;
        for(const auto& draw:commands.owning_draws())if(draw.instance==slot.first_instance) {
            require(draw.texture_resource!=kNoHandle,"world texture "+e.name);++submitted;
        }
        require(submitted==frame.scene.meshes.at(slot.mesh).material_count,"all groups submitted "+e.name);
        bool painted=false;unsigned groups=0;
        for(const auto& draw:frame.scene.draws)if(draw.mesh==slot.mesh) {
            require(draw.drawable&&draw.binding==BindingKind::resolved,"all textures resolved "+e.name);
            painted|=draw.material_key_hash==bin_hash("CARSKIN");
            if(draw.texture_hash==bin_hash("GOLF_SKIN1"))++groups;
        }
        require(painted==w.painted,"material "+e.name);
        if(e.name=="DOWNFORCE")require(groups==3,"all three Downforce skin groups use Golf");
        std::cout<<"GOLF "<<e.name<<" L"<<w.level<<" "<<stem<<"A skin_groups="<<groups<<"\n";
    }
    std::cout<<"PASS Golf spoilers, NG+ hatch rewards, garage bank, indexed race and mixed bumper skins\n";
}
}
