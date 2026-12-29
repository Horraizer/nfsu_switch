#include "nfsu/frontend_music.h"
#include "nfsu/audio_playback.h"
#include "nfsu/audio_output.h"
#include "nfsu/sha256.h"
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <cstdio>
#include <atomic>
namespace nfsu::audio {
struct FrontendMusic::Impl {
    // A stopped StereoRing is closed permanently: recreate on each menu entry.
    std::unique_ptr<AstStreamer> stream;
    Output output;
    OutputFade fade;
    SpeechMusicDuck speech_duck;
    FrontendSfx sfx;
    FrontendSpeech speech;
    std::filesystem::path root;
    bool active=false;
    std::atomic<bool> ending{false},silenced{false};
    std::atomic<unsigned> music_percent{100};
    MusicTimeline timeline;
    std::uint64_t rendered_frames=0,source_frames=0;
    std::atomic<std::uint64_t> drain_boundary{0};
    unsigned first=0,next=0;
    std::uint64_t prior_poll=0,prior_played=0,stall_begin=0;
    mutable bool reported_stream_error=false;
    std::vector<std::uint64_t> lengths;
    unsigned current() const {
        auto frames=timeline.heard(output.stats().played_frames);
        if(frames)--frames;
        std::size_t i=0;
        if(lengths.empty()) return first;
        std::uint64_t total=0;for(auto n:lengths) total+=n;
        if(total) frames%=total;
        while(i+1<lengths.size() && frames>=lengths[i]) {frames-=lengths[i];++i;}
        return (first+static_cast<unsigned>(i))%7;
    }
};
FrontendMusic::FrontendMusic():impl_(std::make_unique<Impl>()) {}
FrontendMusic::~FrontendMusic() { stop(); }
bool FrontendMusic::start(const std::filesystem::path& root,std::string& error,
    const std::function<bool()>& thread_setup,unsigned music_percent) {
    stop();
    auto& p=*impl_;
    set_music_percent(music_percent);
    try {
        p.root=root;
        if(!p.sfx.load(root,error))std::fprintf(stderr,"Frontend cues disabled: %s\n",error.c_str());
        p.fade={};p.speech_duck={};p.ending=false;p.silenced=false;
        p.rendered_frames=0;p.drain_boundary=0;p.source_frames=0;p.timeline.reset();
        p.first=p.next;p.lengths.clear();
        p.prior_poll=0;p.reported_stream_error=false;
        // The same output serves speech and UI even if music is unavailable.
        try {
            std::ifstream bank_input(root/"Sound/STRMBANK/STRM_Music_UG0_MB.abk",std::ios::binary|std::ios::ate);
            const auto length=bank_input.tellg();
            if(!bank_input || (length!=968 && length!=492)) throw std::runtime_error("original music ABK identity/size mismatch");
            std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length)); bank_input.seekg(0);
            if(!bank_input.read(reinterpret_cast<char*>(bytes.data()),bytes.size())) throw std::runtime_error("music bank read failed");
            // PC and the console index produced by builder/stream_audio.py.
            const char* expected=bytes.size()==968
                ? "0D7239D566A1B7EAF8A86C20494CF7B085E5285AA616A1508BF6EEAC32060B41"
                : "7E271D482EA24C8E74FF14944CAA4A65AD2E9A0D026067BAA9C3EC468320ACB6";
            if(sha256_hex(sha256(bytes.data(),bytes.size()))!=expected) throw std::runtime_error("original music bank hash mismatch");
            const auto bank=parse_abk(bytes);
            auto input=std::make_unique<std::ifstream>(root/"SNDSTREAMS/STRM_Music_UG0_MB.ast",std::ios::binary);
            if(!*input) throw std::runtime_error("original menu music AST missing");
            input->seekg(0,std::ios::end); const auto end=input->tellg();
            if(end<0) throw std::runtime_error("music AST length unavailable");
            std::vector<std::uint64_t> offsets;
            for(const auto& entry:bank.entries) {
                if(entry.type!=1) throw std::runtime_error("invalid streamed music entry");
                offsets.push_back(entry.value);
            }
            std::sort(offsets.begin(),offsets.end());
            if(offsets.size()!=27 || offsets.front()!=0 || std::adjacent_find(offsets.begin(),offsets.end())!=offsets.end())
                throw std::runtime_error("invalid original song boundaries");
            std::vector<Segment> indexed;
            for(std::size_t i=0;i<offsets.size();++i)
                indexed.push_back(index_ast_segment_by_boundary(*input,offsets[i],
                    i+1<offsets.size()?offsets[i+1]:static_cast<std::uint64_t>(end)));
            p.stream=std::make_unique<AstStreamer>();
            auto playlist=original_music_playlist(bank,indexed,true);
            std::rotate(playlist.begin(),playlist.begin()+p.first,playlist.end());
            for(const auto& track:playlist) p.lengths.push_back((std::uint64_t(track.frames)*kOutputRate+track.rate-1)/track.rate);
            if(!p.stream->start_playlist(std::move(input),std::move(playlist),true,error,thread_setup)) {
                throw std::runtime_error(error);
            }
            for(unsigned i=0;i<100 && p.stream->ring().size()<3072 && !p.stream->finished();++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if(!p.stream->error().empty()) throw std::runtime_error(p.stream->error());
        }catch(const std::exception& e){
            // An explicit thread setup contract must still reach the caller.
            if(thread_setup)throw;
            std::fprintf(stderr,"Frontend music disabled: %s\n",e.what());
            if(p.stream)p.stream->stop();
            p.stream.reset();p.lengths.clear();
        }
        if(!p.output.start([&p](std::int16_t* pcm,std::size_t count) {
            const bool ending=p.ending.load();
            if(p.stream){
                const auto real=p.stream->pop(pcm,count);
                p.timeline.submit(p.rendered_frames,p.source_frames,p.fade.audible_prefix(real,ending));
                p.source_frames+=real;
            }else std::fill_n(pcm,count*2,std::int16_t{});
            const int percent=int(p.music_percent.load());
            if(percent!=100)
                for(std::size_t sample=0;sample<count*2;++sample)
                    pcm[sample]=std::int16_t(int(pcm[sample])*percent/100);
            const bool effect=p.sfx.active()||p.speech.active();
            const bool audible_music=!p.fade.silent();
            // Cue gain is independent of the music transition fade.
            p.fade.apply(pcm,count,ending);
            p.speech_duck.apply(pcm,count,p.speech.active());
            p.rendered_frames+=count;
            p.sfx.mix(pcm,count,p.rendered_frames);
            p.speech.mix(pcm,count,p.rendered_frames);
            if(effect || audible_music)p.drain_boundary=p.rendered_frames;
            if(ending && p.fade.silent() && !p.sfx.active() && !p.speech.active())p.silenced=true;
        },error)) { stop(); return false; }
        p.active=true; error.clear(); return true;
    } catch(const std::exception& e) { error=e.what(); stop(); return false; }
}
void FrontendMusic::set_music_percent(unsigned percent) noexcept {
    impl_->music_percent=std::min(100U,percent);
}
void FrontendMusic::begin_stop() {
    auto& p=*impl_;p.speech.stop();
    if(p.active)p.ending=true;
}
bool FrontendMusic::stop_ready() const {
    const auto& p=*impl_;
    if(!p.active || !p.output.error().empty())return true;
    return p.ending.load() && p.silenced.load() &&
        p.output.stats().played_frames>=p.drain_boundary.load();
}
void FrontendMusic::watch_drain(std::uint64_t now_us) {
    auto& p=*impl_;
    if(!now_us||!p.active){p.prior_poll=0;return;}
    const auto played=p.output.stats().played_frames;
    // A suspension can occur entirely inside appletMainLoop. Never charge
    // a long gap between polls to a stuck port. Long speech is fine too.
    if(!p.prior_poll||now_us<p.prior_poll||now_us-p.prior_poll>500000||played!=p.prior_played)
        p.stall_begin=now_us;
    p.prior_poll=now_us;p.prior_played=played;
    if(now_us-p.stall_begin>=2000000) {
        std::fprintf(stderr,"Frontend audio stopped: stalled playback cursor\n");
        stop();
    }
}
std::string FrontendMusic::stream_error() const {
    auto& p=*impl_;
    if(!p.active||!p.stream||!p.stream->finished())return {};
    auto message=p.stream->error();
    if(!message.empty()&&!p.reported_stream_error) {
        std::fprintf(stderr,"Frontend music decoder stopped: %s\n",message.c_str());
        p.reported_stream_error=true;
    }
    return message;
}
bool FrontendMusic::retry_music_on_entry() const {
    return !stream_error().empty()&&speech_drained()&&!sound_active();
}
void FrontendMusic::stop() {
    (void)stream_error();
    auto& p=*impl_;
    if(p.active && p.timeline.heard(p.output.stats().played_frames))p.next=(p.current()+1)%7;
    p.output.stop();
    if(p.stream) {
#ifdef __SWITCH__
        if(p.active) std::fprintf(stderr,"SWITCH_MUSIC mode=frontend missing_frames=%llu buffered_frames=%zu\n",
            static_cast<unsigned long long>(p.stream->ring().underruns()),p.stream->ring().size());
#endif
        p.stream->stop();
        p.stream.reset();
    }
    p.sfx.reset();p.speech.stop();p.active=false;
}
bool FrontendMusic::playing() const { return impl_->active && !impl_->ending.load() && error().empty(); }
void FrontendMusic::sound(FrontendSound cue) {
    if(!impl_->ending.load())impl_->sfx.play(cue);
}
bool FrontendMusic::sound_active() const {return playing() && impl_->sfx.pending(impl_->output.stats().played_frames);}
bool FrontendMusic::speech(int entry,std::string& error,unsigned variant) {
    if(!playing()){error="frontend audio device is not active";return false;}
    return impl_->speech.play(impl_->root,entry,error,variant);
}
bool FrontendMusic::speech_drained() const {
    auto& p=*impl_;
    return !p.active || !p.output.error().empty() || p.speech.drained(p.output.stats().played_frames);
}
void FrontendMusic::stop_speech(){impl_->speech.stop();}
std::string FrontendMusic::error() const {
    if(!impl_->active) return {};
    return impl_->output.error();
}
}

namespace nfsu::audio {
MenuSong FrontendMusic::now_playing() const {
    if(!impl_->active||!impl_->stream||!stream_error().empty()||
       !impl_->timeline.heard(impl_->output.stats().played_frames))return {"","",""};
    return original_menu_song(impl_->current());
}
}
