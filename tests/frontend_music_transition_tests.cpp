#include "nfsu/frontend_music.h"
#include "../switch/results_audio.h"
#include <atomic>
#include "nfsu/race_audio.h"
#include "nfsu/audio_output.h"
#include <algorithm>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <thread>
// Exercise actual FrontendMusic and AST decoder with a deterministic device.
// Pumping submits PCM; a separate cursor acknowledges playback. No device or
// arbitrary wall-clock delay can hide a cue discarded by transition cleanup.
namespace {
nfsu::audio::Output::Render render;
std::uint64_t submitted=0,played=0;
std::string device_error;
bool refuse_output=false;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::int16_t> pump(std::size_t frames){
    std::vector<std::int16_t> pcm(frames*2);check(bool(render),"device callback present");
    render(pcm.data(),frames);submitted+=frames;return pcm;
}
}
namespace nfsu::audio {
struct Output::Impl {};
Output::Output():impl_(std::make_unique<Impl>()){}
Output::~Output(){stop();}
bool Output::start(Render callback,std::string& error){
    if(refuse_output){error="no device";return false;}
    render=std::move(callback);submitted=played=0;device_error.clear();error.clear();return true;
}
void Output::stop(){render={};}
std::string Output::error()const{return device_error;}
Output::Stats Output::stats()const noexcept{return {0,played,static_cast<std::uint32_t>(submitted-played),0};}
}
int main(int argc,char** argv){
    using namespace nfsu::audio;
    try {
        const bool stream_banks=argc==3 && std::string(argv[2])=="--stream-banks";
        if(argc!=2 && !stream_banks)throw std::runtime_error("retail root required");
        const std::filesystem::path root=argv[1];std::string error;
        if(stream_banks) {
            // Only the streamed banks are required. An explicit setup callback
            // makes music index errors fatal instead of using silent navigation.
            FrontendMusic music;
            if(!music.start(root,error,[]{return true;}))throw std::runtime_error(error);
            check(music.playing() && render,"music stream did not start");
            music.stop();
            FrontendSpeech speech;
            for(const int group:{0,89,94}) {
                if(!speech.play(root,group,error,group==89?22:group==94?1:0))
                    throw std::runtime_error(error);
                check(speech.active(),"speech group did not load");
                speech.stop();
            }
            check(!speech.play(root,94,error,2) && !speech.active(),"invalid final speech variant accepted");
            std::cout<<"PASS streamed music index and English speech groups with no device\n";
            return 0;
        }
        {
            FrontendMusic music;
            check(!music.start(root,error,[]{return false;})&&!error.empty()&&!render,
                  "explicit decoder setup failure remains visible without opening a port");
            refuse_output=true;
            check(!music.start(root,error)&&!music.playing()&&music.speech_drained()&&music.stop_ready(),
                  "port refusal does not block navigation or wait for speech");
            check(!music.speech(kStarterCarPurchaseSpeech,error),"silent navigation cannot accept a hint");
            refuse_output=false;
            check(music.start(root/"absent",error),"failed music and cue banks leave the speech output available");
            const auto quiet=pump(1024);
            check(std::all_of(quiet.begin(),quiet.end(),[](auto x){return x==0;})&&
                  !music.now_playing().title[0],"missing banks produce silence without a false song");
            check(music.start(root,error)&&music.playing(),"audio recovers on a later menu visit");
            pump(1024);music.stop();
            check(music.start(root,error),"menu reopens after cancellation");
            pump(1024);played=submitted;
            check(music.now_playing().title==original_menu_song(0).title,
                  "unacknowledged menu song remains selected");
            music.stop();
            check(music.start(root,error),"menu restarts after playback");
            pump(1024);played=submitted;
            check(music.now_playing().title==original_menu_song(1).title,
                  "heard menu song advances exactly once");
        }
        {
            check(post_race_speech(108,true,true)==94&&post_race_speech(108,true,false)==-1&&
                  post_race_speech(108,false,true)==-1,"career-only speech on the shared reverse Drag course");
            FrontendMusic music;
            check(music.start(root,error),error.c_str());
            check(!music.now_playing().title[0],"menu waits for its first played frame");
            check(music.speech(kStarterCarPurchaseSpeech,error),error.c_str());
            std::uint64_t now=1;
            for(unsigned i=0;i<30;++i) {
                pump(1024);played+=256;
                music.watch_drain(now+=100000);
            }
            check(music.playing()&&!music.speech_drained(),"advancing long speech never times out");
            music.watch_drain(now+=10000000);
            for(unsigned i=0;i<15;++i)music.watch_drain(now+=100000);
            check(music.playing(),"suspend gap excluded from the cursor watch");
            music.watch_drain(0);
            for(unsigned i=0;i<17;++i)music.watch_drain(now+=100000);
            check(music.playing(),"lost focus resets a partially elapsed watch");
            for(unsigned i=0;i<6;++i)music.watch_drain(now+=100000);
            check(!music.playing()&&music.speech_drained()&&!render,"stalled starter voice releases purchase");
            check(music.start(root,error),error.c_str());
            pump(1024);music.sound(FrontendSound::back);music.begin_stop();
            for(unsigned i=0;i<50;++i)pump(1024);
            check(!music.stop_ready(),"unacknowledged exit cue still pending");
            for(unsigned i=0;i<22;++i)music.watch_drain(now+=100000);
            check(!render&&music.stop_ready(),"stalled exit drains once");
        }
        {
            // Fail on the decoder worker only after the device has opened.
            std::atomic<bool> release{false};
            FrontendMusic music;
            const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            const bool opened=music.start(root,error,[&] {
                while(!release&&std::chrono::steady_clock::now()<limit)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                return false;
            });
            release=true;
            check(opened,"slow decoder initially permits output");
            while(music.stream_error().empty()&&std::chrono::steady_clock::now()<limit)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(music.playing()&&music.error().empty()&&music.stream_error()=="audio decoder core setup failed"&&
                !music.now_playing().title[0],"late decoder diagnostic independent of the port");
            music.sound(FrontendSound::select);
            check(!music.retry_music_on_entry(),"never cut a pending cue to restart music");
            auto block=pump(1024);
            check(std::any_of(block.begin(),block.end(),[](auto v){return v!=0;}),"cues survive decoder error");
            check(music.speech(kStarterCarSelectSpeech,error),error.c_str());
            check(!music.retry_music_on_entry(),"never cut speech on retry");
            for(unsigned i=0;i<300;++i)pump(1024);
            played=submitted;
            check(music.retry_music_on_entry()&&music.start(root,error)&&music.stream_error().empty(),
                  "retry on a quiet screen clears decoder failure");
        }
        {
            struct Race {
                unsigned cues=0;
                bool finish_music_drained()const{return true;}
                void frontend_sound(FrontendSound){++cues;}
                bool frontend_sound_active()const{return false;}
            } race;
            FrontendMusic music;
            for(unsigned mode=0;mode<3;++mode){
                ResultsAudio handoff;
                unsigned attempts=0;
                std::promise<bool> ready;
                auto launch=[&]() -> std::future<bool> {
                    ++attempts;
                    if(mode==0)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
                    return ready.get_future();
                };
                handoff.update(race,music,launch);
                handoff.cue(FrontendSound::back,race,music);
                if(mode==1)ready.set_exception(std::make_exception_ptr(std::runtime_error("worker failed")));
                if(mode==2){
                    check(music.start(root,error,{},0),error.c_str());
                    auto quiet=pump(1024);
                    check(std::all_of(quiet.begin(),quiet.end(),[](auto v){return v==0;}),"split mute on first block");
                    ready.set_value(true);
                }
                handoff.update(race,music,launch);handoff.update(race,music,launch);
                check(attempts==1&&race.cues==0&&!handoff.opening()&&handoff.playing()==(mode==2),
                      "no race port access during or after results music transfer");
                check(handoff.pending(race,music)==(mode==2),"only successful handoff queues the confirmation");
                if(mode==2){
                    auto cue=pump(1024);
                    check(std::any_of(cue.begin(),cue.end(),[](auto v){return v!=0;}),"confirmation audible over muted song");
                    for(unsigned i=0;i<50;++i)pump(1024);
                    played=submitted;
                    handoff.update(race,music,launch);
                    check(!handoff.pending(race,music),"acknowledged confirmation never requeued");
                }
            }
        }
        {
            const auto opening_block=[&](unsigned percent) {
                FrontendMusic music;check(music.start(root,error,{},percent),error.c_str());
                return pump(2048);
            };
            const auto full=opening_block(100),reduced=opening_block(40);
            // The user slider precedes two integer gain stages (fade and
            // speech profile). Each can round toward zero by one unit.
            check(std::any_of(reduced.begin(),reduced.end(),[](auto x){return x>20||x<-20;})&&
                  std::equal(full.begin(),full.end(),reduced.begin(),[](auto x,auto y){
                      return std::abs(int(x)*40/100-int(y))<=2;
                  }),
                  "split results apply 40 percent from the first block");
        }
        for(const int entry:{14,6,33,82}){
            FrontendSpeech speech;check(speech.play(root,entry,error),error.c_str());
            bool audible=false;unsigned blocks=0;
            while(speech.active()&&blocks++<3000){
                std::vector<std::int16_t> pcm(1024*2);
                speech.mix(pcm.data(),1024);
                audible=audible||std::any_of(pcm.begin(),pcm.end(),[](auto v){return v!=0;});
            }
            check(audible&&!speech.active(),"original speech produces finite audible PCM");
            check(speech.play(root,entry,error),error.c_str());speech.stop();
            std::vector<std::int16_t> base(2048,123);speech.mix(base.data(),1024);
            check(std::all_of(base.begin(),base.end(),[](auto v){return v==123;}),"stopped speech preserves music PCM");
            check(!speech.play(root,95,error)&&!speech.active(),"invalid speech request cannot retain stale voice");
        }
        {
            FrontendMusic music;check(music.start(root,error),error.c_str());
            for(const auto entry:{kStarterCarSelectSpeech,kStarterCarPurchaseSpeech}) {
                check(music.speech(entry,error),error.c_str());
                check(!music.speech_drained(),"purchase transition waits for original speech");
                for(unsigned i=0;i<300;++i)pump(1024);
                check(!music.speech_drained(),"queued speech has not yet reached the device cursor");
                played=submitted;
                check(music.speech_drained(),"purchase advances after the last speech block is played");
            }
            check(music.speech(kMagazineBriefingSpeech,error,unsigned(magazine_briefing_variant(102))),error.c_str());
            check(!music.speech(kMagazineBriefingSpeech,error,23)&&music.speech_drained(),"invalid named speech variant cannot keep a stale voice");
        }
        {
            FrontendMusic music;check(music.start(root,error,{},0),error.c_str());
            const auto muted=pump(1024);played=submitted;
            check(std::all_of(muted.begin(),muted.end(),[](auto v){return v==0;}),
                "post-race frontend starts at the selected music volume");
            music.set_music_percent(100);
            const auto audible=pump(1024);
            check(std::any_of(audible.begin(),audible.end(),[](auto v){return v!=0;}),
                "restoring menu volume keeps the current frontend track playing");
            music.sound(FrontendSound::select);
            check(music.sound_active(),"successful result audio queues its cue");
            for(unsigned i=0;i<47;++i)pump(1024);
            check(music.sound_active(),"results cue still queued at device");
            played=submitted;
            check(!music.sound_active(),"device acknowledgment retires results cue");
            music.sound(FrontendSound::select);
            device_error="injected device failure after startup";
            check(!music.sound_active()&&!music.playing(),
                "failed output cannot delay the results exit or prevent restarting map music");
            check(music.start(root,error)&&music.playing(),"frontend can restart after a failed output");
        }
        for(const auto cue:{FrontendSound::select,FrontendSound::back}){
            FrontendMusic music;check(music.start(root,error),error.c_str());
            pump(1024);played=submitted; // Prime the actual music fade.
            std::ifstream input(root/"Sound/GLOBAL/FE_COMMON_MB.abk",std::ios::binary|std::ios::ate);
            check(bool(input),"reference cue bank opens");
            const auto length=input.tellg();check(length>0,"reference cue bank nonempty");
            std::vector<std::uint8_t> bank_bytes(static_cast<std::size_t>(length));input.seekg(0);
            check(bool(input.read(reinterpret_cast<char*>(bank_bytes.data()),length)),"reference cue bank reads");
            const auto bank=parse_abk(bank_bytes);
            const unsigned entry=cue==FrontendSound::select?4:5;
            check(bank.entries.size()>entry && bank.entries[entry].value>0 &&
                bank.entries[entry].value<=bank.samples.size(),"reference original cue entry");
            const auto& sample=bank.samples[bank.entries[entry].value-1];
            PcmClip clip;clip.rate=sample.rate;clip.channels=sample.channels;
            decode_bank_sample(bank_bytes,sample,[&](const std::uint8_t* pcm,std::size_t count){
                check(count%2==0,"reference original PCM framing");
                for(std::size_t i=0;i<count;i+=2)clip.pcm.push_back(static_cast<std::int16_t>(
                    std::uint16_t(pcm[i])|(std::uint16_t(pcm[i+1])<<8)));
            });
            Mixer reference;
            // Independent expected value from genuine 0x5364E0/0x523120,
            // not FrontendSfx's configuration or its output.
            check(reference.play(0,&clip,false,16357,65536),"reference native cue gain/unity pitch");
            std::vector<std::int16_t> expected(48000*2);
            reference.render(expected.data(),48000);
            check(std::any_of(expected.begin()+480,expected.end(),[](auto v){return v!=0;}),
                "original cue extends beyond music fade");
            music.sound(cue);music.begin_stop();
            check(!music.stop_ready(),"request does not discard cue immediately");
            std::vector<std::int16_t> actual;
            for(unsigned i=0;i<47;++i){auto block=pump(1024);actual.insert(actual.end(),block.begin(),block.end());}
            check(actual.size()>=expected.size(),"full original cue captured");
            check(std::equal(expected.begin()+480,expected.end(),actual.begin()+480),
                "original cue survives music fade with unchanged PCM through final sample");
            check(!music.stop_ready(),"submitted cue must actually play before device retirement");
            played=submitted;
            check(music.stop_ready(),"device playback acknowledgment completes bounded transition");
            music.stop();check(!render,"stop releases callback after audible cue");
        }
        {
            std::vector<std::int16_t> opening;
            for(unsigned bank=1;bank<=2;++bank) {
                RaceAudioService race;
                check(race.start(root,error,{},{},true,"CIVIC"),error.c_str());
                check(error.find("music_bank="+std::to_string(bank))!=std::string::npos,
                      "new race service resumes original unplayed music bank");
                check(!race.now_playing(),"EA Trax waits for the first decoded music frame to play");
                std::vector<std::int16_t> pcm;
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(unsigned block=0;block<375;++block) {
                    while(race.stats().ring_fill<1024&&std::chrono::steady_clock::now()<deadline)
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    check(race.stats().ring_fill>=1024,"race decoder supplies bounded device demand");
                    auto samples=pump(1024);pcm.insert(pcm.end(),samples.begin(),samples.end());played=submitted;
                }
                check(std::any_of(pcm.begin(),pcm.end(),[](auto v){return v!=0;}),"selected original race music reaches device");
                check(race.stats().ring_underruns==0,"music comparison uses decoded PCM without underflow");
                const auto* song=race.now_playing();
                check(song&&song==original_race_song(bank-1)&&song->title[0]&&song->artist[0],
                      "EA Trax reports metadata for the audible race bank");
                if(bank==1)opening=pcm;else check(opening!=pcm,"next race actually decodes different song PCM");
                if(bank==2) {
                    // The race starts with a rotated playlist. L moves to the
                    // original first entry, another L wraps to the last.
                    for(const int step:{-1,-1,1,1}) {
                        const unsigned previous=unsigned(race.now_playing()-original_race_song(0));
                        race.radio_controls(step,0);
                        pump(1024);
                        check(race.now_playing()==original_race_song(previous),"seek waits for device acknowledgment");
                        pump(1024);played=submitted;
                        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                        while(race.stats().ring_fill<1024&&std::chrono::steady_clock::now()<limit)
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        check(race.stats().ring_fill>=1024,"decoder resumed after manual skip");
                        pump(1024);played=submitted;
                        check(race.now_playing()==original_race_song(unsigned(int(previous)+19+step)%19),
                              "EA Trax follows L/R including both wrap directions");
                    }
                    race.fade_music_for_finish();
                    const auto fade_boundary=submitted+kOutputRate;
                    for(unsigned block=0;block<47;++block) {
                        while(race.stats().ring_fill<1024&&std::chrono::steady_clock::now()<deadline)
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        pump(1024);
                    }
                    check(!race.finish_music_drained(),"rendered fade is still queued at the device");
                    played=fade_boundary-1;
                    check(!race.finish_music_drained(),"the final fade frame has not played");
                    played=fade_boundary;
                    check(race.finish_music_drained(),"played fade boundary permits the menu handoff");
                }
                if(bank==1){
                    race.radio_controls(1,0);
                    pump(1024);played=submitted;
                    check(race.now_playing()==song,"played fade does not consume the redirected song");
                }
                // Only bank one is still live. Mute the music on this mock
                // output so a new horn is the sole source of nonzero samples.
                race.set_ui_mix_percent(0,100);
                const auto audible=[] {
                    const auto samples=pump(1024);
                    return std::any_of(samples.begin(),samples.end(),[](auto sample){return sample!=0;});
                };
                check(!audible(),"horn check starts with silent output");
                if(bank==1) {
                    for(unsigned mask:{1U,3U}) {
                        race.radio_controls(0,mask);
                        check(audible(),"live horn plays before pause");
                        check(race.set_suspended(true),"first pause suspends live audio");
                        pump(4096);
                        check(!race.set_suspended(true)&&!audible(),"steady pause stays muted");
                        race.radio_controls(0,mask);
                        check(race.set_suspended(false),"resume after live pause");
                        pump(4096);
                        check(!race.set_suspended(false)&&!audible(),"resume clears held and paused horn requests");
                    }
                }else {
                    race.radio_controls(0,3);
                    check(!audible(),"finish fade vetoes new horns");
                }
                race.stop();race.stop();check(!render,"repeated race cleanup does not advance playlist twice");
            }
        }
        {
            RaceAudioService restart;
            restart.set_ui_mix_percent(0,100);
            check(restart.start(root,error,{},{},true,"CIVIC"),error.c_str());
            const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(restart.stats().ring_fill<2048&&std::chrono::steady_clock::now()<limit)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(restart.stats().ring_fill>=2048,"split restart supplies source PCM");
            const auto quiet=pump(2048);
            check(std::all_of(quiet.begin(),quiet.end(),[](auto v){return v==0;}),"split restart begins muted");
            // Each voice admitted by start_impact consumes one bank jitter
            // draw. The finish cue itself has no such draw.
            auto crash=std::make_unique<RaceAudioSnapshot>();
            crash->finished=crash->totalled=true;crash->second_listener.emplace();
            crash->tick=100;crash->physics_step=200;crash->contact_count=1;
            auto& hit=crash->contacts[0];hit.step=200;hit.pair=kSecondListenerBit|0x80000032U;
            hit.other_kind=0;hit.impulse={0,20,0};hit.point_valid=true;
            auto expected=process_bank_audio_random();expected.next();
            restart.on_tick(*crash);
            check(process_bank_audio_random().state()==expected.state(),"one P2 impact voice at Drag finish");
            ++crash->tick;hit.step=++crash->physics_step;++hit.pair;
            restart.on_tick(*crash);
            check(process_bank_audio_random().state()==expected.state(),"finished ticks cannot trigger a second impact");
        }
        std::cout<<"PASS: successive race audio services play different original songs without PCM underflow\n";
        std::cout<<"PASS: actual music select/back transition preserves original cue and waits for playback cursor\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
