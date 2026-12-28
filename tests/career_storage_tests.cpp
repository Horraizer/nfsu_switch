#include "nfsu/career_progress.h"
#include "nfsu/career_session.h"
#include "nfsu/frontend.h"
#include "nfsu/race_preferences_file.h"
#include "nfsu/sha256.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
namespace fs=std::filesystem;
using namespace nfsu;
std::string error;
#define CHECK(condition) do {if(!(condition))throw std::runtime_error( \
    std::to_string(__LINE__)+" " #condition " "+error);}while(false)

std::string bytes(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in),{}};
}
void fixture(const fs::path& path,const std::string& content) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out<<content;out.close();CHECK(out.good());
}
template<class Test> void unavailable(const fs::path& path,Test test) {
    const auto original=bytes(path);
#ifdef _WIN32
    // Deny reads while allowing writes. Stat still reports a regular file.
    const auto lock=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE);
    CHECK(!std::ifstream(path,std::ios::binary));
    test();
    CHECK(CloseHandle(lock));
#else
    auto hidden=path;hidden+=".hidden";
    fs::rename(path,hidden);CHECK(fs::create_directory(path));
    test();
    CHECK(fs::remove(path));fs::rename(hidden,path);
#endif
    CHECK(bytes(path)==original);
}
void slots(const fs::path& dir,const CareerCatalog& catalog) {
    for(unsigned newest:{0U,1U}) {
        auto base=dir/("save"+std::to_string(newest));
        CareerProfile profile,other;
        CareerSaveSession current,stale;
        CHECK(!current.load(base,catalog,profile,error)&&!current.save(base,catalog,profile,error));
        CHECK(save_career(base,catalog,profile,error)&&current.load(base,catalog,profile,error));
        if(!newest)CHECK(current.save(base,catalog,profile,error));
        CHECK(stale.load(base,catalog,other,error));
        profile.difficulty=2;
        CHECK(current.save(base,catalog,profile,error));
        auto latest=base,previous=base;
        latest+=newest?".1":".0";previous+=newest?".0":".1";
        const auto good=bytes(latest),fallback=bytes(previous);
        for(const auto& locked:{latest,previous})unavailable(locked,[&]{
            CareerProfile probe;CareerSaveSession failed;
            CHECK(!failed.load(base,catalog,probe,error));
            CHECK(!load_career(base,catalog,probe,error));
            CHECK(!current.save(base,catalog,profile,error));
            CHECK(!save_career(base,catalog,profile,error));
        });
        CHECK(!stale.save(base,catalog,other,error));
        CHECK(!current.save(dir/"wrong",catalog,other,error));
        CHECK(bytes(latest)==good&&bytes(previous)==fallback);
        CHECK(load_career(base,catalog,other,error)&&other.difficulty==2);
        fixture(latest,"torn");
        CHECK(!current.save(base,catalog,profile,error));
        CHECK(current.load(base,catalog,profile,error)&&profile.difficulty==1);
        CHECK(current.save(base,catalog,profile,error)&&bytes(previous)==fallback);
    }
    // A restored or replaced directory can have the same generation.
    const auto base=dir/"swapped";
    CareerProfile fresh;
    CareerSaveSession session;
    CHECK(save_career(base,catalog,fresh,error)&&session.load(base,catalog,fresh,error));
    fs::rename(dir/"swapped.0",dir/"replaced");
    auto replacement=fresh;replacement.difficulty=2;
    CHECK(save_career(base,catalog,replacement,error));
    CHECK(!session.save(base,catalog,fresh,error));
    CHECK(load_career(base,catalog,fresh,error)&&fresh.difficulty==2);
}
CareerProfile completed(const CareerCatalog& catalog) {
    CareerProfile p;
    CHECK(catalog.intro_won(p,error)&&catalog.movie_finished(p,error)&&
          catalog.buy(p,0,error)&&catalog.movie_finished(p,error));
    CHECK(career_progress(catalog,p)=="Progress: 0 / 112");
    for(const auto& event:catalog.events().records)if(event.number<kCareerLastEvent)
        p.status[event.number]=kEventStatusWon;
    CHECK(career_progress(catalog,p)=="Progress: 111 / 112");
    p.status[7]=5;
    CHECK(career_progress(catalog,p)=="Progress: 110 / 112");
    p.status[7]=p.status[kCareerLastEvent]=kEventStatusWon;
    p.page=CareerPage::menu;
    CHECK(catalog.valid(p,error));
    return p;
}
void profiles(const fs::path& dir,const CareerCatalog& catalog,const CareerProfile& source) {
    for(bool plus:{false,true}) {
        const auto root=dir/(plus?"plus":"normal");
        CareerProfiles list(root);CareerProfileEntry row,old;
        CareerProfile profile;
        if(plus)CHECK(list.create("Old",catalog,old,error));
        const auto block=root/(plus?"active-profile.1":"active-profile.0");
        CHECK(fs::create_directories(block));
        const auto create=[&]{
            return plus?list.create_new_game_plus("New",catalog,source,row,profile,error):
                        list.create("New",catalog,row,error);
        };
        CHECK(!create()&&row.id);
        const auto id=row.id;
        std::vector<CareerProfileEntry> entries;
        unsigned selected=0;
        CHECK(list.list(entries,selected,error)&&entries.size()==(plus?2U:1U));
        CHECK(!plus||entries[selected].id==old.id);
        CHECK(!list.select(id,error));
        fs::rename(block,root/"fault");
        CareerSaveSession session;
        CHECK(session.load(row.base,catalog,profile,error)&&list.select(id,error));
        CHECK(profile.carried_unlocks.has_value()==plus);
        unavailable(block,[&]{CHECK(!list.select(plus?old.id:id,error));});
        CHECK(career_progress(catalog,profile)=="Progress: 0 / 112");
        CHECK(!create()&&!row.id);
        CHECK(list.list(entries,selected,error)&&entries.size()==(plus?2U:1U)&&entries[selected].id==id);
        CHECK(!profile.frontend_hints);
        profile.frontend_hints=career_hint_bit(67);
        CHECK(session.save(entries[selected].base,catalog,profile,error));
        CHECK(session.load(entries[selected].base,catalog,profile,error)&&profile.frontend_hints==career_hint_bit(67));
        if(plus)CHECK(session.load(old.base,catalog,profile,error)&&!profile.frontend_hints);
    }
}
void interrupted_creation(const fs::path& dir,const CareerCatalog& catalog,const CareerProfile& source) {
    for(bool plus:{false,true}) {
        const auto root=dir/(plus?"torn-plus":"torn-first");
        CareerProfileEntry old,row;
        CareerProfile started;
        if(plus) {
            CHECK(CareerProfiles(root).create("Old",catalog,old,error));
            CHECK(save_career(old.base,catalog,source,error));
        }
        const auto create=[&](CareerProfiles& profiles) {
            return plus?profiles.create_new_game_plus("Retry",catalog,source,row,started,error):
                        profiles.create("Retry",catalog,row,error);
        };
        CareerProfiles interrupted(root,[](const fs::path& base,const CareerCatalog&,const CareerProfile&,std::string& message) {
            auto first=base;first+=".0";
            fixture(first,"NFSU_CAREER 14\n1 ");
            message="interrupted first save";
            return false;
        });
        CHECK(!create(interrupted)&&!row.id&&error=="interrupted first save");
        CareerProfiles reopened(root);
        std::vector<CareerProfileEntry> entries;
        unsigned selected=0;bool incomplete=false;
        CHECK(reopened.list(entries,selected,error,&incomplete)&&!incomplete&&entries.size()==(plus?1U:0U));
        CHECK(!plus||entries[selected].id==old.id);
        CHECK(create(reopened)&&row.id);
        CHECK(reopened.list(entries,selected,error,&incomplete)&&!incomplete&&entries.size()==(plus?2U:1U));
        CHECK(entries[selected].id==row.id&&entries[selected].name=="Retry");
        CareerProfile loaded;
        CHECK(CareerSaveSession{}.load(row.base,catalog,loaded,error)&&loaded.carried_unlocks.has_value()==plus);
        if(plus)CHECK(CareerSaveSession{}.load(old.base,catalog,loaded,error)&&loaded.can_start_new_game_plus());
    }
}
void unreadable_name(const fs::path& dir,const CareerCatalog& catalog) {
    CareerProfiles profiles(dir/"names");
    CareerProfileEntry a,b,created;
    CHECK(profiles.create("First",catalog,a,error)&&profiles.create("Second",catalog,b,error));
    CHECK(profiles.select(a.id,error));
    std::vector<CareerProfileEntry> entries;
    unsigned selected=0;
    bool incomplete=false;
    unavailable(b.base.parent_path()/"name",[&]{
        CHECK(profiles.list(entries,selected,error,&incomplete)&&incomplete&&entries.size()==1&&entries[selected].id==a.id);
        CHECK(profiles.select(a.id,error)&&!profiles.select(b.id,error));
        CHECK(!profiles.create("Second",catalog,created,error)&&!created.id);
        CHECK(!profiles.create("Third",catalog,created,error)&&!created.id);
    });
    CHECK(profiles.list(entries,selected,error,&incomplete)&&!incomplete&&entries.size()==2&&entries[selected].id==a.id);
    CHECK(profiles.select(b.id,error)&&profiles.create("Third",catalog,created,error));
}
void damaged_name(const fs::path& dir,const CareerCatalog& catalog,const CareerProfile& source) {
    for(unsigned index:{0U,1U}) {
        const auto root=dir/("metadata"+std::to_string(index));
        CareerProfiles profiles(root);
        CareerProfileEntry a,b,created;
        CHECK(profiles.create("First",catalog,a,error)&&profiles.create("Second",catalog,b,error));
        const auto folder=b.base.parent_path(),name=folder/"name";
        const auto saved_name=bytes(name);
        const auto slot=folder/("career."+std::to_string(index));
        if(index)fs::rename(folder/"career.0",slot);
        const auto saved_slot=bytes(slot);
        std::vector<CareerProfileEntry> entries;
        unsigned selected=0;bool incomplete=false;
        const auto damaged=[&] {
            CHECK(profiles.list(entries,selected,error,&incomplete)&&entries.size()==1&&entries[selected].id==a.id);
            CHECK(profiles.select(a.id,error)&&!profiles.select(b.id,error));
            CareerProfile probe;
            CHECK(CareerSaveSession{}.load(a.base,catalog,probe,error));
            CHECK(!profiles.create("SECOND",catalog,created,error)&&!created.id);
            CHECK(incomplete&&!profiles.create_new_game_plus("New",catalog,source,created,probe,error)&&!created.id);
            CHECK(bytes(slot)==saved_slot&&!fs::exists(folder.parent_path()/"p00000003"));
        };
        fs::rename(name,folder/"held-name");
        damaged();
        CHECK(!fs::exists(name));
        fs::rename(folder/"held-name",name);
        fixture(name,"Second\nSHA256 invalid\n");
        damaged();
        CHECK(bytes(name)=="Second\nSHA256 invalid\n");
        const std::string invalid="Bad \n";
        fixture(name,invalid+"SHA256 "+sha256_hex(sha256(invalid.data(),invalid.size()))+"\n");
        damaged();
        fixture(name,saved_name);
        // A directory left before any slot was created owns no profile.
        CHECK(fs::create_directory(folder.parent_path()/"p00000003"));
        CHECK(profiles.list(entries,selected,error,&incomplete)&&!incomplete&&entries.size()==2);
        CHECK(profiles.select(b.id,error)&&!profiles.create("SECOND",catalog,created,error));
        CHECK(profiles.create("Third",catalog,created,error)&&created.id==4&&bytes(slot)==saved_slot);
    }
}
void album(const fs::path& dir,const CareerCatalog& catalog,CareerProfile p) {
    p.carried_unlocks=p.status;
    for(unsigned index:{8U,1U}) {
        CareerMagazine cover;cover.index=index;cover.car=p.car;cover.seen=true;
        p.magazine_covers.push_back(cover);
    }
    for(unsigned version:{16U,17U}) {
        const auto base=dir/("album"+std::to_string(version));
        CHECK(save_career(base,catalog,p,error));
        auto first=base;first+=".0";
        auto body=bytes(first);
        body.resize(body.find("SHA256 "));
        body.replace(0,14,"NFSU_CAREER "+std::to_string(version));
        body+="NG_PLUS_M3 1 1\n";
        if(version==17)body+="M3_BODY 647 7 65535\n";
        fixture(first,body+"SHA256 "+sha256_hex(sha256(body.data(),body.size()))+"\n");
        CareerSaveSession session;CareerProfile next;
        CHECK(session.load(base,catalog,next,error));
        CHECK(next.ng_m3==catalog.ng_m3_available(next));
        std::swap(next.magazine_covers[0],next.magazine_covers[1]);
        for(int i=0;i<2;++i) {
            CHECK(session.save(base,catalog,next,error));
            CHECK(session.load(base,catalog,next,error));
        }
        for(auto suffix:{".0",".1"}) {
            auto path=base;path+=suffix;
            const auto data=bytes(path);
            CHECK(data.find("NG_PLUS_M3 1 2\n")!=std::string::npos);
            if(version==17)CHECK(data.find("M3_BODY 647 65535 7\n")!=std::string::npos);
        }
        // Carry a real decoded album into a new, empty destination. The
        // optional model need not be mounted to preserve its stored identity.
        CareerProfiles profiles(dir/("chain"+std::to_string(version)));
        CareerProfileEntry child;CareerProfile started;
        CHECK(profiles.create_new_game_plus("Again",catalog,next,child,started,error));
        auto path=child.base;path+=".0";
        const auto data=bytes(path);
        CHECK(data.find("NG_PLUS_M3 1 2\n")!=std::string::npos);
        if(version==17)CHECK(data.find("M3_BODY 647 65535 7\n")!=std::string::npos);
        CHECK(load_career(child.base,catalog,started,error)&&started.selected_event==1);
        CHECK(started.ng_m3==catalog.ng_m3_available(started)&&!started.magazine_covers[0].ng_m3);
        CHECK(started.magazine_covers[1].ng_m3==started.ng_m3);
        if(catalog.ng_m3_available(next)) {
            next.ng_m3=false;
            CHECK(session.save(base,catalog,next,error)&&session.load(base,catalog,next,error));
            CHECK(!next.ng_m3&&next.magazine_covers[1].ng_m3);
        }else {
            CHECK(!started.driving_m3()&&started.parked_m3_car==started.car);
            const auto original=started.car;
            started.page=CareerPage::garage;started.customization_seen=true;started.bank=100000;
            CHECK(catalog.trade(started,catalog.starters().at(1).name,error));
            CHECK(catalog.trade(started,original,error));
            CHECK(save_career(child.base,catalog,started,error));
            auto traded=child.base;traded+=".1";
            CHECK(bytes(traded).find("NG_PLUS_M3 0 2\n")!=std::string::npos);
        }
    }
}
int fail_at=0;
void interrupt(const fs::path& src,const fs::path& dest) {
    if(--fail_at==0)throw std::runtime_error("interrupted rename");
    fs::rename(src,dest);
}
void presentation(const fs::path& dir) {
    {
        const auto path=dir/"new-settings";
        RacePreferencesFile prefs(path);
        auto shown=prefs.load(true);
        shown.road_reflections=false;
        for(unsigned row:{0U,1U,3U,4U,5U,6U}) {
            shown.adjust(row,false,false);
            CHECK(prefs.save_option(row,shown));
            const auto saved=RacePreferencesFile(path).load(false);
            CHECK(saved.road_reflections && saved.motion_blur==shown.motion_blur &&
                  saved.low_car_reflections==shown.low_car_reflections && saved.metric_speed==shown.metric_speed &&
                  saved.race_height==shown.race_height && saved.diagnostic_logs==shown.diagnostic_logs &&
                  saved.manual_transmission==shown.manual_transmission);
        }
    }
    for(unsigned road:{0U,1U}) {
        const auto path=dir/("live"+std::to_string(road));
        const std::string prefix="5 0 1 "+std::to_string(road)+" 1 0 1 ";
        fixture(path,prefix+"2 1 1\n");
        RacePreferencesFile prefs(path);
        auto transient=prefs.load(true);
        CHECK(transient.road_reflections==bool(road));
        transient.road_reflections=!transient.road_reflections;
        transient.camera_pov=1;
        CHECK(prefs.save_camera(transient.camera_pov)&&bytes(path)==prefix+"1 1 1\n");
        transient.adjust(3,false,false);
        CHECK(prefs.save_option(3,transient));
        auto saved=RacePreferencesFile(path).load(true);
        CHECK(saved.road_reflections==bool(road)&&!saved.metric_speed&&saved.camera_pov==1);
        CHECK(transient.road_reflections!=bool(road));
        // Change the effective road setting twice, then save a camera update.
        transient.adjust(2,false,false);
        CHECK(prefs.save_option(2,transient)&&RacePreferencesFile(path).load(true).road_reflections==bool(road));
        transient.adjust(2,false,false);
        CHECK(prefs.save_option(2,transient)&&prefs.save_camera(2));
        saved=RacePreferencesFile(path).load(true);
        CHECK(saved.road_reflections!=bool(road)&&!saved.metric_speed&&saved.camera_pov==2);
        fixture(path,prefix+"0 1 1\n");
        CHECK(!prefs.save_option(3,transient)&&bytes(path)==prefix+"0 1 1\n");
        CHECK(!prefs.save_camera(2)&&bytes(path)==prefix+"0 1 1\n");
    }
    for(int i=0;i<3;++i) {
        const auto path=dir/("options"+std::to_string(i));
        auto backup=path;backup+=".bak";
        const std::string good="5 0 1 1 1 0 1 2 1 1\n";
        fixture(path,i?good:"broken");fixture(backup,good);
        RacePreferencesFile prefs(path);auto options=prefs.load(false);
        CHECK(options.metric_speed&&options.manual_transmission&&options.camera_pov==2);
        options.metric_speed=false;
        fail_at=i?i:1;
        CHECK(!prefs.save(options,interrupt));
        CHECK(RacePreferencesFile(path).load(false).metric_speed);
        CHECK(prefs.save(options)&&bytes(backup)==good);
        CHECK(!RacePreferencesFile(path).load(true).metric_speed);
        RacePreferencesFile failed(path);
        unavailable(path,[&]{CHECK(failed.load(false).metric_speed);CHECK(!prefs.save(options));});
        CHECK(!failed.save(options));
        fixture(path,good);
        CHECK(!prefs.save(options));
    }
}
void statistics(const fs::path& dir,const fs::path& root,const CareerCatalog& catalog,CareerProfile p) {
    const auto base=dir/"statistics";
    p.statistics.metres=7600;
    CHECK(save_career(base,catalog,p,error)&&load_career(base,catalog,p,error));
    // The selected-profile reads in Statistics and Quick Race must fail
    // when the slots disappear, even though first-time creation permits it.
    fs::rename(dir/"statistics.0",dir/"statistics.hidden");
    CHECK(!CareerSaveSession{}.load(base,catalog,p,error)&&!error.empty());
    fs::rename(dir/"statistics.hidden",dir/"statistics.0");
    CHECK(CareerSaveSession{}.load(base,catalog,p,error)&&p.statistics.metres==7600);
    CareerInfoMenu stats;stats.open(CareerInfoScreen::statistics);
    for(unsigned i=0;i<4;++i)stats.move(1);
    CHECK(catalog.info_values(p,stats,true).at("Stats_DATA_05")=="7.60");
    CHECK(catalog.info_values(p,stats,false).at("Stats_DATA_05")=="4.72");
    FrontendArt art;CHECK(art.load(root,error,false)&&art.load_career_pages(root,catalog,error));
    CHECK(art.load_profile_pages(root,error));
    FrontendUiFrame create,blocked,hint;
    const char* controls="Y: Retry   B: Back   +: Exit";
    art.record_profiles(1280,720,{},0,"",create);
    art.record_profiles(1280,720,{},0,"",blocked,controls);
    art.record_profiles(1280,720,{},0,"A/B needs a profile. Create one in normal mode.",hint,controls);
    CHECK(!blocked.vertices.empty()&&create.vertices.size()!=blocked.vertices.size());
    CHECK(hint.vertices.size()>blocked.vertices.size());
    FrontendUiFrame us,metric;
    art.record_career_info(1280,720,catalog,p,stats,us,false);
    art.record_career_info(1280,720,catalog,p,stats,metric,true);
    CHECK(!us.vertices.empty()&&!metric.vertices.empty());
    CHECK(us.vertices.size()!=metric.vertices.size()||
          std::memcmp(us.vertices.data(),metric.vertices.data(),us.vertices.size()*sizeof(TrackVertex)));
    std::vector<unsigned char> a(1280*720*4),b(a);
    art.draw_career_info({a.data(),1280,720,1280*4},catalog,p,stats,false);
    art.draw_career_info({b.data(),1280,720,1280*4},catalog,p,stats,true);
    CHECK(a!=b);
}
}
int main(int argc,char** argv)try {
    CHECK(argc==2);
    const auto dir=fs::path("storage46-"+std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    CareerCatalog catalog;CHECK(catalog.load(argv[1],error));
    slots(dir,catalog);
    const auto source=completed(catalog);
    interrupted_creation(dir,catalog,source);
    profiles(dir,catalog,source);unreadable_name(dir,catalog);
    damaged_name(dir,catalog,source);album(dir,catalog,source);
    presentation(dir);statistics(dir,argv[1],catalog,source);
    fs::remove_all(dir);
    std::cout<<"PASS career storage, activation, BMW album, options, progress and statistics\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
