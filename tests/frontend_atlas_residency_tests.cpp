#include "nfsu/frontend.h"
#include "nfsu/career_magazine_menu.h"
#include "nfsu/career_ride.h"
#include "nfsu/frontend_scene.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace nfsu;
void check(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
namespace {
void verify(const std::filesystem::path& root,const std::filesystem::path& output,
            const std::filesystem::path& temporary,bool skip_photo) {
        std::string error;
        CareerCatalog catalog;check(catalog.load(root,error),error);
        CareerProfile p;check(catalog.intro_won(p,error)&&catalog.movie_finished(p,error),error);
        const auto civic=std::find_if(catalog.starters().begin(),catalog.starters().end(),[](const auto& c){return c.name=="CIVIC";});
        check(civic!=catalog.starters().end(),"starter exists");
        check(catalog.buy(p,std::size_t(civic-catalog.starters().begin()),error)&&catalog.movie_finished(p,error),error);
        for(unsigned event=1;event<63;++event)p.status[event]=kEventStatusWon;
        p.bank=1000000;p.style_high_water=100000;p.difficulty=2;p.page=CareerPage::menu;
        check(catalog.enter_customization(p,error),error);
        if(p.page==CareerPage::customize_movie)check(catalog.movie_finished(p,error),error);
        check(catalog.trade(p,"RSX",error),error);
        for(unsigned field=0;field<9;++field)for(unsigned level=1;level<=3;++level) {
            if(!catalog.tuning().category_available(unsigned(CareerTuningCatalog::performance_category(field)),level,p.status))break;
            check(catalog.buy_performance(p,field,level,error),error);
        }
        p.page=CareerPage::map;p.selected_event=63;
        const auto* event=find_race_event(catalog.events(),63);
        check(event&&event->type==1&&event->races[0].track==1201&&event->races[0].direction==1,
            "Straight Up must be the reverse1201 drag, not internal64 drift");
        std::cout<<"CONTEXT car="<<p.car<<" event=63 type="<<event->type<<" track="<<event->races[0].track
                 <<" difficulty="<<p.difficulty<<" packages=";for(auto v:p.ride.performance)std::cout<<v;std::cout<<'\n';
        std::vector<unsigned char> globals;std::vector<RaceTableIssue> issues;
        check(load_race_image(root/"Global/GLOBALB.BUN",globals,issues),"read-only globals");
        FrontendArt art;
        FrontendGpuScene visible;
        check(visible.load_owned_ride(root,1280,720,globals,catalog,p,error,{}),error);
        visible.focus_part(0);visible.road_target(0);check(visible.frame(0,0,error),error);
        check(validate_recorded_commands(visible.commands(),error),error);
        const auto capture=[&](const char* name) {
            if(output.empty())return;
            std::vector<unsigned char> pixels;check(visible.render_reference(pixels,error),error);
            art.draw_career({pixels.data(),1280,720,1280*4},catalog,p,0,"");
            const auto path=output/((skip_photo?std::string("skip-"):std::string("photo-"))+name+".ppm");
            std::ofstream file(path,std::ios::binary);file<<"P6\n1280 720\n255\n";
            for(std::size_t i=0;i<pixels.size();i+=4)file.write(reinterpret_cast<const char*>(pixels.data()+i),3);
            check(bool(file),"fresh same-session UI/body capture written");
        };
        const auto stage=[&](const std::string& name,auto action) {
            error.clear();const bool ok=action();const auto& atlas=art.atlas();
            std::cout<<"ATLAS_STAGE "<<name<<" ok="<<ok<<" width="<<atlas.width<<" height="<<atlas.height
                     <<" bytes="<<atlas.rgba.size()<<" error="<<error<<std::endl;
            check(ok,name+": "+error);
            check(atlas.height<=4096&&atlas.rgba.size()==std::size_t(atlas.width)*atlas.height*4,
                "resident atlas retains its existing extent and payload bounds");
        };
        stage("startup",[&]{return art.load_startup(root,error,true);});
        art.release_startup_splash();stage("splash-released",[]{return true;});
        stage("post-race-packages",[&]{return art.load_post_race(root,error);});
        FrontendMenu main;
        bool completed=false;
        FrontendUiAtlas baseline;
        const auto save=temporary/(skip_photo?"skip-profile":"photo-profile");
        for(unsigned cycle=0;cycle<8;++cycle) {
            stage("career-entry-"+std::to_string(cycle),[&]{return art.load_career_pages(root,catalog,error);});
            if(!cycle)baseline=art.atlas();
            else check(art.atlas().width==baseline.width&&art.atlas().height==baseline.height&&art.atlas().rgba==baseline.rgba,
                "reentry atlas must equal the fresh career atlas, not retain unused pages or require a larger cap");
            p.page=CareerPage::map;
            stage("map-"+std::to_string(p.selected_event),[&]{return art.prepare_career_map(root,p,error);});
            FrontendUiFrame ui;art.record_career(1280,720,catalog,p,0,"",ui);check(!ui.vertices.empty(),"map UI submitted");
            if(!completed) {
                check(catalog.begin_event(p,error),error);
                while(!catalog.pending_movie(p,true).empty())check(catalog.movie_finished(p,error),error);
                capture("straight-up-briefing");
                FrontendArt results;check(art.prepare_post_race(results,error,true),error);
                check(results.atlas().rgba.size()<=8*1024*1024,"results atlas stays independent from career maps");
                PostRaceMenu menu(true,true,0,4,0);PostRaceValues values;
                results.record_post_race(1280,720,menu,values,ui);check(!ui.vertices.empty(),"post-race UI submitted");
                check(apply_career_race_result(catalog,p,1,{{1,2,3,4}},2000,error),error);completed=true;
                check(p.status[63]==kEventStatusWon&&p.selected_event==64&&
                    std::count(p.status.begin(),p.status.end(),kEventStatusWon)==64,
                    "actual finish commits drag63 and advances progress64 without racing drift64");
                std::cout<<"RESULT page="<<unsigned(p.page)<<" selected="<<p.selected_event<<" pending="<<p.magazine_pending
                         <<" covers="<<p.magazine_covers.size()<<" movie="<<catalog.pending_movie(p)<<" progress="
                         <<std::count(p.status.begin(),p.status.end(),kEventStatusWon)<<std::endl;
                const auto* next=find_race_event(catalog.events(),p.selected_event);
                check(next&&!next->races.empty(),"next event has map metadata");
                std::cout<<"NEXT_MAP event="<<p.selected_event<<" type="<<next->type<<" track="<<next->races[0].track<<" race_not_launched=1\n";
            }
            while(!catalog.pending_movie(p).empty())check(catalog.movie_finished(p,error),error);
            if(career_magazine_page(p.page)) {
                CareerMagazineMenu menu;menu.reset(p);
                if(menu.notice())check(menu.accept(catalog,p,error),error);
                if(skip_photo){check(menu.back(catalog,p,error),error);}
                else {
                check(menu.accept(catalog,p,error)&&menu.viewing(),error);
                CareerMagazineRecipe recipe;CareerRideSetup selected;
                check(menu.prepare_photo(globals,catalog,p,recipe,selected,error),error);
                stage("magazine-photo",[&]{return art.load_magazine(root,recipe,error);});
                art.record_magazine(1280,720,recipe,p.car,ui);check(!ui.vertices.empty(),"magazine UI submitted");
                check(menu.back(catalog,p,error)&&menu.back(catalog,p,error),error);
                }
            }
            check(p.page!=CareerPage::unique_reward,"event63 unexpectedly has a unique reward");
            catalog.select_available_event(p);p.page=CareerPage::map;
            stage("return-map-"+std::to_string(p.selected_event),[&]{return art.prepare_career_map(root,p,error);});
            art.record_career(1280,720,catalog,p,0,"",ui);check(!ui.vertices.empty(),"returned career UI submitted");
            if(!cycle)capture("after-finish-map-progress");
            p.page=CareerPage::menu;art.record_career(1280,720,catalog,p,0,"",ui);
            if(!cycle)capture("after-finish-menu");
            if(cycle==7)capture("eighth-entry-menu");
            if(!skip_photo) {
                // Album -> photo -> back -> mode exit does not visit the map.
                // Reentry must retire the cover as well as late map planes.
                check(catalog.enter_magazine_album(p,error),error);CareerMagazineMenu album;album.reset(p);
                unsigned cover=0;while(cover<album.count()&&!album.earned(cover))++cover;
                check(cover<album.count(),"earned album cover exists");
                while(album.selected()/2<cover/2)check(album.move_vertical(1),"navigate actual album rows");
                if(album.selected()!=cover)check(album.move(1),"navigate actual album column");
                check(album.accept(catalog,p,error),error);check(album.viewing(),"earned cover enters actual album photo");
                CareerMagazineRecipe recipe;CareerRideSetup selected;
                check(album.prepare_photo(globals,catalog,p,recipe,selected,error),error);
                stage("album-photo",[&]{return art.load_magazine(root,recipe,error);});
                art.record_magazine(1280,720,recipe,p.car,ui);check(!ui.vertices.empty(),"actual album photo submitted");
                check(album.back(catalog,p,error)&&album.back(catalog,p,error)&&p.page==CareerPage::menu,error);
            }
            check(save_career(save,catalog,p,error),error);CareerProfile saved;
            check(load_career(save,catalog,saved,error)&&saved.car=="RSX"&&saved.ride.installed==p.ride.installed&&
                saved.ride.performance==p.ride.performance&&saved.bank==p.bank&&saved.status==p.status,
                "same-session reentry restores the real saved car/packages/progress");p=std::move(saved);
            art.record_ui(1280,720,main,ui);check(!ui.vertices.empty(),"same-session main UI submitted");
        }
        std::cout<<"PASS same-session RSX Straight Up finish and repeated frontend entries: "<<(skip_photo?"skip":"photo+album")<<'\n';
}
}
int main(int argc,char** argv) {
    if(argc<2||argc>3)return 2;
    std::filesystem::path temporary;
    try {
        std::filesystem::path output;
        if(argc==3){output=std::filesystem::u8path(argv[2]);check(!std::filesystem::exists(output),"fresh output required");std::filesystem::create_directories(output);}
        const auto tick=std::chrono::high_resolution_clock::now().time_since_epoch().count();
        for(unsigned i=0;i<128;++i){auto candidate=std::filesystem::temp_directory_path()/("nfsu-atlas-residency-"+std::to_string(tick)+"-"+std::to_string(i));if(std::filesystem::create_directory(candidate)){temporary=candidate;break;}}
        check(!temporary.empty(),"exclusive atlas save fixture");
        for(bool skip:{false,true})verify(std::filesystem::u8path(argv[1]),output,temporary,skip);
        std::filesystem::remove_all(temporary);std::cout<<"PASS frontend atlas resident lifetime\n";
    }catch(const std::exception& e){std::cerr<<"FAIL atlas: "<<e.what()<<'\n';if(!temporary.empty())std::filesystem::remove_all(temporary);return 1;}
}
