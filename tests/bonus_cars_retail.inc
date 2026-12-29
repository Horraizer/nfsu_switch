#include "nfsu/m3_gtr.h"
#include "bonus_cars_native.inc"
void verify_bonus_cars(const std::filesystem::path& root,const std::filesystem::path& capture,
                       std::size_t required_m3=0) {
    std::string error;
    const auto check=[&](bool ok,const std::string& detail){if(!ok)throw std::runtime_error(detail+" / "+error);};
    CareerCatalog catalog,campaign;
    check(catalog.load_free_drive(root,error)&&campaign.load(root,error),"bonus catalogs");
    const unsigned extra=m3_pack_available(root)?1:0;
    const auto visual_bytes=extra?std::filesystem::file_size(root/"Addons/M3GTR.bin"):0;
    if(required_m3) {
        check(extra==1&&visual_bytes==required_m3,"required BMW donor absent or changed");
        check(m3_garage(root).available,"required BMW garage unavailable");
    }
    check(catalog.bonus_cars().size()==std::size(bonus_car_witnesses)+extra,"all earned original descriptors");
    check(catalog.quick_cars(0).size()==catalog.starters().size()+extra,"new profile has no earned bonus cars");
    check(campaign.quick_cars(UINT32_MAX).empty(),"Underground trade-in list excludes presets");
    std::vector<unsigned char> globals;std::vector<RaceTableIssue> issues;
    check(load_race_image(root/"Global/GLOBALB.BUN",globals,issues),"bonus globals");
    if(!capture.empty())check(std::filesystem::create_directory(capture),"fresh bonus capture directory");
    FrontendArt art;check(art.load(root,error,false)&&art.load_career_pages(root,catalog,error),"bonus UI atlas");
    unsigned rendered=0;
    auto launch=[&](const CareerBonusCar* bonus,const CareerProfile& p,const CareerRideSetup& setup) {
        FrontendGpuScene preview;check(preview.load_garage(root,1280,720,{setup},error),"bonus live preview");
        check(preview.frame(.016F,64,error)&&validate_recorded_commands(preview.commands(),error),"bonus preview commands");
        FrontendUiFrame ui;art.record_free_drive(1280,720,catalog,p,1,0,"",ui);
        check(!ui.vertices.empty(),"bonus car chooser UI");
        if(!capture.empty()) {
            std::vector<unsigned char> rgba;check(preview.render_reference(rgba,error),"bonus preview pixels");
            art.draw_free_drive({rgba.data(),1280,720,1280*4},catalog,p,1,0,"");
            std::ofstream file(capture/(bonus->preset+".tga"),std::ios::binary);
            check(write_tga(file,1280,720,rgba,error),"bonus capture");
        }
        // Use the production Quick Race path, including opponent adaptation,
        // the selected human dress, GO and a frame from the running race.
        const auto courses=catalog.quick_courses(QuickRaceMode::circuit);
        check(!courses.empty(),"bonus circuit course");
        const auto& course=catalog.free_courses().at(courses.front());
        RaceCarDress dress;dress.request=&setup.request;dress.skin=&setup.skin;
        M3VisualSource model_root{root,setup.m3_body};
        if(setup.m3_gtr)dress.user=&model_root;
        dress.bind=[](StockFrame& frame,const StockFrameInputs& inputs,const StockSceneRequest& request,std::string& err,void* model) {
            return bind_frontend_runtime_skin(frame,request,err)&&bind_frontend_sponsors(inputs,request.installed_parts,frame,err)&&
                (!model||static_cast<const M3VisualSource*>(model)->bind(frame,err));
        };
        QuickRaceOptions options;options.m3_gtr=setup.m3_gtr;options.mode=QuickRaceMode::circuit;options.opponents=3;options.traffic=0;
        IntroGrid grid;check(load_race_grid(root,course.event,p.car,options.difficulty,grid,error,&setup.performance,&dress,
            course.round,GridPlayerVisuals::load_with_scene,&options),"bonus starting grid");
        RaceRun run;check(run.set_event(course.event,error,course.round)&&run.set_quick_race(options,error)&&
            run.set_car(p.car,error)&&run.set_performance_levels(setup.performance,error),"bonus race configuration");
        const IntroGridActor* player=nullptr;std::vector<RaceRivalSetup> rivals;std::array<int,3> contexts{};
        for(const auto& actor:grid.actors) {
            if(actor.config.role==Event0Role::human){player=&actor;continue;}
            contexts[rivals.size()]=actor.config.selected_context;
            rivals.push_back({actor.placement_spec,actor.pose,actor.hull,actor.config.event_label,actor.config.visual.car,actor.config.ai_mode,actor.config.config_id});
        }
        check(player&&run.set_intro_grid(player->pose,player->hull,rivals,contexts,error,player->config.final_grid),"bonus runtime grid");
        grid.course={};
        CarAssets assets;check(load_car_assets(root/"Global/GLOBALB.BUN",p.car,assets,error),"bonus race assets");
        RaceGpuScene scene;
        if(setup.m3_gtr){scene.set_silhouette_shadows(true);scene.set_race_visuals(true);scene.set_crash_windows(true);}
        check(scene.load(posix_file_system(),root,error,nullptr,nullptr,false,true,true,&assets,&dress,
            course.event,false,course.round),"bonus race scene");
        for(auto& actor:grid.actors)if(actor.config.role==Event0Role::opponent)
            check(scene.add_rival(std::move(actor.frame->scene),std::move(actor.base_instances),actor.frame->skin_binding.source,
                std::move(actor.shadow),error,false,actor.glow_anchors,&actor.hull,std::move(actor.neon)),"bonus opponent upload");
        check(run.start(root,scene.track(),error),"bonus race start");
        if(setup.m3_gtr)scene.bind_damage_layouts(run.session());
        unsigned driving=0,step=0;
        for(;step<1800&&driving<120;++step) {
            auto buttons=run.session().timing().go_valid?gamepad_button_bit(GamepadButton::trigger_right):0;
            if(setup.m3_gtr&&driving>=110)buttons|=gamepad_button_bit(GamepadButton::shoulder_left);
            driving+=buttons!=0;
            check(run.simulate(race_input_frame({1,buttons,0},step),error)&&run.commit(error),"bonus live simulation");
            if(setup.m3_gtr)scene.advance_particles(run.session());
        }
        check(driving==120&&run.session().timing().outcome==RaceOutcome::running,"bonus drives after GO");
        RaceGpuFrame frame;check(scene.frame(run.session(),frame,error)&&validate_recorded_commands(frame.commands,error),"bonus running race frame");
        if(setup.m3_gtr) {
            const auto& particles=scene.particles();
            const auto q=run.session().car().orientation;
            unsigned pipes=0;
            for(unsigned j=0;j<particles.exhaust_count();++j) {
                const auto& p=particles.exhaust(j);
                if(p.water_owner!=0||p.elapsed_seconds!=0)continue;
                const auto v=p.velocity;
                // Project on the car's right (-local Y), independent of heading.
                const double right=2*(q.w*q.z-q.x*q.y)*v.x+(2*(q.x*q.x+q.z*q.z)-1)*v.y-
                                   2*(q.y*q.z+q.w*q.x)*v.z;
                check(p.water_node<2&&right>.85*std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z),"BMW side jet direction");
                pipes|=1U<<p.water_node;
            }
            check(pipes==3,"BMW flames from both side pipes");
            const auto& h=run.session().spec().handling;
            check(h.mass==1.3F && h.rear_drive_fraction==1 && h.torque[4]>.63F &&
                  h.torque==player->placement_spec.handling.torque,"BMW grid and live handling");
            bool body=false,wheels=false,shadow=false;
            for(const auto& upload:frame.commands.resource_table().resources) {
                body|=upload.name.find("BMWM3GTRE46_KIT00_BODY_A")!=std::string::npos;
                wheels|=upload.name.find("BMWM3GTRE46_KIT00_FRONT_TIRE_A")!=std::string::npos;
                shadow|=upload.name.find("BMWM3GTRE46_SHADOWIG")!=std::string::npos;
            }
            check(body&&wheels&&shadow,"BMW body, wheels and contact shadow after GO");
            check(std::abs(h.struts[0].spring-113.8324F)<.001F&&h.struts[1].spring<h.struts[0].spring&&
                  h.tyres[0].static_friction==2.2F&&h.tyres[1].static_friction==2.3F&&
                  std::abs(2*h.service_brake*h.brake_balance-.81348F)<1e-5F&&
                  std::abs(h.drag-.00032F)<1e-8F&&std::abs(h.downforce_front+h.downforce_rear-.6F)<1e-6F&&
                  h.clutch_rate==4.F&&h.struts[1].spring==player->placement_spec.handling.struts[1].spring,
                  "BMW axle, suspension, brakes, clutch and aero profile");
            const bool ps2=visual_bytes==kM3Ps2VisualBytes;
            const bool enhanced=visual_bytes==kM3VisualBytes||ps2;
            check(enhanced||visual_bytes==kM3LegacyVisualBytes,"known BMW visual edition");
            const auto& layout=run.session().spec().damage_layout;
            const auto verify=[&](unsigned damage,bool stopping) {
                const auto& commands=frame.commands;
                const auto& resources=commands.resource_table().resources;
                unsigned lights=0,panes=0;
                bool floor=false,wing=false,paint=false;
                const auto exact_rgba=[](const UploadResource& resource,unsigned width,unsigned height){
                    return resource.texture.format==TextureUploadFormat::rgba8&&
                           resource.texture.width==width&&resource.texture.height==height&&
                           resource.bytes==std::uint64_t(width)*height*4;
                };
                for(auto i=commands.static_track_draw_count();i<commands.draw_count();++i) {
                    const auto& draw=commands.draw_view(i).definition;
                    if(draw.vertex_resource==kNoHandle||draw.texture_resource==kNoHandle)continue;
                    const auto& name=resources.at(draw.vertex_resource).name;
                    if(name.find("BMWM3GTRE46_")==std::string::npos)continue;
                    if(name.find("BMWM3GTRE46_SPOILER_A")!=std::string::npos)wing=true;
                    const auto& texture=resources.at(draw.texture_resource);
                    if(texture.texture_hash==0xbd1f0e0aU)
                        floor=ps2?exact_rgba(texture,128,64):texture.bytes>=256*64*4;
                    if(texture.texture_hash==bin_hash("BMWM3GTRE46_0"))
                        paint=exact_rgba(texture,512,512);
                    if(texture.texture_hash==kM3BrakeOn||texture.texture_hash==kM3BrakeOff) {
                        check(texture.texture_hash==(enhanced&&stopping?kM3BrakeOn:kM3BrakeOff),
                              "BMW brake light texture");
                        if(ps2)check(exact_rgba(texture,128,64),"BMW PS2 lamp dimensions");
                        ++lights;
                    }
                    check(name.find("BMWM3GTRE46_BASE_A")==std::string::npos,"duplicate glass mesh");
                    if(draw.window_slot<0)continue;
                    const unsigned pane=draw.window_slot;
                    check(pane<6&&!(panes&(1U<<pane))&&layout.sectors[8+pane]>=0,"BMW pane markers");
                    const unsigned level=car_window_level(damage,pane);
                    check(texture.texture_hash==(level?kCrashWindowHashes[2*(level-1)]:bin_hash("BMWM3GTRE46_9")),
                          "BMW pane damage state");
                    panes|=1U<<pane;
                }
                if(ps2)check(paint,"BMW PS2 paint dimensions");
                if(setup.m3_body!=kM3Auto)check(wing,"configured BMW wing reaches the race");
                check(panes==63&&lights==4&&floor,"BMW six windows, both rear lamps and underbody");
            };
            auto& car=const_cast<VehicleState&>(run.session().car());
            verify(car.panel_damage.parts,false);
            const auto saved=car.panel_damage;
            for(unsigned phase=0;phase<4;++phase) {
                car.panel_damage.parts=0;
                for(unsigned pane=0;pane<6;++pane)
                    car.panel_damage.parts|=((phase+pane)%4)<<(16+2*pane);
                check(scene.frame(run.session(),frame,error),"BMW per-pane damage frame");
                verify(car.panel_damage.parts,false);
            }
            car.panel_damage=saved;
            for(bool brake:{true,false}) {
                for(unsigned i=0;i<12;++i) {
                    const auto b=gamepad_button_bit(brake?GamepadButton::trigger_left:GamepadButton::trigger_right);
                    check(run.simulate(race_input_frame({1,b,0},step++),error)&&
                          run.commit(error),"BMW pedal input");
                }
                check(run.session().animation().braking==brake&&scene.frame(run.session(),frame,error)&&
                      validate_recorded_commands(frame.commands,error),"BMW brake transition");
                verify(run.session().window_damage_parts(),brake);
            }
        }
    };
    if(extra) {
        CareerProfile m3,ordinary;
        CareerRideSetup setup,stock;
        check(catalog.quick_profile(kM3Preset,0,m3,error)&&catalog.valid(m3,error)&&
              catalog.quick_profile(kM3Carrier,0,ordinary,error)&&
              catalog.quick_car_label(m3)=="BMW M3 GTR","independent BMW bonus");
        check(resolve_career_ride(globals,catalog,m3,setup,error)&&setup.m3_gtr&&
              resolve_career_ride(globals,catalog,ordinary,stock,error)&&!stock.m3_gtr,
              "separate BMW and Supra setups");
        if(required_m3)check(catalog.can_customize_m3(m3),"BMW customization enabled");
        if(catalog.can_customize_m3(m3)) {
            const auto rows=quick_race_rows(QuickRaceMode::circuit,RaceType::circuit,true,true);
            check(std::count(rows.begin(),rows.end(),QuickRaceRow::customize)==1&&
                  std::count(rows.begin(),rows.end(),QuickRaceRow::performance)==0,"BMW cosmetics only");
            m3.m3_body=7|(75<<3);
            check(resolve_career_ride(globals,catalog,m3,setup,error)&&setup.m3_body==m3.m3_body,"UG Style 15 wing");
        }
        launch(catalog.bonus_car(kM3Preset),m3,setup);
        std::cout<<"PASS BMW M3 GTR garage, Quick Race grid and live frame\n";
    }
    if(required_m3)return;
    for(const auto& expected:bonus_car_witnesses) {
        const auto* bonus=catalog.bonus_car(expected.preset);check(bonus!=nullptr,"original preset identity");
        check(bonus->points==expected.points&&bonus->performance==expected.performance,"original threshold and performance stores");
        for(auto points:{expected.points-1,expected.points,expected.points+1}) {
            const auto choices=catalog.quick_cars(points);
            check((std::find(choices.begin(),choices.end(),expected.preset)!=choices.end())==(points>=expected.points),"earned threshold boundary");
            CareerProfile p;p.car="unchanged";
            check(catalog.quick_profile(expected.preset,points,p,error)==(points>=expected.points),"selected preset access boundary");
            if(points<expected.points)check(p.car=="unchanged","locked selection leaves current ride intact");
        }
        CareerProfile p;check(catalog.quick_profile(expected.preset,expected.points,p,error),"earned preset selection");
        check(catalog.valid(p,error),"valid Quick Race preset");
        check(!campaign.valid(p,error),"bonus identity cannot enter campaign save");
        check(!catalog.quick_car_label(p).empty()&&catalog.quick_car_label(p)!=p.car,"bonus display name differs from ordinary model");
        const auto rows=quick_race_rows(QuickRaceMode::circuit,RaceType::circuit,true);
        for(auto row:{QuickRaceRow::customize,QuickRaceRow::performance,QuickRaceRow::unique})
            check(std::find(rows.begin(),rows.end(),row)==rows.end(),"authored bonus ride is fixed");
        CareerRideSetup setup;check(resolve_career_ride(globals,catalog,p,setup,error),"bonus ride assembly");
        for(unsigned slot=0;slot<120;++slot) {
            const auto index=setup.request.installed_parts.records[slot];
            check(index.has_value(),"explicit bonus slot "+std::to_string(slot));
            const int actual=*index==kNoCarPart?-1:int(*index);
            check(actual==expected.parts[slot],std::string(expected.preset)+" native slot "+std::to_string(slot)+" actual="+std::to_string(actual)+" expected="+std::to_string(expected.parts[slot]));
        }
        auto changed=p;changed.ride.performance.fill(3);changed.ride.unique.fill(true);
        check(career_performance_levels(catalog,changed).engine_a==int(expected.performance[2]),"bonus does not inherit ordinary quick tuning");
        check(!career_performance_levels(catalog,changed).nitrous_item,"bonus has no sandbox unique override");
        CareerProfile ordinary;check(catalog.free_profile(p.car,ordinary,error),"return to ordinary model");
        check(ordinary.bonus_preset.empty()&&ordinary.ride.performance==CareerRide{}.performance,"ordinary choice clears preset");
        auto cached=ordinary.ride;cached.performance.fill(1);
        const auto paint=setup.request.installed_parts.records[30];
        check(paint&&*paint!=kNoCarPart,"original bonus paint for ordinary cache");
        cached.installed[30]=catalog.tuning().parts().records[*paint].part_name_hash;
        auto resumed=p;
        check(catalog.quick_profile(p.car,0,resumed,error,&cached),"unearned bonus falls back through ordinary selection");
        check(resumed.bonus_preset.empty()&&resumed.ride.performance==cached.performance&&resumed.ride.installed==cached.installed,
            "profile-switch fallback preserves ordinary tuning and paint");
        check(catalog.quick_profile(expected.preset,expected.points,resumed,error,&cached)&&resumed.ride.installed==CareerRide{}.installed&&
            resumed.ride.performance==expected.performance,"bonus cannot inherit an ordinary cached ride");
        check(CareerGarage::installed_signature(ordinary)!=CareerGarage::installed_signature(p),"same-model preset refreshes resident preview");
        launch(bonus,p,setup);
        ++rendered;
        std::cout<<"PASS bonus "<<bonus->preset<<" car="<<p.car<<" points="<<bonus->points<<" parts and preview\n"<<std::flush;
    }
    check(rendered==std::size(bonus_car_witnesses),"every bonus preview loaded");
    CareerProfile earned;
    check(campaign.intro_won(earned,error)&&campaign.movie_finished(earned,error),"earned save setup");
    earned.style_points=0;earned.style_high_water=3000000;
    const auto base=std::filesystem::temp_directory_path()/("nfsu-bonus-save-"+std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    check(save_career(base,campaign,earned,error),"earned high-water save");CareerProfile restored;
    check(load_career(base,campaign,restored,error),"earned high-water reload");
    check(catalog.quick_cars(restored.style_high_water).size()==catalog.starters().size()+rendered+extra,"earned access survives penalty and restart");
    check(catalog.quick_cars(CareerProfile{}.style_high_water).size()==catalog.starters().size()+extra,"fresh profile cannot inherit earned cars");
    for(unsigned slot=0;slot<2;++slot){auto file=base;file+="."+std::to_string(slot);std::filesystem::remove(file);}
    std::cout<<"PASS bonus cars, original parts, earned thresholds, profile isolation and saved access\n";
}
