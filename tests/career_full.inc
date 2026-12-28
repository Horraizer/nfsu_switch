{
unsigned active_event=30;
const auto check=[&](bool ok,const std::string& name){if(!ok)throw std::runtime_error("full event "+std::to_string(active_event)+": "+name+"; "+error);};
std::vector<unsigned char> retail;
check(load_race_event_table(std::filesystem::path(argv[1])/"FrontEnd/FrontB.lzc",retail).ok(),"full campaign original reward bytes");
const auto read32=[](const unsigned char* p){return unsigned(p[0])|(unsigned(p[1])<<8)|(unsigned(p[2])<<16)|(unsigned(p[3])<<24);};
// Continue the real saved career after event30; no fabricated prerequisite wins.
for(unsigned event=31;event<=kCareerLastEvent;++event) {
    active_event=event;
    const auto* record=find_race_event(catalog.events(),event);
    if(!record)continue; // Original numbering has no event85.
    retire_presentation(block);block.selected_event=event;
    const auto open=catalog.available(block);
    check(std::find(open.begin(),open.end(),event)!=open.end(),"full campaign prerequisites: "+std::to_string(event));
    check(catalog.begin_event(block,error),error.c_str());
    const auto* media=catalog.media(event);const auto bank=block.bank;
    check(media,"full campaign media");
    const auto check_movie=[&](const std::string& stem) {
        if(!stem.empty())check(std::filesystem::is_regular_file(std::filesystem::path(argv[1])/"Movies"/(stem+".mad")),"authored movie exists: "+stem);
    };
    check_movie(media->before);check_movie(media->after);
    if(!media->before.empty()) {
        check(catalog.pending_movie(block,true)==media->before+".mad","authored late intro request");
        check(catalog.pending_movie(block).empty()==(event!=7&&event!=15&&event!=92),"native movie ordering around difficulty selection");
        check(catalog.movie_finished(block,error),error.c_str());
    }
    check(block_art.load_career_event(argv[1],event,error),error.c_str());
    FrontendUiFrame ui;block_art.record_career(1280,720,catalog,block,0,"",ui);
    check(!ui.vertices.empty()&&ui.additive.size()<=kFrontendUiMaxQuads,"late briefing submits bounded original route");
    const auto complete=[&](CareerProfile& state,unsigned place) {
        if(const auto* tournament=supported_tournament_row(event)) {
            for(unsigned round=0;round<tournament->count;++round) {
                SupportedRace selected;
                check(load_supported_race(std::filesystem::path(argv[1])/"FrontEnd/FrontB.lzc",std::filesystem::path(argv[1])/"Global/GLOBALB.BUN",event,selected,error,round),error.c_str());
                check(catalog.tournament_round_finished(state,place==1?std::array<unsigned,4>{{1,2,3,4}}:std::array<unsigned,4>{{4,1,2,3}},error),error.c_str());
                if(round+1<tournament->count) {
                    check(state.bank==bank&&state.status[event]==0&&state.tournament.round==round+1,"late round cannot pay the tournament prize early");
                    auto mid=std::filesystem::path(base.string()+"-full-round-"+std::to_string(difficulty)+"-"+std::to_string(event));
                    check(save_career(mid,catalog,state,error),error.c_str());CareerProfile resumed_round;
                    check(load_career(mid,catalog,resumed_round,error)&&resumed_round.tournament.places==state.tournament.places,"late tournament round resumes exact standings");
                    state=std::move(resumed_round);
                    for(unsigned slot=0;slot<2;++slot){auto f=mid;f+="."+std::to_string(slot);std::filesystem::remove(f);}
                }
            }
        } else {
            SupportedRace selected;
            check(load_supported_race(std::filesystem::path(argv[1])/"FrontEnd/FrontB.lzc",std::filesystem::path(argv[1])/"Global/GLOBALB.BUN",event,selected,error),error.c_str());
            check(catalog.event_finished(state,event,place,error),error.c_str());
        }
    };
    auto lost=block;complete(lost,4);
    check(lost.bank==bank&&!lost.pending_unique&&!lost.movie_phase,"late loss cannot grant rewards or victory movie");
    check(lost.status[event]==((record->kind==2||record->kind==3)?5:0),"late optional challenge loss follows original availability rule");
    complete(block,1);
    check(block.bank==bank+media->reward[difficulty]&&block.status[event]==kEventStatusWon,"late reward paid once at selected difficulty");
    if(!media->after.empty())check(block.movie_phase==2&&block.movie_event==event,"late victory retains authored extro through reward UI");
    if(!media->unique_categories.empty()) {
        CareerGarage choices;choices.reset_unique(catalog,block);
        check(!choices.entries().empty(),"late unique award has compatible actual parts");
        for(const auto& entry:choices.entries()) {
            auto claim=block;
            check(catalog.award_unique(claim,entry.value,entry.part,error),error.c_str());
            check(!claim.pending_unique&&catalog.valid(claim,error),"each late unique option produces valid ownership");
        }
    }
    auto saved=std::filesystem::path(base.string()+"-full-event-"+std::to_string(difficulty));
    check(save_career(saved,catalog,block,error),error.c_str());CareerProfile loaded;
    check(load_career(saved,catalog,loaded,error)&&loaded.bank==block.bank&&loaded.status==block.status&&loaded.movie_phase==block.movie_phase&&loaded.pending_unique==block.pending_unique,"late result, movie and unique reward survive reload");
    block=std::move(loaded);
    for(unsigned slot=0;slot<2;++slot){auto f=saved;f+="."+std::to_string(slot);std::filesystem::remove(f);}
}
retire_presentation(block);
check(block.status[111]==kEventStatusWon&&block.status[112]==kEventStatusWon&&block.status[113]==kEventStatusWon,"all three final challenges completed");
check(catalog.available(block).empty(),"final win cannot expose debug or completed events");
check(catalog.media(111)->before=="14_MUT"&&catalog.media(111)->after=="16_RES"&&catalog.media(112)->before=="08_EDD"&&catalog.media(112)->after=="17_MET"&&catalog.media(113)->after=="19_FIN","authored finale sequence retained");
for(unsigned category=0;category<25;++category)for(unsigned level=1;level<=4;++level) {
    bool earned=false;
    for(const auto& e:catalog.events().records)if(e.number<=kCareerLastEvent&&block.status[e.number]==kEventStatusWon) {
        const auto* raw=retail.data()+e.offset;
        for(unsigned i=0;i<read32(raw+0x74);++i)
            if(read32(raw+0x38+i*12)==0&&read32(raw+0x3c+i*12)==category&&read32(raw+0x40+i*12)==level)earned=true;
    }
    if(earned)check(catalog.tuning().category_available(category,level,block.status),"every earned final category is unlocked");
}
if(difficulty==2) {
    const auto folder=std::filesystem::path(base.string()+"-ng-plus");
    CareerProfiles profiles(folder);
    CareerProfileEntry original,plus;CareerProfile started,resumed;
    check(profiles.create("Champ",catalog,original,error),"create source profile");
    block.page=CareerPage::menu;
    check(save_career(original.base,catalog,block,error),"save completed original");
    auto unfinished=block;unfinished.status[kCareerLastEvent]=0;
    {
        FrontendUiFrame normal,finished;
        block_art.record_career(1280,720,catalog,block,0,"",normal);
        block_art.record_career(1280,720,catalog,block,0,catalog.completion_message(),finished);
        check(finished.vertices.size()>normal.vertices.size()+100&&
              catalog.completion_message().find("completed Underground")!=std::string::npos,
              "final Underground menu presents the original completion dialog");
        check(!catalog.ng_m3_available(block),"loaner cannot replace the completed source ride");
    }
    check(!profiles.create_new_game_plus("NG+ Champ",catalog,unfinished,plus,started,error),"final victory required");
    check(!profiles.create_new_game_plus("Champ",catalog,block,plus,started,error),"existing names protected");
    check(profiles.create_new_game_plus("NG+ Champ",catalog,block,plus,started,error),"create separate NG+");
    std::vector<CareerProfileEntry> entries;unsigned selected=0;
    check(profiles.list(entries,selected,error)&&entries.size()==2&&entries[selected].id==plus.id&&
          plus.base!=original.base,"separate active slot after restart");
    check(load_career(plus.base,catalog,resumed,error)&&resumed.selected_event==1&&resumed.page==CareerPage::map&&
          resumed.status[0]==kEventStatusWon&&std::count(resumed.status.begin(),resumed.status.end(),kEventStatusWon)==1&&
          !resumed.can_start_new_game_plus(),"new race map and finale gate survive reload");
    check(resumed.car==block.car&&resumed.bank==block.bank&&resumed.difficulty==block.difficulty&&
          resumed.ride.performance==block.ride.performance&&resumed.ride.unique==block.ride.unique&&
          resumed.ride.installed==block.ride.installed&&resumed.ride.owned==block.ride.owned&&
          resumed.ride.turbo_brand==block.ride.turbo_brand&&resumed.performance_sponsors==block.performance_sponsors&&
          resumed.style_high_water==block.style_high_water&&resumed.style_points==block.style_points,"owned build, cash and style survive reload");
    for(const auto& car:catalog.cars())
        check(catalog.car_available(resumed,car.name)==catalog.car_available(block,car.name),"trade-in unlock retained");
    for(unsigned category=0;category<25;++category)for(unsigned level=1;level<=4;++level)
        check(catalog.tuning().category_available(category,level,resumed.unlock_status())==
              catalog.tuning().category_available(category,level,block.status),"earned tuning retained");
    // PC 4C7790: largest compatible wheel per family, restricted vinyl
    // selection and no non-hatchback spoilers on the three hatchbacks.
    const auto& parts=catalog.tuning().parts();
    const auto diameter=[&](const CarPartRecord& part) {
        for(int i=0;i<part.attribute_count;++i) {
            const auto& a=parts.attributes.at(part.attribute_index+unsigned(i));
            if(a.key==0xeb0101e2U)return a.value&255U;
        }
        return 0U;
    };
    for(const auto& car:catalog.cars()) {
        CareerProfile sample;sample.car=car.name;
        std::map<unsigned,unsigned> maximum;
        for(const auto& part:parts.records)if(part.slot==17&&part.upgrade_level==4&&
            catalog.tuning().wheel_fits(car.name,part,false)) {
            auto& size=maximum[catalog.tuning().ownership_key(part)];
            size=std::max(size,diameter(part));
        }
        const auto wheels=catalog.unique_choices(sample,47);
        check(wheels.size()==5&&wheels.size()==maximum.size(),"one wheel per matching family");
        for(const auto& choice:wheels) {
            const auto& rim=*choice.part;
            const auto key=catalog.tuning().ownership_key(rim);
            check(catalog.tuning().wheel_fits(car.name,rim,false)&&maximum.at(key)==diameter(rim),
                  "selected maximum diameter with correct outer tire");
            maximum.erase(key);
        }
        sample.carried_unlocks=block.status;
        sample.ride.owned[3][0]=catalog.tuning().ownership_key(*wheels.front().part);
        check(catalog.unique_choices(sample,47).size()==4,"NG+ drops the whole owned rim family");
        const auto vinyls=catalog.unique_choices(sample,68);
        check(vinyls.size()==std::size(kNativeUniqueVinyl),"only original Samantha vinyls");
        for(const auto& row:kNativeUniqueVinyl)
            check(std::any_of(vinyls.begin(),vinyls.end(),[&](const auto& choice){
                return choice.part->part_name_hash==row[0];}),"native 4C7750 vinyl is selectable");
        const bool hatch=car.name=="GOLF"||car.name=="FOCUS"||car.name=="PEUGOT";
        const auto wings=catalog.unique_choices(sample,77);
        check(wings.size()==(hatch?2U:3U),"compatible spoiler count");
        for(const auto& wing:wings)check(!hatch||wing.part->hash_0c!=bin_hash("NOHATCHBACK"),"hatch compatibility");
    }
    std::cout<<"PASS unique parts by car, original size, family, vinyl and spoiler filters\n";
    // Replay each challenge at its actual prerequisite boundary with the
    // carried build. Re-create the boundary after every new choice.
    for(unsigned event:{7U,15U,26U,47U,68U,77U,97U,111U}) {
        active_event=event;
        auto replay=resumed;
        for(unsigned i=1;i<event;++i)replay.status[i]=block.status[i];
        replay.selected_event=event;
        check(catalog.begin_event(replay,error),"NG+ challenge opens");
        const bool tj=catalog.media(event)->unique_categories.front()>=16;
        unsigned count=0;
        for(;;) {
            auto round=replay;
            const auto options=catalog.unique_choices(round,event);
            const auto preview=catalog.finish_rewards(round,true);
            check(!catalog.finish_rewards(round,false).unique,"loss has no new choice");
            check(preview.unique==!options.empty()&&(!preview.unique||preview.collect),"NG+ collect prompt matches remaining choices");
            check(catalog.event_finished(round,event,1,error),"NG+ challenge can finish");
            if(options.empty()) {
                check(!round.pending_unique&&round.page!=CareerPage::unique_reward,"exhausted reward skips empty menu");
                break;
            }
            CareerGarage garage;garage.reset_unique(catalog,round);
            check(round.pending_unique==event&&garage.entries().size()==options.size(),"NG+ garage matches choices");
            const auto picked=garage.entries().front();
            if(!tj)check(!catalog.owns(replay,picked.value,catalog.tuning().ownership_key(*options.front().part)),
                         "NG+ visual choice excludes previous ownership");
            retire_presentation(round);
            check(catalog.valid(round,error)&&catalog.unique_choices(round,event).size()<options.size(),"award consumes a new choice");
            for(unsigned i=0;i<round.ride.unique.size();++i)
                check(!replay.ride.unique[i]||round.ride.unique[i],"older performance rewards retained");
            if(!count) {
                const auto slot=folder/("replay-"+std::to_string(event));
                CareerProfile restored;
                check(save_career(slot,catalog,round,error)&&load_career(slot,catalog,restored,error)&&
                      restored.ride.unique==round.ride.unique&&restored.ride.owned==round.ride.owned,"additional choices survive reload");
            }
            replay.ride=round.ride;
            ++count;
        }
        if(tj)check(count==2,"two additional TJ options after an original win");
        else if(event!=111)check(count>0,"Samantha has more than one visual option");
        std::cout<<"NG+ challenge "<<event<<" extra choices="<<count<<'\n';
    }
    active_event=113;
    check(catalog.begin_event(resumed,error)&&resumed.selected_event==1,"first event accepts inherited car");
    const auto cash=resumed.bank;
    check(catalog.event_finished(resumed,1,1,error)&&resumed.bank==cash+catalog.media(1)->reward[difficulty]&&
          save_career(plus.base,catalog,resumed,error),"first event pays original purse to new save");
    CareerProfile source;
    check(load_career(original.base,catalog,source,error)&&source.status==block.status&&source.bank==block.bank&&
          !source.carried_unlocks&&source.can_start_new_game_plus(),"completed original stays playable");
    auto pick_slot=plus;
    if(catalog.ng_m3_available(started)) {
        auto loan=started;loan.page=CareerPage::garage;
        CareerGarage ng_garage;ng_garage.reset(catalog,loan);bool ng_purchase=false;
        for(unsigned i=0;i<ng_garage.entries().size()&&ng_garage.entries().at(ng_garage.selected()).value!=2;++i)
            ng_garage.move(1);
        check(ng_garage.accept(catalog,loan,ng_purchase,error)&&ng_garage.page()==GaragePage::trade_in&&
              ng_garage.preview(loan).driving_m3()&&!loan.ng_m3,"NG+ BMW trade preview is independent");
        check(ng_garage.entries().at(ng_garage.selected()).icon==bin_hash("CARSELECT_MANUFACTURER_BMW"),
              "trade list shows the BMW badge");
        for(unsigned i=0;i<4;++i)check(ng_garage.accept(catalog,loan,ng_purchase,error),"BMW trade confirmation");
        const bool bodies=catalog.can_customize_m3(loan);
        check(ng_purchase&&ng_garage.entries().size()==(bodies?2:1)&&ng_garage.entries().back().value==2,
              "BMW only offers trade and available cosmetics");
        if(bodies) {
            const auto ok=[&]{check(ng_garage.accept(catalog,loan,ng_purchase,error),"BMW garage input");};
            check(save_career(plus.base,catalog,loan,error),"write legacy BMW save before first edit");
            ok();
            check(ng_garage.page()==GaragePage::body&&ng_garage.entries().size()==4,"four BMW slots");
            for(unsigned index=0;index<4;++index) {
                if(index)ng_garage.move(1);
                ok();
                const auto before=loan.m3_body;
                const unsigned size=index==3?21:2;
                check(ng_garage.page()==GaragePage::parts&&ng_garage.entries().size()==size,"BMW choices");
                ng_garage.move(-int(size));
                std::string bank;
                for(unsigned i=0;i<size;++i) {
                    const auto preview=ng_garage.preview(loan);
                    check(preview.ride.installed==started.ride.installed&&preview.bank==started.bank&&
                          preview.ride.performance==started.ride.performance,"preview leaves owned car alone");
                    if(index==3) {
                        check(preview.m3_body==(7U|((i?60U+i:0U)<<3)),"stable Underground spoiler preview");
                        const auto& name=ng_garage.entries()[i].name;
                        check(i?name=="UG Style "+std::string(i<10?"0":"")+std::to_string(i):name=="Stock",
                              "BMW only offers factory and Underground spoilers");
                        const auto sig=ng_garage.preview_signature(loan);
                        check((sig!=bank)==(i%12==0),"spoiler bank switch");bank=sig;
                    }
                    if(i+1<size)ng_garage.move(1);
                }
                ok();ng_garage.back(catalog,loan);
                check(!ng_purchase&&loan.m3_body==before,"cancel BMW install");
                ok();ok();
                check(ng_purchase&&ng_garage.entries()[ng_garage.selected()].installed,"BMW install");
                ng_garage.back(catalog,loan);
            }
            check(loan.m3_body==(7|(80<<3)),"all BMW slots retained");
        }
        if(loan.magazine_covers.size()>1)loan.magazine_covers.back().ng_m3=true;
        check(loan.driving_m3()&&save_career(plus.base,catalog,loan,error),"save optional NG+ ride");
        CareerProfile loaded;
        check(load_career(plus.base,catalog,loaded,error)&&loaded.driving_m3()&&
            loaded.m3_body==loan.m3_body&&loaded.car==started.car&&loaded.bank==started.bank&&loaded.ride.installed==started.ride.installed,
            "NG+ loan leaves the owned ride and money intact");
        loaded.page=CareerPage::garage;
        if(loan.magazine_covers.size()>1)check(!loaded.magazine_covers.front().ng_m3&&loaded.magazine_covers.back().ng_m3,
            "historical covers store their own vehicle identity");
        const auto parked=loaded.car;
        check(catalog.trade(loaded,parked,error)&&!loaded.ng_m3&&loaded.ride.installed==started.ride.installed&&
              loaded.bank==started.bank,"parked car returns with original tuning and cash");
        if(bodies) {
            check(save_career(plus.base,catalog,loaded,error)&&load_career(plus.base,catalog,loaded,error)&&
                  !loaded.driving_m3()&&loaded.m3_body==loan.m3_body,"parked BMW keeps cosmetics on disk");
            loaded.page=CareerPage::garage;
            check(catalog.trade(loaded,kM3Preset,error)&&loaded.m3_body==loan.m3_body,"BMW body after return");
            for(unsigned wing=1;wing<=60;++wing)for(unsigned bits=0;bits<8;++bits) {
                const auto old=M3Body(bits|(wing<<3));
                check(migrate_m3_body(old)==bits&&!valid_m3_body(old),"retire MW wing without losing body parts");
            }
            check(migrate_m3_body(kM3Auto)==kM3Auto,"unchanged automatic body");
            loaded.m3_body=M3Body(81<<3);
            check(!catalog.valid(loaded,error),"reject unknown BMW wing");
        }
    }else {
        auto invalid=started;invalid.ng_m3=true;
        check(!catalog.valid(invalid,error),"NG+ cannot select an absent pack");
    }
    check(!profiles.create_new_game_plus("NG+ Champ",catalog,source,pick_slot,started,error)&&
          profiles.list(entries,selected,error)&&entries[selected].id==plus.id,"retry cannot overwrite NG+");
    auto complete_plus=block;complete_plus.carried_unlocks=block.status;
    complete_plus.ng_m3=catalog.ng_m3_available(complete_plus);
    for(const auto* name:{"NG++ Champ","NG+++ Champ"}) {
        CareerProfileEntry chained;CareerProfile restarted,readback;
        check(profiles.create_new_game_plus(name,catalog,complete_plus,chained,restarted,error)&&
              load_career(chained.base,catalog,readback,error)&&!readback.can_start_new_game_plus()&&
              readback.status[kCareerLastEvent]!=kEventStatusWon&&readback.selected_event==1&&
              readback.ng_m3==complete_plus.ng_m3&&readback.car==complete_plus.car&&
              readback.bank==complete_plus.bank&&readback.unlock_status()==complete_plus.unlock_status(),
              "repeat NG+ carries the ride and requires another final win");
        complete_plus=readback;complete_plus.status=block.status;complete_plus.page=CareerPage::menu;
    }
    std::filesystem::remove_all(folder);
}
std::cout<<"PASS full campaign through event113 difficulty="<<difficulty<<" with saved rounds, all unique choices, media and unlocks\n";
}
