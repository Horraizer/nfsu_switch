#include "nfsu/intro_grid.h"
#include "grid_car_bank.h"
#include "race_selection.h"
#include "nfsu/m3_handling.h"
#include "nfsu/car_collision_hull.h"
#include "nfsu/frontend_preset.h"
#include "nfsu/frontend_scene.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/track_slice.h"
#include "nfsu/ai_action.h"
#include "nfsu/quick_rival.h"
#include "nfsu/ai_powertrain.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
namespace nfsu {
namespace {
// The validated global image already supplies the roster and adaptive
// rivals. Use the same car record for the player and traffic too.
bool grid_spec(const CarTypeTable& types,const std::vector<unsigned char>& globals,
               const std::string& car,const VehicleUpgradeLevels& levels,
               VehicleSpec& spec,std::string& error) {
    const auto index=find_car_type(types,car);
    if(!types.ok()||index==kNoCarType){error="performance setup: invalid or missing car record";return false;}
    const auto offset=types.records[index].offset;
    if(offset>globals.size()||kVehicleRecordSize>globals.size()-offset) {
        error="performance setup: short car record read";return false;
    }
    return make_race_vehicle_spec(globals.data()+offset,kVehicleRecordSize,levels,spec,error);
}
bool select_traffic(const CarTypeTable& types,const std::vector<unsigned char>& globals,
                    unsigned track,std::size_t count,std::vector<int>& ids,std::string& error,
                    std::uint32_t& random,const std::vector<int>* retained=nullptr) {
    if(!count)return true;
    if(!types.ok()){error="traffic car table unavailable";return false;}
    // The input is the global state at the 4B3B20 traffic roster boundary.
    std::array<TrafficModelRecord,35> models{};
    if(types.records.size()!=models.size()){error="traffic model table extent";return false;}
    for(const auto& type:types.records) {
        if(type.index>=models.size()||type.offset>globals.size()||
           0xc90>globals.size()-type.offset||
           !decode_traffic_model_record(globals.data()+type.offset,0xc90,models[type.index])||
           models[type.index].id!=int(type.index)) {error="traffic model record invalid";return false;}
    }
    if(count>kRaceTrafficCapacity){error="authored traffic pool exceeds supported capacity";return false;}
    ids.reserve(count);
    for(unsigned i=0;i<count;++i) {
        const int id=retained?(*retained)[i]:choose_traffic_model(models.data(),models.size(),track,ids.data(),i,random).id;
        if(id<0||id>=int(types.records.size())||models[unsigned(id)].category!=2){error="intro traffic pool unavailable";return false;}
        ids.push_back(id);
    }
    return true;
}
bool load_traffic(const std::filesystem::path& root,const CarTypeTable& types,const std::vector<unsigned char>& globals,
                  const std::vector<int>& ids,std::vector<IntroGridActor>& out,std::string& error,bool compact,TrackSliceLoadObserver* loading) {
    if(ids.empty())return true;
    GridCarBank traffic(root,false);
    out.reserve(ids.size());
    for(const auto id:ids) {
        // 4B3B7D consumes the skin RNG even though 57D160 does not store its
        // first stack argument in this PC executable. Do not invent a skin alias.
        const auto& name=types.records[unsigned(id)].name;
        IntroGridActor actor;actor.request=stock_car_request(name);
        if(!resolve_traffic_assets(types,name,actor.assets,error))return false;
        if(loading)loading->checkpoint("traffic bank");
        if(!traffic.load(actor.assets,error))return false;
        if(loading)loading->checkpoint("traffic inputs");
        const auto& inputs=traffic.inputs;
        if(!decode_car_collision_hull(inputs.file(StockFrameFile::car_geometry).bytes,bin_hash(name+"_CV"),actor.hull)) {
            error="traffic collision solid unavailable: "+name;return false;
        }
        actor.frame=std::make_unique<StockFrame>();auto& frame=*actor.frame;
        if(!prepare_stock_frame(inputs,actor.request,frame,error)||

           !grid_spec(types,globals,name,{},actor.placement_spec,error))return false;
        // 56A130 uses the loaded texture registry. Most traffic SHADOWIG
        // records are in Cars/TEXTURES.BIN, even though the body pack is local.
        const auto shadow_hash=bin_hash(name+"_SHADOWIG");
        const auto has_shadow=[shadow_hash](const TexturePack& pack) {
            return std::any_of(pack.textures.begin(),pack.textures.end(),
                [shadow_hash](const auto& texture){return texture.hash==shadow_hash;});
        };
        const TexturePack* shadow_pack=&frame.car_pack;
        auto shadow_file=StockFrameFile::car_textures;
        if(!has_shadow(*shadow_pack)) {
            const auto& shared=frame.shared_sets.at(1).packs;
            const auto found=std::find_if(shared.begin(),shared.end(),has_shadow);
            shadow_pack=found==shared.end()?nullptr:&*found;
            shadow_file=StockFrameFile::shared_car_textures;
        }
        // 56F22F skips the texture pass when the lookup returned null.
        if(shadow_pack &&
           (!prepare_car_shadow(name,inputs,*shadow_pack,actor.shadow,error,shadow_file)||
            !prepare_car_shadow_bounds(inputs,frame,actor.shadow,error)))return false;
        actor.glow_anchors=collect_car_glow_anchors(frame);
        actor.base_instances=frame.scene.instances;
        if(loading)loading->checkpoint("traffic frame");
        if(compact) {
            auto resident=std::make_unique<StockFrame>();
            resident->scene=std::move(frame.scene);
            actor.frame=std::move(resident);
        }
        out.push_back(std::move(actor));
    }
    return true;
}

// 4B3C60 permutes the retail stock roster and finds an opponent within
// the player's performance ceiling. 4B4590 samples the cumulative context
// table in GLOBALB (0x34B00 + 0x788).
bool configure_quick_grid(Event0SetupDescriptor& grid,const CarTypeTable& types,
    const std::vector<unsigned char>& globals,const unsigned char* ai,const QuickRaceOptions& options,
    const VehicleSpec& player,const VehicleUpgradeLevels& player_levels,const CarPartDatabase& db,
    std::array<InstalledPartSelection,4>& dresses,std::vector<int>& traffic,
    std::optional<std::uint32_t> traffic_roster_seed,std::string& error) {
    constexpr std::array<unsigned,20> cars{{1,3,6,9,7,10,11,12,13,14,4,15,16,8,5,0,17,2,18,19}};
    if(!ai||types.records.size()<cars.size()||options.opponents>3||options.difficulty>2) {
        error="quick race rival inputs invalid";return false;
    }
    float player_rating=0,slip=0;
    if(!ai_setup_performance(player.handling,player_rating,slip)){error="quick race player rating refused";return false;}
    std::array<float,20> rating{};
    for(const auto id:cars) {
        const auto offset=types.records[id].offset;
        VehicleSpec stock;
        if(offset>globals.size()||kVehicleRecordSize>globals.size()-offset||
           !make_race_vehicle_spec(globals.data()+offset,kVehicleRecordSize,{},stock,error)||
           !ai_setup_performance(stock.handling,rating[id],slip)) {
            if(error.empty())error="quick race stock rival rating refused";
            return false;
        }
    }
    std::uint32_t rng=options.seed;
    const auto random=[&](unsigned bound) {
        return quick_rival_random(rng,bound);
    };
    grid.racer_count=options.opponents+1;
    bool player_model_used=false; //4B4040 permits at most one player-model rival.
    for(unsigned i=1;i<grid.racer_count;++i) {
        std::array<int,20> order;order.fill(-1);
        for(const auto car:cars) {
            auto at=random(order.size());
            while(order[at]>=0)at=(at+(random(100)>50?1U:19U))%order.size();
            order[at]=static_cast<int>(car);
        }
        unsigned selected=0;
        bool found=false;
        for(float allowance=15.F;!found;allowance*=2)for(const auto car:order) {
            if((!player_model_used||types.records[car].name!=grid.actors[0].visual.car)&&
               rating[car]<=player_rating+allowance) {selected=unsigned(car);found=true;break;}
        }
        player_model_used|=types.records[selected].name==grid.actors[0].visual.car;
        auto& actor=grid.actors[i];actor={};
        actor.config_id=static_cast<std::int8_t>(99+i);actor.role=Event0Role::opponent;
        actor.visual.car=types.records[selected].name;actor.event_label=actor.visual.car;
        actor.selected_context=static_cast<std::int16_t>(quick_rival_context(ai,options.difficulty,rng));
    }
    //4B4380: performance matching and appearance run after driver selection,
    //in actor configuration order, before the human grid-slot swap. The port
    //seed remains explicit, not the original global RNG's pre-menu history.
    for(unsigned i=1;i<grid.racer_count;++i) {
        auto& actor=grid.actors[i];
        const auto id=find_car_type(types,actor.visual.car);
        if(id==kNoCarType){error="quick rival selected model missing";return false;}
        const auto* record=globals.data()+types.records[id].offset;
        VehicleUpgradeLevels levels;VehicleSpec spec;
        if(!adaptive_rival_setup(record,kVehicleRecordSize,player,player_levels,levels,spec,error)||
           !quick_rival_visual(db,actor.visual.car,record,kVehicleRecordSize,levels,rng,dresses[i],error))return false;
        actor.performance=levels;
    }
    // 4B4C10/4B4E4E/4B5998 continue the settings stream through 4B3AC0
    // before 4B4610. Defer asset loading until the racer bank is released.
    const auto count=race_traffic_pool_size(grid.track,options.traffic,unsigned(grid.race.direction));
    if(count<0||unsigned(count)>kRaceTrafficCapacity){error="quick race traffic pool invalid";return false;}
    grid.traffic.selector=options.traffic;
    grid.traffic.requested_configs=static_cast<std::uint8_t>(count);
    if(traffic_roster_seed)rng=*traffic_roster_seed;
    if(!select_traffic(types,globals,grid.race.track,count,traffic,error,rng))return false;
    // 4B4610 draws a config index. Config zero is the human, initially
    // last. No opponent means no draw. Knockout returns at 4B5083.
    const auto swap=options.opponents&&options.mode!=QuickRaceMode::lap_knockout?random(grid.racer_count):0U;
    grid.desired_player_grid=static_cast<std::uint8_t>(swap?swap:grid.racer_count);
    for(unsigned i=0;i<grid.racer_count;++i) {
        auto& actor=grid.actors[i];
        actor.initial_grid=static_cast<std::uint8_t>(i?i:grid.racer_count);
        actor.final_grid=static_cast<std::uint8_t>(i?(i==grid.desired_player_grid?grid.racer_count:i):grid.desired_player_grid);
        grid.grid_config_ids[actor.final_grid-1]=actor.config_id;
    }
    return true;
}
}
bool load_quick_race_traffic(const std::filesystem::path& root,const SupportedRaceSelection& race,
    unsigned density,std::vector<IntroGridActor>& out,std::string& error,std::uint32_t random,TrackSliceLoadObserver* loading) {
    if(density>3){error="invalid traffic density";return false;}
    std::vector<IntroGridActor> next;
    if(density&&race.type!=RaceType::drift) {
        std::vector<unsigned char> globals;std::vector<RaceTableIssue> issues;
        if(!load_race_image(root/"Global/GLOBALB.BUN",globals,issues)) {
            error="traffic catalog unavailable";return false;
        }
        const auto table=parse_track_info_table(globals.data(),globals.size());
        const auto* track=find_track_info(table,race.slot.track);
        const auto count=track?race_traffic_pool_size(*track,density,unsigned(race.slot.direction)):-1;
        if(!table.ok()||count<0){error="traffic track selection invalid";return false;}
        if(loading)loading->checkpoint("traffic roster");
        const auto types=parse_car_type_table(globals.data(),globals.size());
        std::vector<int> ids;
        if(!select_traffic(types,globals,race.slot.track,unsigned(count),ids,error,random)||
           !load_traffic(root,types,globals,ids,next,error,true,loading))return false;
    }
    out=std::move(next);error.clear();return true;
}
bool load_race_grid(const std::filesystem::path& root,unsigned event,const std::string& car,
                     unsigned difficulty,IntroGrid& out,std::string& error,const VehicleUpgradeLevels* owned_levels,
                     const RaceCarDress* owned_dress,unsigned race_index,GridPlayerVisuals player_visuals,
                     const QuickRaceOptions* quick,std::optional<std::uint32_t> traffic_roster_seed,
                     std::optional<std::uint32_t> campaign_random,TournamentTrafficRoster* tournament_traffic,
                     TrackSliceLoadObserver* loading) {
    IntroGrid next;
    SupportedRaceSelection requested;
    if(!supported_race_selection(event,race_index,requested)){error="unsupported event or tournament round";return false;}
    const auto track=root/"Tracks"/track_bundle_file_name(requested.slot.track);
    if(loading)loading->checkpoint("grid setup");
    RaceGridImages presets;
    const auto setup=load_race_grid_setup(root/"FrontEnd/FrontB.lzc",root/"Global/GLOBALB.BUN",
                                          track,event,car,difficulty,race_index,&presets);
    if(!setup.ok()) {error=setup.issues.empty()?"intro setup unavailable":setup.issues.front().message;return false;}
    next.setup=setup.descriptor;
    SupportedRace selection;
    if(!resolve_supported_race(event,race_index,&next.setup->event,&next.setup->track,selection,error))return false;
    if(loading)loading->checkpoint("grid course");
    if(!load_vehicle_track_course(track,selection.slot.laps,selection.slot.direction,selection.track.lap_skip,0,next.course,error))return false;
    const auto& globals=presets.globals;
    const auto db=parse_car_part_database(globals.data(),globals.size());
    const auto types=parse_car_type_table(globals.data(),globals.size());
    if(!types.ok()){error="grid car table invalid";return false;}
    const unsigned char* ai_configuration=nullptr;std::size_t ai_configuration_size=0;
    if(quick||selection.type==unsigned(RaceType::drag)) {
        const auto word=[](const unsigned char* p) {
            return unsigned(p[0])|(unsigned(p[1])<<8)|(unsigned(p[2])<<16)|(unsigned(p[3])<<24);
        };
        for(std::size_t p=0;p+8<=globals.size();) {
            const auto tag=word(globals.data()+p),size=word(globals.data()+p+4);p+=8;
            if(size>globals.size()-p){error="drag AI configuration extent";return false;}
            if(tag==0x34b00) {
                if(ai_configuration){error="duplicate drag AI configuration";return false;}
                ai_configuration=globals.data()+p;ai_configuration_size=size;
            }
            p+=size;
        }
        if(!ai_configuration||ai_configuration_size!=0x82C){error="race AI configuration absent or invalid";return false;}
    }
    const auto reference=std::find_if(next.setup->actors.begin(),next.setup->actors.end(),
        [](const auto& actor){return actor.role==Event0Role::human;});
    if(reference==next.setup->actors.end()||!reference->performance){error="adaptive human setup absent";return false;}
    const auto reference_levels=event!=0&&owned_levels?*owned_levels:*reference->performance;
    VehicleSpec reference_spec;
    if(!grid_spec(types,globals,reference->visual.car,reference_levels,reference_spec,error))return false;
    const bool player_m3=(quick&&quick->m3_gtr)||(owned_dress&&owned_dress->m3_gtr);
    if(player_m3&&!apply_m3_handling(reference_spec,error))return false;
    std::array<InstalledPartSelection,4> quick_dresses{};
    std::vector<int> traffic_ids;
    if(quick) {
        auto grid=std::make_shared<Event0SetupDescriptor>(*next.setup);
        if(!configure_quick_grid(*grid,types,globals,ai_configuration,*quick,reference_spec,reference_levels,db,
                                 quick_dresses,traffic_ids,traffic_roster_seed,error))return false;
        next.setup=std::move(grid);
    }
    const bool compact=player_visuals==GridPlayerVisuals::load_with_scene && !root.empty();
    std::unique_ptr<GridCarBank> bank;
    if(compact)bank=std::make_unique<GridCarBank>(root,true);
    if(loading)loading->checkpoint("grid roster");
    next.actors.resize(next.setup->racer_count);
    for(std::size_t slot=0;slot<next.actors.size();++slot) {
        auto& actor=next.actors[slot];
        const auto id=next.setup->grid_config_ids[slot];
        const auto found=std::find_if(next.setup->actors.begin(),next.setup->actors.end(),
            [id](const auto& config){return config.config_id==id;});
        if(found==next.setup->actors.end()) {error="intro grid actor absent";return false;}
        actor.config=*found;const auto& preset=actor.config.visual;
        actor.request=stock_car_request(preset.car);
        const bool random_dress=quick&&actor.config.role==Event0Role::opponent;
        if(random_dress) {
            const auto index=static_cast<std::size_t>(found-next.setup->actors.begin());
            actor.request.installed_parts=quick_dresses[index];
        }
        if(!preset.name.empty() && !resolve_frontend_preset_parts(presets.front,static_cast<std::size_t>(preset.offset),preset.car,
            preset.name,db,actor.request.installed_parts,error))return false;
        actor.skin=stock_car_skin(preset.car);
        if(((!preset.name.empty()||random_dress) && !resolve_frontend_preset_skin(globals,preset.car,db,actor.request.installed_parts,
            actor.skin.selection,error)) ||
           !resolve_car_assets(types,preset.car,actor.assets,error))return false;
        const bool owned=event!=0&&actor.config.role==Event0Role::human&&owned_dress;
        if(owned) {
            if(!owned_dress->request||!owned_dress->skin||owned_dress->request->car_type_name!=preset.car) {
                error="owned grid dress incompatible with human car";return false;
            }
            actor.request=*owned_dress->request;actor.skin=*owned_dress->skin;
        }
        const auto hull_hash=bin_hash(preset.car+"_CV");
        if(actor.config.role==Event0Role::human && player_visuals==GridPlayerVisuals::load_with_scene) {
            // The scene will prepare this dress once. The grid only needs the
            // authored collision hull for the initial pose and race physics.
            std::vector<unsigned char> geometry;
            std::vector<RaceTableIssue> geometry_issues;
            if(!load_race_image(root/actor.assets.geometry_path,geometry,geometry_issues) ||
               !decode_car_collision_hull(geometry,hull_hash,actor.hull)) {
                error="intro selected collision solid unavailable: "+preset.car;return false;
            }
            if(loading)loading->checkpoint("grid player hull");
        } else {
            if(loading)loading->checkpoint("grid bank");
            auto* shared=actor.config.role==Event0Role::opponent?bank.get():nullptr;
            StockFrameInputs single;
            auto& inputs=shared?shared->inputs:single;
            if(shared) {
                if(!shared->load(actor.assets,error))return false;
            }else {
                if(!read_car_frame_inputs(root,actor.assets,inputs,true,error)) {
                    error=car_frame_inputs_error(inputs,error,root);return false;
                }
                if(!read_exhaust_family_inputs(root,inputs)) {error="intro shared exhaust unreadable";return false;}
            }
            if(loading)loading->checkpoint("grid inputs");
            if(!decode_car_collision_hull(inputs.file(StockFrameFile::car_geometry).bytes,hull_hash,actor.hull)) {
                error="intro selected collision solid unavailable: "+preset.car;return false;
            }
            actor.frame=std::make_unique<StockFrame>();
            auto& frame=*actor.frame;
            if(!prepare_stock_frame(inputs,actor.request,actor.skin,frame,error,true,shared?&shared->geometry:nullptr) ||
               (owned&&owned_dress->bind&&!owned_dress->bind(frame,inputs,actor.request,error,owned_dress->user)) ||
               (!owned&&(!preset.name.empty()||random_dress) && !bind_frontend_runtime_skin(frame,actor.request,error)) ||
               (!owned&&(!preset.name.empty()||random_dress) && !bind_frontend_sponsors(inputs,actor.request.installed_parts,frame,error)) ||
               !prepare_car_shadow(preset.car,inputs,frame.car_pack,actor.shadow,error) ||
               !prepare_car_shadow_bounds(inputs,frame,actor.shadow,error))return false;
            if(random_dress) {
                actor.neon=std::make_unique<CarNeonAsset>();
                if(!prepare_car_neon(inputs,frame,actor.shadow,*actor.neon,error))return false;
                if(!actor.neon->enabled)actor.neon.reset();
            }
        }
        auto levels=actor.config.role==Event0Role::human?reference_levels:actor.config.performance.value_or(VehicleUpgradeLevels{});
        if(actor.config.role==Event0Role::opponent) {
            if(actor.assets.record_offset>globals.size()||kVehicleRecordSize>globals.size()-actor.assets.record_offset) {
                error="adaptive selected record outside GLOBALB";return false;
            }
            const auto* record=globals.data()+actor.assets.record_offset;
            if(quick) {
                if(!make_race_vehicle_spec(record,kVehicleRecordSize,levels,actor.placement_spec,error))return false;
            }else if(!adaptive_rival_setup(record,kVehicleRecordSize,reference_spec,reference_levels,
                levels,actor.placement_spec,error,actor.config.tuning_selector))return false;
            actor.config.performance=levels;
            if(selection.type==unsigned(RaceType::drag)) {
                //476DC4 skips the quick-race difficulty override in Underground
                //mode1. Its gearbox retains constructor clutch scaleDC=1.
                constexpr float quick_clutch[]={.4F,.8F,1.F};
                actor.placement_spec.drag_clutch_scale=quick?quick_clutch[difficulty]:1.F;
                //476EC0 maps context0 back to row0; only negative or >9
                //contexts retain the constructor's default bounds.
                if(actor.config.selected_context>=0 && actor.config.selected_context<=9) {
                    AiSpeedConfiguration configuration;
                    if(!ai_speed_configuration(ai_configuration,ai_configuration_size,
                        actor.config.selected_context,configuration)) {error="drag shift context invalid";return false;}
                    actor.placement_spec.drag_shift_offsets=configuration.drag_shift_offsets;
                }
            }
        } else {
            actor.config.performance=levels;
            if(!grid_spec(types,globals,preset.car,levels,actor.placement_spec,error))return false;
            if(player_m3&&actor.config.role==Event0Role::human) {
                actor.placement_spec=reference_spec;
                fit_m3_hull(actor.hull);
            }
        }
        int marker=-1;
        if(!vehicle_track_grid_pose(next.course,static_cast<int>(slot),actor.pose,marker,error))return false;
        const auto& actual_marker=next.course.track.markers.at(static_cast<std::size_t>(marker));
        if(!quick&&(actual_marker.param!=actor.config.marker.index || actual_marker.angle!=actor.config.marker.raw_angle ||
           !std::equal(actor.config.marker.raw_position.begin(),actor.config.marker.raw_position.end(),actual_marker.position))) {
            error="intro grid marker mismatch";return false;
        }
        VehicleModel model(actor.placement_spec);
        if(!model.reset(actor.state,actor.pose)) {error="intro placement refused: "+model.error();return false;}
        if(actor.frame) {
            auto& frame=*actor.frame;
            actor.glow_anchors=collect_car_glow_anchors(frame);
            if(actor.config.role==Event0Role::opponent)
                actor.stop_images=take_race_stop_images(frame,actor.assets.car_type_name);
            actor.base_instances=frame.scene.instances;
            if(!drive_place_instances(actor.base_instances,actor.state,actor.placement_spec,frame.scene.instances)) {
                error="intro body placement refused";return false;
            }
            if(loading)loading->checkpoint("grid frame");
            if(compact&&actor.config.role==Event0Role::opponent) {
                // The scene owns its uploads. Preserve the original marker
                // indices for the exhaust query at handoff, but release the
                // source mesh payloads, texture decode and livery scratch.
                auto resident=std::make_unique<StockFrame>();
                resident->scene=std::move(frame.scene);
                resident->report=std::move(frame.report);
                resident->parts=std::move(frame.parts);
                resident->skinned=frame.skinned;
                resident->skin_binding.source=frame.skin_binding.source;
                const auto markers=[](GeometryReport& dest,GeometryReport& src) {
                    dest.meshes.resize(src.meshes.size());
                    for(std::size_t i=0;i<src.meshes.size();++i)
                        dest.meshes[i].markers=std::move(src.meshes[i].markers);
                };
                markers(resident->car_geometry,frame.car_geometry);
                resident->stock_geometry.resize(frame.stock_geometry.size());
                for(std::size_t i=0;i<frame.stock_geometry.size();++i)
                    markers(resident->stock_geometry[i],frame.stock_geometry[i]);
                actor.frame=std::move(resident);
            }
        }
    }
    bank.reset();
    std::vector<unsigned char>().swap(presets.front);
    // Authored rivals skip the random car and context selection at 4B418F
    // and 4B42A7. DDay uses fixed cars too, but its entries need no preset
    // name. It still makes the same four name draws before traffic selection.
    const bool authored=!quick&&(event==0||std::all_of(next.actors.begin(),next.actors.end(),[](const auto& actor) {
        return actor.config.role!=Event0Role::opponent||!actor.config.visual.name.empty();
    }));
    // 49754A advances the active tournament round. 4ABC20 updates only
    // track, lap skip, direction and laps; the 4B3AC0 traffic slots persist.
    const bool tournament=tournament_traffic&&!quick&&!traffic_roster_seed&&supported_tournament_row(event);
    const bool continuing=tournament&&tournament_traffic->event==event;
    const auto* retained=continuing?&tournament_traffic->car_types:nullptr;
    const bool use_campaign_seed=authored&&campaign_random&&!traffic_roster_seed;
    auto random=traffic_roster_seed.value_or(0x60000000U);
    if(use_campaign_seed)random=continuing?*campaign_random:authored_race_roster_seed(*campaign_random);
    const auto count=retained?retained->size():next.setup->traffic.requested_configs;
    if(!quick&&!select_traffic(types,globals,next.setup->race.track,count,traffic_ids,error,random,retained))return false;
    if(!load_traffic(root,types,globals,traffic_ids,next.traffic,error,compact,loading))return false;
    if(loading)loading->checkpoint("grid prepared");
    if(use_campaign_seed)next.startup_random=race_startup_random(random,next.setup->race.track);
    if(tournament&&!continuing) {
        TournamentTrafficRoster roster;
        roster.event=event;
        for(const auto& actor:next.traffic)roster.car_types.push_back(int(actor.assets.car_type));
        *tournament_traffic=std::move(roster);
    }
    out=std::move(next);error.clear();return true;
}
bool load_intro_grid(const std::filesystem::path& root,IntroGrid& out,std::string& error) {
    return load_race_grid(root,0,"",1,out,error);
}
bool prepare_intro_race(IntroGrid& grid,RaceSession& session,std::string& error) {
    std::vector<RaceRivalSetup> setup;
    unsigned player_grid=1;
    for(auto& actor:grid.actors)if(actor.config.role==Event0Role::opponent) {
        // Traffic keeps its selected stock setup; adaptive tuning applies to racers.
        auto spec=actor.placement_spec;
        spec.nitrous={};
        setup.push_back({spec,actor.pose,actor.hull,actor.config.event_label,actor.config.visual.car,actor.config.ai_mode,actor.config.config_id});
    } else if(actor.config.role==Event0Role::human)player_grid=actor.config.final_grid;
    return session.set_rivals(setup,error,RacePresentation::none,player_grid);
}
}
