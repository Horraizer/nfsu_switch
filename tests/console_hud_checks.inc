// Optional, read-only checks for the original PC tree or one complete
// builder output. They require neither a second edition nor a renderer.
void check_cues(const std::filesystem::path& root,const nfsu::RaceHudAtlas& atlas,bool drag) {
    using namespace nfsu;
    std::string error;
    VehicleTrackCourse course;
    const auto track=drag ? "Tracks/TRACKB1201.lzc" : "Tracks/TRACKB1003.lzc";
    if(!load_vehicle_track_course(root/track,drag?1:2,0,0,0,course,error)) {
        check(false,error.c_str()); return;
    }
    RaceSession session(course);
    if((drag && !session.set_drag(true,error)) || !session.start(error)) {
        check(false,error.c_str()); return;
    }
    RaceRivalPlans solo;
    solo.drag_steering=true;
    std::array<unsigned,5> seen{};
    Sha256 digest;
    for(unsigned tick=0;tick<=360;++tick) {
        const int value=race_countdown_value(session.timing_config(),session.timing());
        RaceHudFrame frame;
        build_race_hud_frame(session,atlas,1280,720,frame,false,0,true);
        if(value<0 || value>4 || frame.quads!=(value==4?3:value?1:0)) {
            check(false,"unexpected countdown quads"); return;
        }
        ++seen[value];
        digest.update(&value,sizeof(value));
        digest.update(frame.vertices.data(),frame.quads*4*sizeof(TrackVertex));
        if(tick==360)break;
        solo.step=session.timing().step;
        if(!(drag ? session.advance_planned({},solo,error)
                  : session.advance(race_input_frame({1,0,0},tick),error))) {
            check(false,error.c_str()); return;
        }
    }
    for(unsigned n:seen)check(n>0,"missed countdown cue");
    std::printf("%s cues %s\n",drag?"drag":"circuit",sha256_hex(digest.finish()).c_str());
}

int check_edition(const std::filesystem::path& root,const std::string& name) {
    using namespace nfsu;
    // All 25 map top levels in the order below, expanded into the atlas.
    struct Source { const char* name; RaceHudEdition edition; const char* maps; };
    constexpr Source sources[]={
        {"pc",RaceHudEdition::pc,"95B8A6AAA270FABA8E6C61AA4F11C4D43AC59239CAAC5F5D4F559D32C05B81DA"},
        {"ps2",RaceHudEdition::ps2,"5B0A6ACA122FFCC8943882B0251AE5C126C0ED649E60E1285039A71B8E6D1686"},
        {"gamecube",RaceHudEdition::gamecube,"D7E204D0B4A494BEC5768C62D61441C8AE0F9BF2A6D98A196BDB609FD6C11BBD"},
        {"xbox",RaceHudEdition::xbox,"860FD42A522F4F1CAE47CC93A86F26F3B2567BC02DFB4E1861032782F626BD12"}
    };
    const auto source=std::find_if(std::begin(sources),std::end(sources),
                                   [&](const Source& s){return name==s.name;});
    if(source==std::end(sources))return 2;
    const auto edition=source->edition;
    const bool console=edition!=RaceHudEdition::pc;
    std::string error;
    if(console) {
        std::ifstream stream(root/"Global/INGAMEB.BUN",std::ios::binary);
        std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(stream),{}};
        if(bytes.empty())return 1;
        bytes.back()^=1;
        std::vector<DriftHudAnimation> animations;
        check(!load_drift_hud_animations(bytes,animations,error) &&
              error=="console HUD bank identity mismatch" && animations.empty(),"changed drift pack rejected");
        error.clear();
        check(!load_drag_hud_animations(bytes,animations,error) &&
              error=="console HUD bank identity mismatch" && animations.empty(),"changed drag pack rejected");
        error.clear();
    }
    Sha256 maps;
    for(unsigned track:{1001U,1002U,1003U,1004U,1005U,1006U,1007U,1008U,
                        1102U,1103U,1104U,1105U,1106U,1107U,1108U,1109U,1201U,
                        1301U,1302U,1303U,1304U,1305U,1306U,1307U,1308U}) {
        const bool drift=track>=1301;
        RaceHudAtlas atlas;
        if(!load_race_hud_atlas(root,atlas,error,true,true,drift,track,track==1008)) {
            std::fprintf(stderr,"race HUD track %u: %s\n",track,error.c_str()); return 1;
        }
        const auto& m=atlas.map;
        const bool small=edition==RaceHudEdition::gamecube && (track==1102 || track==1103);
        check(m.valid && m.track==track && m.width==(small?128U:256U) && m.height==m.width &&
              m.edition==edition && atlas.edition==edition,"map and HUD edition");
        if(small)check(m.payload_bytes==16384 && m.info_offset==840 && m.alpha_test==2 &&
                       m.alpha_blend==1,"reduced map metadata for geometry");
        check(atlas.countdown_ready && atlas.lap_ready && atlas.boost_ready,"complete race layers");
        check(atlas.countdown.position==std::array<float,2>{0,-40} &&
              atlas.countdown.color==std::array<unsigned char,4>{194,146,0,200},"countdown placement");
        if(drift)check(atlas.drift_ready && atlas.drift_animations.size()==17 &&
                       atlas.drift_comment.width==.75F,"authored drift animations and comment");
        const auto pixel=[&](unsigned x,unsigned y){
            return atlas.rgba.data()+((y+1)*kRaceHudAtlasWidth+513+x)*4;
        };
        bool valid=true;
        for(unsigned i=0;i<256;++i) {
            const auto row=pixel(0,i);
            maps.update(row,256*4);
            if(std::memcmp(row-4,pixel(255,i),4) || std::memcmp(pixel(256,i),row,4) ||
               std::memcmp(pixel(i,0)-4*kRaceHudAtlasWidth,pixel(i,255),4) ||
               std::memcmp(pixel(i,256),pixel(i,0),4))valid=false;
            if(small)for(unsigned j=0;j<256;++j)
                if(std::memcmp(pixel(j,i),pixel(j&~1U,i&~1U),4))valid=false;
        }
        check(valid,"map wrap and integer expansion");
        if(track==1003)check_cues(root,atlas,false);
    }
    check(sha256_hex(maps.finish())==source->maps,"edition-specific map texels");

    RaceHudAtlas drag;
    const auto& handling=stock_240sx_handling();
    if(!load_race_hud_atlas(root,drag,error)) {
        check(false,error.c_str()); return 1;
    }
    drag.edition=console?RaceHudEdition::pc:RaceHudEdition::ps2;
    check(!load_race_drag_hud(root,"240SX",handling,drag,error) &&
          error=="drag and base HUD editions differ" && drag.drag_objects.empty(),"mixed drag rejected");
    drag.edition=edition; error.clear();
    for(unsigned band=0;band<8;++band) {
        auto tune=handling;
        tune.max_rpm=7000.F+1000.F*float(band/2);
        tune.redline_rpm=(band<2 ? 6000.F : 5500.F)+500.F*float(band);
        auto single=drag;
        if(!load_race_drag_hud(root,"240SX",tune,single,error)) {
            std::fprintf(stderr,"drag band %u: %s\n",band,error.c_str()); return 1;
        }
        bool lines=false,red=false;
        for(const auto& o:single.drag_objects) {
            const auto& t=o.texture;
            if(o.name=="3rdPersonTach")lines=t[2]==256 && t[3]==512;
            if(o.name=="Redline")red=t[2]==64 && t[3]==128;
        }
        check(lines && red,"drag tachometer and redline extents");
    }
    std::string second="CIVIC";
    if(!load_race_drag_hud(root,"240SX",handling,drag,error,&second,&handling)) {
        check(false,error.c_str()); return 1;
    }
    check(drag.drag_animations.size()==8 && drag.lap_ready && drag.lap_fonts[1]['G'].width,
          "drag font and animations");
    for(const auto* dial:{&drag.drag_objects,&drag.second_drag_objects}) {
        check(!dial->empty() && std::count_if(dial->begin(),dial->end(),[](const auto& object) {
            return object.name=="321_Go";
        })==(console?0:1),"drag uses only original objects");
    }
    check_cues(root,drag,true);
    std::printf("%s race HUD: %s\n",name.c_str(),failures?"FAIL":"PASS");
    return failures?1:0;
}
