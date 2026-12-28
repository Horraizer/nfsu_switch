#include <set>
// Exercise the permanent policy in addition to the all-zone finish test.
// Neither a complete zone union nor the residency model alone tests commit().
void verify_stadium_commits(const std::filesystem::path& root,unsigned event,unsigned round) {
    std::string error;
    const auto need=[&](bool ok){if(!ok)throw std::runtime_error("Stadium event "+std::to_string(event)+": "+error);};
    RaceGpuScene scene;
    need(scene.set_original_draw_distance(true));
    need(scene.load(posix_file_system(),root,error,nullptr,nullptr,false,false,false,nullptr,nullptr,event,true,round));
    const auto& track=scene.track();
    need(track.backing_set==TrackStreamSet::permanent&&!track.route_records.empty());
    RaceRun run;
    need(run.set_event(event,error,round));
    // A failed preparation may be retried with the original, complete upload.
    TrackSlice bad;
    bad.assets=track.assets;bad.event_number=event;bad.race_index=round;bad.track_number=track.track_number;
    bad.sections=track.sections;bad.route_records=track.route_records;bad.input_bytes=track.input_bytes-1;
    need(!run.start(root,bad,error)&&error=="prepared track byte coverage differs");
    need(run.start(root,track,error));
    need(run.resident_count()+track.route_records.size()==track.sections);
    const auto& course=run.session().course();
    need(course.route.reverse==(event==59));
    const float point[]={1365.44F,-663.536F};
    TrackPathCoordinate at;
    update_track_path_coordinate(course.route.spline,course.track,at,point);
    const auto& t=at.tangent;
    for(float offset:{0.F,-.25F,.25F})for(unsigned k=0;k<16;++k) {
        need(run.simulate(race_input_frame({0,0,0},run.session().timing().step),error));
        auto& car=const_cast<VehicleState&>(run.session().car());
        car.position.x=point[0]-offset*t[1];car.position.y=point[1]+offset*t[0];
        car.velocity.x=car.velocity.y=0;
        need(run.commit(error));
        need(run.resident_count()<=kTrackStreamRequestLimit);
    }
    need(run.resident_count()==track.sections);
    auto& camera=const_cast<ChaseCameraView&>(run.session().camera());
    camera.eye={point[0],point[1],50};camera.forward={t[0],t[1],0};camera.up={0,0,1};
    camera.heading=track_angle(t[0],t[1]);camera.pitch=0;camera.fov=16384;
    RaceGpuFrame frame,reference;
    need(scene.frame(run.session(),frame,error)&&validate_recorded_commands(frame.commands,error));
    need(scene.frame(run.session(),reference,error,nullptr,true)&&validate_recorded_commands(reference.commands,error));
    need(frame.track_draws>0&&frame.track_draws==reference.track_draws&&frame.triangles==reference.triangles);
    bool drew_stadium_section=false;
    for(std::size_t i=0;i<frame.track_draws;++i) {
        const auto view=frame.commands.draw_view(i);
        if(view.instance<track.scene.instances.size()&&track.scene.instances[view.instance].section_number==704)
            drew_stadium_section=true;
        const auto& a=view.definition;const auto& b=reference.commands.owning_draws().at(i);
        need(a.mesh==b.mesh&&a.group==b.group&&a.index_count==b.index_count&&
            !std::memcmp(&view.placement,&b.placement,sizeof b.placement));
    }
    // Only the forward camera is looking into section 704.
    if(!course.route.reverse)need(drew_stadium_section);
    std::cout<<"PASS Stadium commit event="<<event<<" track draws="<<frame.track_draws<<'\n';
}
void verify_zone_backing_finish(const std::filesystem::path& root,RaceRun& run,RaceGpuScene& scene) {
    std::string error;
    const auto need=[&](bool okay){if(!okay)throw std::runtime_error("zone backing: "+error);};
    std::set<unsigned> tracks;
    for(unsigned event=0;event<=113;++event)for(unsigned round=0;round<kRaceEventRaceSlots;++round) {
        SupportedRaceSelection selected;if(supported_race_selection(event,round,selected))tracks.insert(unsigned(selected.slot.track));
    }
    unsigned zones_checked=0,loads_checked=0;
    for(auto track:tracks) {
        std::vector<unsigned char> bytes;const auto zones=load_track_zones(root/"Tracks"/track_bundle_file_name(static_cast<std::int16_t>(track)),bytes);
        const auto table=parse_track_stream_table(bytes.data(),bytes.size());
        need(zones.ok()&&table.ok());TrackStreamSelection backing;
        need(select_track_stream_sections(table,zones,track,TrackStreamSet::zones,backing,error));
        const std::set<std::size_t> prepared(backing.records.begin(),backing.records.end());
        TrackResidencyOptions options;options.budget_bytes=track_stream_pool_bytes(table);
        TrackResidencySession native;std::vector<TrackResidencyStep> startup;
        need(native.start(table,zones,track,track_residency_table_costs(table),options,startup,error));
        const auto covered=[&](const TrackResidencyStep& step) {
            need(step.requested<=kTrackStreamRequestLimit);
            for(auto index:step.loads){need(prepared.count(index)!=0);++loads_checked;}
        };
        for(const auto& step:startup)covered(step);
        std::set<int> visited;
        for(const auto& polygon:zones.polygons) {
            if(!polygon.vertex_count||!visited.insert(polygon.key).second)continue;
            TrackResidencySample sample;
            for(int k=0;k<polygon.vertex_count;++k)for(unsigned axis=0;axis<2;++axis)
                sample.position[axis]+=polygon.vertices[k][axis]/polygon.vertex_count;
            for(unsigned k=0;k<160;++k) {
                TrackResidencyStep step;need(native.advance(sample,step,error));covered(step);
                if(k>=8&&step.set_loaded)break;
            }
            ++zones_checked;
        }
    }
    need(tracks.size()>20&&zones_checked>1000&&loads_checked>1000);
    std::cout<<"BACKING_CORPUS tracks="<<tracks.size()<<" zone_samples="<<zones_checked<<" covered_loads="<<loads_checked<<'\n';

    // Reproduce the native zone707 request beyond the first sprint finish.
    // The old permanent-only guard refuses section724 at this location.
    need((scene.track().track_number==1102||scene.track().track_number==1003)&&scene.track().backing_set==TrackStreamSet::zones);
    bool has_geometry=false;for(const auto& instance:scene.track().scene.instances)
        has_geometry|=instance.section_number==724;
    need(has_geometry);
    for(unsigned k=0;k<20;++k) {
        need(run.simulate(race_input_frame({1,0,0},run.session().timing().step),error));
        auto& state=const_cast<VehicleState&>(run.session().car());
        state.position.x=2310;state.position.y=-440;state.velocity.x=0;state.velocity.y=-40;
        need(run.commit(error));
    }
    auto& camera=const_cast<ChaseCameraView&>(run.session().camera());
    camera.eye={2310,-430,67};camera.forward={0,-1,0};camera.up={0,0,1};
    camera.heading=0xc000;camera.pitch=0;camera.fov=16384;
    RaceGpuFrame frame;need(scene.frame(run.session(),frame,error));need(validate_recorded_commands(frame.commands,error));
    need(frame.track_draws>0);
    std::cout<<"BACKING_FINISH sections="<<scene.track().sections<<" payload="<<scene.track().streaming_bytes
        <<" cache="<<scene.cache_bytes()<<" resources="<<frame.commands.resource_table().resources.size()
        <<" live="<<run.resident_count()<<" drawn="<<frame.track_draws<<'\n';
    std::cout<<"PASS native adjacent-zone request has actual uploaded geometry; live256-record cap retained\n";
    if(scene.track().track_number==1102) {
        verify_stadium_commits(root,14,2);
        verify_stadium_commits(root,59,0);
    }
}
