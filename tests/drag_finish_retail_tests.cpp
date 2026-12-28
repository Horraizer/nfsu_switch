#include "nfsu/arg_path.h"
#include "nfsu/audio_output.h"
#include "nfsu/campaign_finish_save.h"
#include "nfsu/crash_camera.h"
#include "nfsu/intro_grid.h"
#include "nfsu/player_powertrain.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/race_audio.h"
#include "nfsu/race_finish_flow.h"
#include "nfsu/race_feng_clock.h"
#include "nfsu/race_props.h"
#include "nfsu/race_result.h"
#include "nfsu/race_run.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

// Render the real audio service without opening an output device. Its world
// random draws and bank/engine updates remain part of every simulated frame.
namespace nfsu::audio {
struct Output::Impl {};
static Output::Render render_block;
static std::uint64_t rendered=0;
Output::Output()=default;
Output::~Output(){stop();}
bool Output::start(Render render,std::string&){rendered=0;render_block=std::move(render);return true;}
void Output::stop(){render_block={};}
std::string Output::error()const{return {};}
Output::Stats Output::stats()const noexcept{Output::Stats s;s.played_frames=rendered;return s;}
static void render_silently(){std::array<std::int16_t,1600> block{};if(render_block){render_block(block.data(),800);rendered+=800;}}
}
using namespace nfsu;
namespace {
void need(bool value,const std::string& error){if(!value)throw std::runtime_error(error);}
using Buttons=std::array<int,7>;
std::vector<Buttons> recording(const std::filesystem::path& path) {
    std::ifstream file(path);need(bool(file),"drag recording unavailable");
    std::vector<Buttons> tape;std::string line;
    while(std::getline(file,line)) {
        if(line.empty()||line[0]=='#')continue;
        std::istringstream row(line);unsigned count=0;Buttons buttons{};
        need(bool(row>>count)&&count>0&&count<=10000,"invalid drag run length");
        for(auto& value:buttons)need(bool(row>>value),"short drag input");
        need(buttons[0]>=0&&buttons[0]<=255,"invalid drag stick");
        for(unsigned i=1;i<buttons.size();++i)need(buttons[i]==0||buttons[i]==1,"invalid drag button");
        need(tape.size()+count<=10000,"drag recording too long");
        tape.insert(tape.end(),count,buttons);
    }
    need(!tape.empty(),"empty drag recording");return tape;
}
void input(GamepadFrame& pad,const Buttons& b) {
    auto& p=pad.pads[0];p.buttons=0;
    const GamepadButton keys[]={GamepadButton::trigger_right,GamepadButton::trigger_left,
        GamepadButton::face_south,GamepadButton::shoulder_left,GamepadButton::shoulder_right,GamepadButton::face_east};
    for(unsigned i=0;i<6;++i)if(b[i+1])p.buttons|=gamepad_button_bit(keys[i]);
    p.axes[0]=std::clamp((b[0]-128)*256,-32768,32767);
}
struct LiveDrag {
    RaceRun run;IntroGrid grid;TrackSlice track;audio::RaceAudioService sound;
    void start(const std::filesystem::path& root) {
        std::string error;VehicleUpgradeLevels levels{2,2,2,2,2,2,2,2,2,2,2};
        need(run.set_event(63,error)&&run.set_car("RSX",error)&&run.set_difficulty(2,error)&&
            run.set_crash_camera(kCrashCameraDefaultIntensity,error)&&run.set_steering(RaceSteering::recovered_predicate1,error),error);
        need(load_race_grid(root,63,"RSX",2,grid,error,&levels,nullptr,0,GridPlayerVisuals::load_with_scene),error);
        const IntroGridActor* player=nullptr;std::vector<RaceRivalSetup> rivals;
        std::array<int,3> contexts{};std::vector<audio::RaceRemoteEngineBinding> engines;
        for(const auto& a:grid.actors) {
            if(a.config.role==Event0Role::opponent) {
                contexts.at(rivals.size())=a.config.selected_context;
                rivals.push_back({a.placement_spec,a.pose,a.hull,a.config.event_label,a.config.visual.car,a.config.ai_mode,a.config.config_id});
                engines.push_back({a.config.visual.car,a.config.performance?a.config.performance->engine_a:0,
                    a.config.performance?a.config.performance->induction:0,
                    std::any_of(a.placement_spec.induction.begin(),a.placement_spec.induction.end(),[](float v){return v>0;})});
            }else player=&a;
        }
        need(player&&rivals.size()==3,"Straight Up grid incomplete");
        need(run.set_intro_grid(player->pose,player->hull,rivals,contexts,error,player->config.final_grid),error);
        std::vector<RaceTrafficSetup> traffic;
        for(const auto& a:grid.traffic)traffic.push_back({a.placement_spec,a.hull,a.assets.car_type_name,unsigned(a.assets.car_type)});
        need(run.set_intro_traffic(traffic,error,grid.startup_random?std::optional{grid.startup_random->before_world}:std::nullopt)&&
            run.set_performance_levels(levels,error),error);
        need(load_track_slice(posix_file_system(),root,track,error,nullptr,nullptr,63,false,0)&&run.start(root,track,error,nullptr,"Finish RSX"),error);
        need(sound.start(root,error,{},{},true,"RSX",levels.engine_a,levels.nitrous,levels.tyres,engines,
            levels.induction,unsigned(traffic.size()),run.session().props()?run.session().props()->sound_materials():0U,
            run.track_number(),grid.startup_random?std::optional{grid.startup_random->sound_seed}:std::nullopt),error);
    }
    void step(const GamepadFrame& pad,double seconds) {
        std::string error;
        if(!run.simulate_frame(pad,seconds,error))throw std::runtime_error(error+" at step "+std::to_string(run.session().timing().step));
        need(run.commit(error),error);
        sound.on_tick(audio::race_audio_snapshot(run.session()),run.audio_world_random());audio::render_silently();
    }
};
}
int main(int argc,char** argv){try {
    need(argc==3,"expected retail root and recording");
    const auto root=argument_path(argv[1]);const auto tape=recording(argument_path(argv[2]));
    std::string error;CareerCatalog catalog;need(catalog.load(root,error),error);
    const auto id=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto work=std::filesystem::path("out")/("drag-finish-"+std::to_string(id));
    auto profile=load_campaign_finish_case(work,catalog,{63,0,1201,1},"RSX");profile.difficulty=2;
    profile.customization_seen=true;profile.page=CareerPage::garage;profile.bank=1000000;
    for(unsigned field=0;field<9;++field)for(unsigned level=1;level<=2;++level) {
        need(catalog.tuning().category_available(unsigned(CareerTuningCatalog::performance_category(field)),level,profile.status),
             "recorded package unavailable before Straight Up");
        need(catalog.buy_performance(profile,field,level,error),error);
    }
    profile.page=CareerPage::map;profile.selected_event=63;need(catalog.begin_event(profile,error),error);
    if(profile.movie_phase)need(catalog.movie_finished(profile,error),error);
    const auto bank=profile.bank;const auto wins=profile.races_won;
    unsigned place=0;std::array<unsigned,4> places{};
    {
        LiveDrag game;game.start(root);auto& session=game.run.session();
        RaceFinishHold hold;RaceLiveClock clock;GamepadFrame pad;pad.pads[0].connected=true;
        RaceFengClock feng;std::uint64_t ui_now=0;
        std::size_t consumed=0;unsigned terminal_frame=0,post_frames=0;bool ready=false;
        std::int32_t finish_ticks=0;
        for(unsigned frame=0;frame<2400&&!ready;++frame) {
            const auto& timing=session.timing();
            if(timing.go_valid) {
                if(timing.outcome==RaceOutcome::running) {
                    need(consumed<tape.size(),"Straight Up input exhausted before a physical finish");input(pad,tape[consumed++]);
                }else input(pad,{{128,0,0,0,0,0,0}});
            }
            pad.time_us=std::uint64_t(frame)*1000000/60;
            game.step(pad,clock.advance((frame+1ULL)*1000000/60-frame*1000000ULL/60));
            ui_now=(frame+1ULL)*1000000/60;feng.sample(ui_now);
            const auto& result=session.timing().racers[0];
            if(session.timing().outcome==RaceOutcome::finished) {
                if(!terminal_frame) {
                    terminal_frame=frame;finish_ticks=result.finish_ticks;place=session.player_position();
                    need(result.status==RacerStatus::normal_completion&&result.finish_valid,"RSX did not physically finish");
                    std::cout<<"PHYSICAL_FINISH event=63 car=RSX place="<<place<<" ticks="<<finish_ticks<<std::endl;
                    // Anchor the hold to the recorded line crossing in this run.
                    const auto finish=session.course().route.finish;
                    need(finish>=0 && std::size_t(finish)<kRaceBoundaryLimit &&
                         result.crossing_valid[finish] && timing.race_start_valid && finish_ticks>0 &&
                         finish_ticks==result.crossing_ticks[finish]-timing.race_start_ticks &&
                         place==2 && result.position==2,"wrong crossing time or finishing order");
                }else ++post_frames;
                need(result.finish_valid&&result.finish_ticks==finish_ticks&&session.player_position()==place,"post-finish update changed the result");
            }
            ready=hold.observe(session.timing(),1,{{session.crash_camera_event(),0,0,0}});
            hold.advance(session.world_frame_seconds());
        }
        need(ready&&post_frames>=180,"finish hold never reached the next-screen boundary");
        const auto stopped_step=session.timing().step;
        RaceFinishLoadingClock loading(feng,ui_now*1000);
        bool loaded=false;
        for(unsigned frame=1;frame<=130&&!loaded;++frame) {
            loading.sample((ui_now+frame*1000000ULL/60)*1000);
            loaded=race_finish_loading_ready(loading.original_ticks(),true);
        }
        need(loaded&&session.timing().step==stopped_step,"loading phase did not retire the finish world");
        places=session.result_positions();
        FrontendArt art,results;need(art.load_startup(root,error)&&art.load_post_race(root,error)&&art.prepare_post_race(results,error),error);
        const auto values=post_race_report(session,RaceResultStatistics{}.values(session,"RSX"),{{"RSX","RSX","LANCER","350Z"}},0);
        PostRaceMenu menu(true,session.style().total()!=0,0);menu.animate();FrontendUiFrame ui;
        results.record_post_race(1280,720,menu,values,ui);
        need(menu.page()==PostRacePage::results&&!ui.vertices.empty(),"actual results screen missing");
        PostRaceAction action=PostRaceAction::none;
        for(unsigned frame=0;frame<120&&action==PostRaceAction::none;++frame) {
            action=menu.advance(1./60.);if(action==PostRaceAction::none)action=menu.update(campaign_finish_post_input(menu));
        }
        need(action==PostRaceAction::leave,"results did not return to career");
        std::cout<<"POST_FINISH frames="<<post_frames<<" results_quads="<<ui.vertices.size()/4<<" action=leave"<<std::endl;
    }
    need(apply_career_race_result(catalog,profile,place,places,0,error)&&save_career(work,catalog,profile,error),error);
    CareerProfile restored;need(load_career(work,catalog,restored,error),error);
    need(restored.bank==bank&&restored.races_won==wins&&restored.status[63]!=kEventStatusWon,"loss was converted into a win");
    need(restored.ride.performance==profile.ride.performance,"results changed the installed packages");
    restored.selected_event=63;need(catalog.begin_event(restored,error),error);
    if(restored.movie_phase)need(catalog.movie_finished(restored,error),error);
    {
        LiveDrag retry;retry.start(root);RaceLiveClock clock;GamepadFrame pad;pad.pads[0].connected=true;
        unsigned moving=0;
        for(unsigned frame=0;frame<600&&moving<120;++frame) {
            if(retry.run.session().timing().go_valid){input(pad,{{128,1,0,0,0,0,0}});++moving;}
            pad.time_us=std::uint64_t(frame)*1000000/60;
            retry.step(pad,clock.advance((frame+1ULL)*1000000/60-frame*1000000ULL/60));
        }
        need(moving==120&&retry.run.session().timing().outcome==RaceOutcome::running,"next race failed to resume actual gameplay");
    }
    std::cout<<"PASS earned Straight Up RSX Hard finish, results, career save and next race"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;return 1;}}
