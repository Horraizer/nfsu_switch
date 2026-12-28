// The same input and publication functions are called by the handheld loop.
static void verify_career_race_flow(const std::filesystem::path& root,const CareerCatalog& catalog,
                                    const std::filesystem::path& base) {
    const auto need=[](bool ok,const std::string& what){if(!ok)throw std::runtime_error(what);};
    std::string error;
    using Places=std::array<unsigned,4>;
    const Places first{{1,2,3,4}},second{{2,1,3,4}};
    const auto briefing=[&](unsigned event,unsigned round=0U) {
        CareerProfile p;p.page=CareerPage::map;p.car="CIVIC";p.bank=10000;p.difficulty=0;p.selected_event=event;
        for(unsigned i=0;i<event;++i)p.status[i]=kEventStatusWon;
        need(catalog.begin_event(p,error),error);
        if(p.movie_phase)need(catalog.movie_finished(p,error),error);
        for(unsigned i=0;i<round;++i)
            need(catalog.tournament_round_finished(p,i?Places{{1,3,2,4}}:first,error),error);
        return p;
    };
    const auto same=[](const CareerProfile& a,const CareerProfile& b) {
        return a.page==b.page&&a.selected_event==b.selected_event&&a.status==b.status&&
            a.bank==b.bank&&a.difficulty==b.difficulty&&a.style_points==b.style_points&&
            a.style_high_water==b.style_high_water&&a.pending_unique==b.pending_unique&&
            a.races_won==b.races_won&&a.races_lost==b.races_lost&&a.restarts==b.restarts&&
            a.statistics.starts==b.statistics.starts&&a.statistics.wins==b.statistics.wins&&
            a.statistics.losses==b.statistics.losses&&a.statistics.metres==b.statistics.metres&&
            a.magazine_pending==b.magazine_pending&&a.magazine_covers.size()==b.magazine_covers.size()&&
            a.tournament.event==b.tournament.event&&a.tournament.round==b.tournament.round&&
            a.tournament.places==b.tournament.places;
    };
    const auto reload=[&](const std::filesystem::path& file) {
        CareerProfile restored;need(load_career(file,catalog,restored,error),error);return restored;
    };
    const auto cleanup=[](const std::filesystem::path& file) {
        for(const char* suffix:{".0",".1"}){auto slot=file;slot+=suffix;std::filesystem::remove(slot);}
    };
    unsigned sequence=0;
    const auto attempt=[&](CareerProfile p,RaceReturn outcome,unsigned place,const Places& places) {
        CareerRaceReport report;report.started=true;report.won=place==1;report.finished_normally=place!=0;
        report.metres=250;report.style=37;report.magazine_records=1U<<9;
        CareerProfile result;
        for(unsigned previous:{1U,2U}) {
            auto file=base;file+="-flow-"+std::to_string(++sequence);
            auto live=p;
            for(unsigned i=0;i<previous;++i) {
                need(save_career(file,catalog,live,error),error);
                live=reload(file);
            }
            need(same(live,p),"cold load changed pre-race state");
            if(career_round(live)) {
                need(!cycle_career_difficulty(live,false)&&!cycle_career_difficulty(live,true)&&same(live,p),
                     "resumed tournament changed tier");
            }
            // Cut power before publishing, after publishing and during the
            // only write (truncate the target slot in this test's own pair).
            struct Interrupted {};
            unsigned writes=0;
            const auto publish=[&](bool interrupt) {
                return publish_career_attempt(catalog,live,outcome,place,places,37,report,
                    [&](const CareerProfile& next) {
                        if(interrupt)throw Interrupted{};
                        ++writes;
                        need(save_career(file,catalog,next,error),error);
                        live=next;
                    },error);
            };
            try {publish(true);need(false,"missing publication");}catch(const Interrupted&) {}
            need(!writes&&same(live,p)&&same(reload(file),p),"partial attempt before publication");
            need(publish(false),error);
            result=reload(file);
            need(writes==1&&same(result,live)&&result.statistics.starts==1&&result.statistics.metres==250&&
                 result.statistics.wins==unsigned(report.won)&&(result.magazine_pending&report.magazine_records),
                 "one attempt must publish one complete statistics and reward generation");
            auto slot=file;slot+=previous==1?".1":".0";
            std::filesystem::resize_file(slot,16);
            need(same(reload(file),p),"torn attempt lost coherent fallback");
            cleanup(file);
        }
        return result;
    };
    auto p=briefing(1);
    auto win=attempt(p,RaceReturn::menu,1,first);
    need(win.status[1]==kEventStatusWon&&win.bank==p.bank+catalog.media(1)->reward[0]&&
         win.style_points==37&&win.style_high_water==37&&win.races_won==1,"ordinary win");
    auto unique=attempt(briefing(7),RaceReturn::menu,1,first);
    need(unique.pending_unique==7&&unique.page==CareerPage::unique_reward,"unique win must resume at reward");
    auto opening=briefing(6);
    need(cycle_career_difficulty(opening,true)&&opening.difficulty==2&&
         cycle_career_difficulty(opening,false)&&opening.difficulty==0,"new tournament difficulty selectable");
    auto heat=attempt(opening,RaceReturn::menu,1,first);
    need(heat.page==CareerPage::briefing&&career_round(heat)==1&&heat.tournament.places[0]==first&&
         heat.bank==opening.bank&&heat.style_points==37,"first heat standings");
    // Countdown/system close and a short diagnostic have no terminal place.
    for(unsigned previous:{1U,2U}) {
        auto file=base;file+="-interrupt-"+std::to_string(previous);
        for(unsigned i=0;i<previous;++i)need(save_career(file,catalog,heat,error),error);
        auto live=reload(file);
        CareerRaceReport interrupted;interrupted.started=true;interrupted.metres=12;
        unsigned writes=0;
        need(publish_career_attempt(catalog,live,RaceReturn::menu,0,{},37,interrupted,
             [&](const CareerProfile& next){++writes;live=next;need(save_career(file,catalog,next,error),error);},error),error);
        need(!writes&&same(live,heat)&&same(reload(file),heat),"unconfirmed interruption abandoned tournament");
        cleanup(file);
    }
    auto final_heat=briefing(6,2);
    for(unsigned tier:{0U,2U}) {
        final_heat.difficulty=tier;
        const auto series=attempt(final_heat,RaceReturn::menu,2,second);
        need(series.status[6]==kEventStatusWon&&series.bank==final_heat.bank+catalog.media(6)->reward[tier]&&
             series.difficulty==tier&&!series.tournament.event,"original purse after aggregate win");
    }
    const auto retry=attempt(final_heat,RaceReturn::restart,0,{});
    need(retry.restarts==1&&retry.tournament.places==final_heat.tournament.places&&career_round(retry)==2&&
         !retry.races_lost&&!retry.style_points&&retry.bank==final_heat.bank,"retry keeps earned standings");
    const auto restart=attempt(final_heat,RaceReturn::restart_tournament,0,{});
    auto adjustable=restart;
    need(restart.restarts==1&&restart.tournament.event==6&&!career_round(restart)&&
         restart.tournament.places==CareerTournament{}.places&&cycle_career_difficulty(adjustable,true)&&adjustable.difficulty==1,
         "restart clears all heats and unlocks difficulty");
    auto exit=attempt(final_heat,RaceReturn::quit_tournament,0,{});
    need(!exit.tournament.event&&exit.races_lost==1&&exit.page==CareerPage::map,"quit counts one loss");
    auto pause_leave=attempt(final_heat,RaceReturn::abandon,0,{});
    need(same(pause_leave,exit),"confirmed pause leave must count one loss");
    // Emulate a late error after the menu committed an action, including a
    // pause choice accepted just before the closing animation was cut off.
    for(auto action:{RaceReturn::restart,RaceReturn::restart_tournament,RaceReturn::quit_tournament,
                     RaceReturn::abandon,RaceReturn::menu,RaceReturn::intro_won}) {
        std::exception_ptr pending;
        const unsigned place=action==RaceReturn::menu?1U:0U;
        need(!defer_career_failure(action,place,"",&pending)&&!pending,"healthy return invented a failure");
        need(defer_career_failure(action,place,"late close",&pending)&&pending,"lost confirmed action");
        if(action==RaceReturn::intro_won) {
            CareerProfile intro;
            need(catalog.intro_won(intro,error),error);
            auto file=base;file+="-intro";
            need(save_career(file,catalog,intro,error),error);
            const auto resumed=reload(file);
            need(resumed.page==CareerPage::intro_short&&resumed.status[0]==kEventStatusWon&&
                 resumed.bank==catalog.media(0)->reward[intro.difficulty],"lost timed UG0 win");
            cleanup(file);
        }else {
            const auto saved=attempt(final_heat,action,place,place?first:Places{});
            if(place)need(saved.status[6]==kEventStatusWon,"lost normal finish on late close");
            else need(same(saved,action==RaceReturn::restart?retry:
                           action==RaceReturn::restart_tournament?restart:exit),"lost late action");
        }
        try {std::rethrow_exception(pending);}
        catch(const std::runtime_error& e){need(std::string(e.what())=="late close","wrong late failure");}
    }
    std::exception_ptr pending;
    need(!defer_career_failure(RaceReturn::menu,0,"early close",&pending)&&!pending,
         "nonterminal error must not authorize a save");
    unsigned refused_writes=0;
    need(!publish_career_attempt(catalog,final_heat,RaceReturn::menu,1,{},37,{},
         [&](const CareerProfile&){++refused_writes;},error)&&!refused_writes,"invalid result cannot save stats");

    auto drag=briefing(9,1);drag.status[7]=5;
    auto file=base;file+="-resume";
    need(save_career(file,catalog,drag,error),error);
    auto resumed=reload(file);
    const auto events=catalog.available(resumed);
    need(std::find(events.begin(),events.end(),7U)!=events.end(),"optional earlier event is selectable");
    using Action=CareerTournamentLeave::Action;
    CareerTournamentLeave leave;
    need(leave.input(resumed,true,false)==Action::ask&&leave.input(resumed,false,false)==Action::waiting&&
         leave.input(resumed,true,false)==Action::cancel&&same(resumed,drag)&&same(reload(file),drag),
         "cancel must preserve every heat");
    resumed.page=CareerPage::map;
    need(save_career(file,catalog,resumed,error),error);
    resumed=reload(file);resume_career_tournament(resumed);
    need(same(resumed,drag),"old map save must resume before cursor input");
    need(leave.input(resumed,true,false)==Action::ask&&leave.input(resumed,false,true)==Action::abandon,
         "confirmed abandonment");
    need(catalog.abandon_event(resumed,error)&&save_career(file,catalog,resumed,error),error);
    resumed=reload(file);
    need(resumed.page==CareerPage::map&&!resumed.tournament.event&&resumed.races_lost==1&&
         leave.input(resumed,false,true)==Action::ordinary,"abandon exactly once");
    cleanup(file);
    std::cout<<"PASS cold resume, abandonment, coherent attempt in both save slot orders\n";

    FrontendArt art;need(art.load(root,error,false)&&art.load_career_pages(root,catalog,error),error);
    for(unsigned event:{69U,38U}) {
        std::vector<unsigned char> previous;
        for(unsigned round=0;round<3;++round) {
            auto profile=briefing(event,round);
            need(career_map_key(profile)==CareerMapKey{event,round},"round-specific cache key");
            need(art.prepare_career_map(root,profile,error),error);
            SupportedRace launch;
            need(load_supported_race(root/"FrontEnd/FrontB.lzc",root/"Global/GLOBALB.BUN",
                                     event,launch,error,career_round(profile)),error);
            const auto& slot=find_race_event(catalog.events(),event)->races.at(round);
            need(slot.track==launch.slot.track&&slot.laps==launch.slot.laps&&slot.direction==launch.slot.direction,
                 "briefing must match launch");
            if(event==69&&round==2)need(slot.track==1002&&slot.laps==4,"event 69 final course");
            auto map=profile;map.page=CareerPage::map;
            std::vector<unsigned char> pixels(640*480*4,0);
            art.draw_career({pixels.data(),640,480,640*4},catalog,map,0);
            need(!previous.empty()?pixels!=previous:true,"selected map did not change with course");
            previous=std::move(pixels);
            FrontendUiFrame ui;
            art.record_career(1280,720,catalog,profile,0,"",ui);
            need(!ui.vertices.empty()&&ui.additive.size()<=kFrontendUiMaxQuads,"round briefing UI");
            if(round) {
                art.record_career(1280,720,catalog,profile,0,CareerTournamentLeave::prompt,ui);
                need(!ui.vertices.empty()&&ui.additive.size()<=kFrontendUiMaxQuads,"leave confirmation UI");
            }
        }
    }
    std::cout<<"PASS round-specific map, briefing and launch for events 69 and 38\n";

    // Event 7 uses 43F317's backdated finish stamp. Leave the current
    // clock past the deadline on near-edge wins to catch wrong clock use.
    VehicleTrackCourse trial_course;
    need(build_vehicle_proving_ground(trial_course,error),error);
    trial_course.route.point_to_point=true;trial_course.route.laps=1;
    for(int spare:{12000,40,1,0,-1,-40}) {
        constexpr int limit=460000;
        RaceSession trial(trial_course);
        need(trial.set_time_trial(limit,error)&&trial.prepare_style(root,error,7)&&trial.start(error),error);
        auto& timing=const_cast<RaceTimingState&>(trial.timing());
        timing.stage=RaceStage::racing;timing.go_valid=timing.race_start_valid=true;
        timing.go_ticks=timing.race_start_ticks=4000;
        auto& racer=timing.racers[0];
        const auto line=std::size_t(trial.course().route.finish);
        racer.highest_lap=trial.course().route.laps;
        racer.crossing_valid[line]=true;
        racer.crossing_ticks[line]=timing.race_start_ticks+limit-spare;
        timing.now_ticks=racer.crossing_ticks[line]+60;
        need(trial.advance({},error),error);
        need(trial.player_position()==1&&trial.player_won()==(spare>0)&&racer.finish_ticks==limit-spare,
             "solo place and strict timed outcome");
        const auto& score=trial.style();
        need(!score.rule(16).enabled&&!score.rule(18).enabled&&score.rule(19).enabled&&score.rule(27).enabled,
             "time trial uses point-to-point style rules");
        const float bonus=spare>0?float(spare)/80.F:0.F;
        need(score.item(13).total==0&&std::abs(score.item(27).total-bonus)<.0001F,
             "only positive spare time earns TIME BONUS at 50 points per second");
        need(score.item(19).total==500&&score.total()==500+int(bonus),
             "clean race remains independent and the bank truncates fractional bonuses");
    }
    std::cout<<"PASS event 7 solo finish style before, at and after the time limit\n";

    for(unsigned camera:{0U,6U}) {
        const auto rollout=[&](unsigned art_frame) {
            OfflineRaceFinish finish;
            RaceTimingState timing;timing.racers.resize(4);
            timing.outcome=RaceOutcome::finished;timing.racers[0].finish_valid=true;
            timing.racers[0].status=RacerStatus::normal_completion;
            auto places=first;
            for(unsigned frame=0;frame<600;++frame) {
                if(finish.driving(timing)) {
                    ++timing.step;
                    // A rival would overtake just after the longest hold.
                    if(timing.step==410)std::swap(places[1],places[2]);
                }
                finish.observe(timing,camera,1./60);
                if(finish.over()&&frame>=art_frame)break;
            }
            need(finish.over()&&timing.step>race_finish_driver_delay(camera)&&timing.step<410,
                 "finish hold must advance then stop the world");
            CareerTournament standings;standings.event=6;standings.places[0]=places;standings.round=1;
            return std::make_pair(timing.step,standings.totals());
        };
        need(rollout(0)==rollout(500),"late artwork changed series points or simulation time");
    }
    std::cout<<"PASS ordinary and extended finish holds independent of loading readiness\n";
}
