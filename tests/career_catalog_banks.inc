// nfsu_career_tests <root> --catalog [other verified edition]
// Host-only check of the decoded career inputs. No frontend assets required.
static void verify_career_catalog(const std::filesystem::path& root, CareerCatalog& catalog,
                                  const std::filesystem::path& base,
                                  const std::filesystem::path& other) {
    const auto check=[](bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);};
    std::string error;
    const auto& events=catalog.events();
    const auto* opening=find_race_event(events,0);
    check(events.records.size()==116&&opening&&opening->races.size()==1&&
          opening->races[0].track==1003&&opening->races[0].laps==2&&opening->races[0].direction==0,
          "catalog opening route");
    const auto* intro=catalog.media(0);
    const auto* first=catalog.media(1);
    check(intro&&intro->before=="01_DAY"&&intro->after=="02_FAN"&&first&&
          first->reward==std::array<std::uint32_t,3>{{375,500,625}},"catalog movies and rewards");
    const auto* drift=catalog.media(3);
    check(drift&&drift->unlock_messages.size()==1&&
          drift->unlock_messages[0]=="Congratulations!\nYou have unlocked\x85\nDrift Track 1",
          "catalog track reward text");
    const auto& tuning=catalog.tuning();
    check(tuning.ready()&&tuning.parts().ok()&&tuning.price(9,1)==500&&
          tuning.performance_packages().size()==86&&tuning.style_rewards().size()==114,
          "catalog tuning tables");
    check(catalog.starters().size()==5&&catalog.starters().front().name=="GOLF"&&
          catalog.starters().front().cost==8000&&catalog.cars().size()==20,"catalog car selection");

    // The console event converter widens each driver name to twelve bytes.
    // Check the actual name, preset word and following slot at the consumer offsets.
    std::vector<unsigned char> front;
    std::vector<RaceTableIssue> issues;
    RaceChunkPayload presets;
    check(load_race_image(root/"FrontEnd/FrontB.lzc",front,issues)&&
          find_race_chunk(front.data(),front.size(),0x30220,presets,issues)&&
          (presets.end-presets.begin)%0x408==0,"catalog preset table");
    const auto word=[&](std::size_t at) {
        std::uint32_t value=0;
        for(unsigned i=0;i<4;++i)value|=std::uint32_t(front.at(at+i))<<(8*i);
        return value;
    };
    std::vector<std::uint32_t> hashes;
    for(auto at=presets.begin;at<presets.end;at+=0x408) {
        std::string name;
        for(unsigned i=0;i<32&&front.at(at+40+i);++i) {
            const auto c=front.at(at+40+i);
            name+=char(c>='a'&&c<='z'?c-32:c);
        }
        if(name.empty()) {
            check(at==presets.begin+3*0x408&&front.at(at+8)==0,"unexpected empty preset");
            continue;
        }
        check(name.size()<32,"catalog preset name");
        hashes.push_back(bin_hash(name));
    }
    unsigned rivals=0;
    for(const auto& event:events.records) {
        const auto count=word(event.offset+0x128);
        check(count<=3,"catalog opponent count");
        for(unsigned i=0;i<count;++i) {
            const auto at=event.offset+0xd4+i*28;
            const auto key=word(at+12);
            check(std::count(hashes.begin(),hashes.end(),key)==1,"catalog rival preset");
            if(!event.number) {
                constexpr const char* names[]={"BRIAN","BRETT","LOLA"};
                check(std::memcmp(front.data()+at,names[i],std::strlen(names[i])+1)==0,"catalog intro name");
            }
            ++rivals;
        }
    }
    check(rivals==313&&word(opening->offset+0x128)==3&&word(opening->offset+0xd0)==bin_hash("DDAY_INTEGRA"),"catalog roster");
    for(unsigned i=0;i<27;++i) {
        CareerMagazineRecipe recipe;
        std::uint32_t seed=0;
        const auto key=CareerMagazineCatalog::key(i);
        check(catalog.magazines().make(key,seed,recipe,error)&&recipe.key==key,"catalog magazine recipe");
    }

    CareerProfile profile;
    check(catalog.intro_won(profile,error)&&profile.bank==10000&&catalog.movie_finished(profile,error)&&
          catalog.buy(profile,0,error)&&profile.car=="GOLF"&&profile.bank==2000&&
          catalog.movie_finished(profile,error),"catalog starter purchase");
    CareerInfoMenu rankings;
    rankings.open(CareerInfoScreen::rankings);
    const auto roster=catalog.info_values(profile,rankings);
    check(roster.at("PlayerName_DATA_01")=="sparks"&&roster.at("PlayerName_DATA_10")=="eddie",
          "catalog ranking driver names");
    check(catalog.available(profile)==std::vector<unsigned>({1,2,3,4,5}),"catalog post-intro unlocks");
    profile.difficulty=1;
    const auto file=base/"profile";
    check(std::filesystem::create_directory(base),"fresh catalog scratch");
    for(unsigned event=1;event<=5;++event) {
        profile.selected_event=event;
        check(catalog.begin_event(profile,error),error);
        CareerRaceReport report;
        report.started=report.won=report.finished_normally=true;
        report.metres=250;
        report.style=37;
        check(publish_career_attempt(catalog,profile,RaceReturn::menu,1,{{1,2,3,4}},37,report,
            [&](const CareerProfile& next){check(save_career(file,catalog,next,error),error);},error),error);
        check(load_career(file,catalog,profile,error)&&profile.status[event]==kEventStatusWon&&
              profile.bank==2000+500*event&&profile.statistics.wins==event&&
              profile.statistics.metres==250*event,"catalog saved race progress");
    }
    const auto available=catalog.available(profile);
    check(std::find(available.begin(),available.end(),6U)!=available.end(),"catalog tournament unlock");
    CareerInfoMenu stats;
    stats.open(CareerInfoScreen::statistics);
    const auto values=catalog.info_values(profile,stats);
    check(values.at("StatsType_DATA_01")=="Total Circuit Starts:"&&
          values.at("Stats_DATA_01")=="2","catalog circuit statistics");
    for(const auto* suffix:{".0",".1"}) {
        auto slot=file;slot+=suffix;std::filesystem::remove(slot);
    }

    if(!other.empty()) {
        // Swap one whole, independently valid input at a time. A failed
        // reload must also preserve the previously published catalog.
        CareerCatalog peer;
        check(peer.load(other,error),error);
        const char* files[]={"FrontEnd/FrontB.lzc","Global/GLOBALB.BUN","Languages/English.bin"};
        for(const auto* name:files) {
            std::filesystem::create_directory((base/name).parent_path());
            std::filesystem::copy_file(root/name,base/name);
        }
        for(const auto* name:files) {
            std::filesystem::remove(base/name);
            check(!catalog.load(base,error),"catalog accepted a missing bank");
            std::filesystem::copy_file(other/name,base/name);
            check(!catalog.load(base,error)&&error.find("identity mismatch")!=std::string::npos,
                  "catalog accepted a mismatched bank");
            check(catalog.valid(profile,error)&&catalog.available(profile)==available,
                  "rejected catalog replaced current state");
            // MinGW can report file_exists for overwrite_existing on the same
            // volume. Restore only the peer copy inside this fresh fixture.
            check(std::filesystem::remove(base/name),"remove peer bank copy");
            std::filesystem::copy_file(root/name,base/name);
        }
        for(const auto* name:files) {
            std::filesystem::remove(base/name);
            std::filesystem::remove((base/name).parent_path());
        }
    }
    std::filesystem::remove(base);
    std::cout<<"PASS career catalog banks, rivals, magazines, progression and reload\n";
}
