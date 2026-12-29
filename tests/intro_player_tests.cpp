#include "nfsu/intro_movie.h"
#include "nfsu/audio_output.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
namespace {
unsigned starts=0,stops=0;
unsigned frozen_polls=0;
bool refuse_output=false,lose_output=false;
unsigned clock_step=100;
std::uint64_t observed_clock=0;
std::vector<std::int16_t> rendered;
void require(bool b,const char* why){if(!b)throw std::runtime_error(why);}
}
// Deterministic zero-latency device. It exercises the very same player and
// resampler as the production outputs, without requiring a desktop speaker.
namespace nfsu::audio {
struct Output::Impl {Render render;mutable std::uint64_t clock=0;bool active=false;mutable std::string error;};
Output::Output():impl_(std::make_unique<Impl>()){}
Output::~Output(){stop();}
bool Output::start(Render render,std::string& error) {
    if(refuse_output){error="port busy";return false;}
    impl_->render=std::move(render);impl_->active=true;++starts;return true;}
void Output::stop(){if(impl_->active){impl_->active=false;++stops;}}
std::string Output::error() const{return lose_output?"port lost":impl_->error;}
Output::Stats Output::stats() const noexcept {
    std::array<std::int16_t,1600> pcm{};
    try {impl_->render(pcm.data(),clock_step);rendered.insert(rendered.end(),pcm.begin(),pcm.begin()+clock_step*2);}
    catch(const std::exception& e){impl_->error=e.what();}
    if(frozen_polls) --frozen_polls; else impl_->clock+=clock_step;observed_clock=impl_->clock;Stats s;s.played_frames=impl_->clock;return s;
}
}
namespace {
void display_geometry() {
    for(unsigned source_h:{256U,512U}) {
        nfsu::MovieFrame f;f.width=512;f.height=source_h;
        f.display_width=640;f.display_height=480;
        f.rgba.assign(std::size_t(f.width)*f.height*4,255);
        for(unsigned y=0;y<f.height;++y)for(unsigned x=0;x<f.width;++x){
            auto* q=f.rgba.data()+(std::size_t(y)*f.width+x)*4;
            q[0]=static_cast<std::uint8_t>(x%251+1);
            q[1]=static_cast<std::uint8_t>(y%251+1);
        }
        // Different encoded aspects must yield the same original display
        // rectangle. Padded stride models framebufferBegin's byte pitch.
        for(const auto dims:{std::array<unsigned,6>{1280,720,160,0,960,720},
                             std::array<unsigned,6>{640,480,0,0,640,480},
                             std::array<unsigned,6>{720,1280,0,370,720,540},
                             std::array<unsigned,6>{1279,719,160,0,958,719}}) {
            const unsigned w=dims[0],h=dims[1],left=dims[2],top=dims[3],dw=dims[4],dh=dims[5];
            const std::size_t stride=w*4+28;
            std::vector<std::uint8_t> dest(stride*h+32,23);
            nfsu::blit_movie(f,dest.data()+16,w,h,stride);
            for(unsigned y=0;y<h;++y) {
                for(unsigned x=0;x<w;++x) {
                    const auto* q=dest.data()+16+y*stride+x*4;
                    const bool inside=x>=left&&x<left+dw&&y>=top&&y<top+dh;
                    require(q[3]==255,"display alpha");
                    if(inside) {
                        const auto axis=[](unsigned n,unsigned source,unsigned target) {
                            return std::clamp((n+.5)*source/target-.5,0.,double(source-1));
                        };
                        const double sx=axis(x-left,f.width,dw),sy=axis(y-top,f.height,dh);
                        const unsigned x0=unsigned(sx),y0=unsigned(sy);
                        const unsigned x1=std::min(x0+1,f.width-1),y1=std::min(y0+1,f.height-1);
                        const auto get=[&](unsigned px,unsigned py,unsigned c) {
                            return f.rgba[(std::size_t(py)*f.width+px)*4+c];
                        };
                        for(unsigned c=0;c<4;++c) {
                            const double u=get(x0,y0,c)+(sx-x0)*(get(x1,y0,c)-get(x0,y0,c));
                            const double l=get(x0,y1,c)+(sx-x0)*(get(x1,y1,c)-get(x0,y1,c));
                            require(std::abs(q[c]-std::lround(u+(sy-y0)*(l-u)))<=1,"display filtered source mapping");
                        }
                    } else require(q[0]==0&&q[1]==0&&q[2]==0,"display black bars");
                }
                for(std::size_t i=w*4;i<stride;++i)require(dest[16+y*stride+i]==23,"display stride padding");
            }
            for(unsigned i=0;i<16;++i)require(dest[i]==23&&dest[dest.size()-1-i]==23,"display outer bounds");
        }
        f.display_height=0;bool failed=false;
        std::array<std::uint8_t,4> dest{};
        try{nfsu::blit_movie(f,dest.data(),1,1,4);}catch(const std::exception&){failed=true;}
        require(failed,"incomplete display metadata accepted");
    }
}
using Bytes=std::vector<std::uint8_t>;
void u32(Bytes& b,unsigned v){for(unsigned i=0;i<4;++i)b.push_back(static_cast<std::uint8_t>(v>>(8*i)));}
void append(Bytes& b,const char* tag,const Bytes& payload){b.insert(b.end(),tag,tag+4);u32(b,unsigned(payload.size()+8));b.insert(b.end(),payload.begin(),payload.end());}
Bytes video(int dc=0) {
    Bytes h(16,0);h[6]=33;h[8]=h[10]=16;h[13]=1;
    std::vector<unsigned> bits;
    for(unsigned j=0;j<6;++j){for(int i=7;i>=0;--i)bits.push_back((unsigned(dc)>>i)&1);bits.push_back(1);bits.push_back(0);}
    while(bits.size()%16)bits.push_back(0);
    Bytes payload(bits.size()/8,0);
    for(std::size_t i=0;i<bits.size();++i)payload[(i/8)^1U]|=static_cast<std::uint8_t>(bits[i]<<(7-i%8));
    h.insert(h.end(),payload.begin(),payload.end());return h;
}
Bytes header(unsigned rate=44100,unsigned frames=28) {
    return {'P','T',0,0,253,128,1,2,130,1,2,132,3,
        static_cast<std::uint8_t>(rate>>16),static_cast<std::uint8_t>(rate>>8),static_cast<std::uint8_t>(rate),
        133,3,static_cast<std::uint8_t>(frames>>16),static_cast<std::uint8_t>(frames>>8),static_cast<std::uint8_t>(frames),255};
}
Bytes sound() {
    Bytes b;u32(b,28);u32(b,0);u32(b,61);
    for(unsigned ch=0;ch<2;++ch){b.insert(b.end(),{238,0,0,0,0});
        for(int i=0;i<28;++i){const auto s=static_cast<unsigned short>((ch?-1:1)*i*100);b.push_back(static_cast<std::uint8_t>(s>>8));b.push_back(static_cast<std::uint8_t>(s));}}
    return b;
}
Bytes fixture(int dc=0){Bytes b;append(b,"MADk",video(dc));append(b,"SCHl",header());append(b,"SCDl",sound());append(b,"SCEl",{});return b;}
void write(const std::filesystem::path& p,const Bytes& b){std::ofstream f(p,std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),std::streamsize(b.size()));require(bool(f),"fixture write");}
void rejects(const std::filesystem::path& path,const Bytes& b,bool audio=false) {
    write(path,b);bool failed=false;
    try {nfsu::MovieReader m(path.string());nfsu::MovieFrame f;
        if(audio){std::vector<std::int16_t> pcm;while(m.next_audio(pcm)){};}else{while(m.next_video(f)){};}}
    catch(const std::exception&){failed=true;}
    require(failed,"corrupt movie accepted");
}
// Stop after the first authentic frame. The fake output above exercises
// audio decoding and timing without sending samples to a physical device.
void edition_movies(const std::string& root,bool gamecube) {
    using namespace nfsu;
    unsigned shown=0,omitted=0,played=0;
    const auto poll=[&] {return shown?IntroControl::skip:IntroControl::continue_playback;};
    const auto present=[&](const MovieFrame& f){
        require(f.display_width==640 && f.display_height==480 && !f.yuv.empty(),"missing movie frame");
        ++shown;
    };
    const auto verify=[&](const IntroResult& result,bool absent,const char* name){
        if(!result.error.empty())throw std::runtime_error(std::string(name)+" "+result.error);
        require(result.outcome==IntroOutcome::skipped && starts==stops && !result.movies_completed,name);
        require(shown==(absent?0U:1U),name);
        require(rendered.empty()==absent,name);
        if(absent)++omitted;else ++played;
        rendered.clear();shown=0;
    };
    verify(play_original_intro(root,poll,present),false,"boot");
    verify(play_underground_prologue(root,poll,present),false,"prologue");
    verify(play_underground_epilogue(root,poll,present),false,"epilogue");
    for(const char* name:{"02_FAN_e.mad","04_GUM_s.mad","05_ENG.mad","06_SAM.mad","07_GOD.mad",
                          "08_EDD.mad","09_GBE.mad","11_PNK.mad","12_BUD.mad","13_KIT.mad",
                          "14_MUT.mad","15_DIK.mad","16_RES.mad","17_MET.mad","19_FIN.mad",
                          "drift.mad","e3_title.mad","eng_drag.mad","PSA.mad"})
        verify(play_career_movie(root,name,poll,present),false,name);
    for(const char* name:{"04_GUM_e.mad","NASCAR.mad","THX_logo.mad"})
        verify(play_career_movie(root,name,poll,present),gamecube,name);
    require(play_career_movie(root,"missing.mad",poll,present).outcome==IntroOutcome::error,
            "other missing movie accepted");
    std::printf("PASS boot and career movie selection, %u decoded, %u absent\n",played,omitted);
}
}
int main(int argc,char** argv) {
    if(argc>1) {
        try {
            require(argc==4 && std::string(argv[2])=="--edition","expected ROOT --edition pc|ps|gc|xb");
            const std::string edition=argv[3];
            require(edition=="pc"||edition=="ps"||edition=="gc"||edition=="xb","unknown edition");
            edition_movies(argv[1],edition=="gc");return 0;
        } catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
    }
    const auto stamp=std::chrono::high_resolution_clock::now().time_since_epoch().count();
#ifdef _WIN32
    const auto pid=_getpid();
#else
    const auto pid=getpid();
#endif
    const auto dir=std::filesystem::temp_directory_path()/("nfsu-intro-"+std::to_string(pid)+"-"+std::to_string(stamp));
    try {
        display_geometry();
        std::filesystem::create_directories(dir/"Movies");
        const auto path=dir/"movie.mad";
        const auto original=fixture();write(path,original);
        { nfsu::MovieReader m(path.string());nfsu::MovieFrame f;
        require(m.next_video(f)&&f.width==16&&f.height==16&&f.timestamp_ms==0&&f.duration_ms==33,"frame metadata");
        for(auto v:f.yuv)require(v==128,"DC transform");
        require(!m.next_video(f),"video end");
        std::vector<std::int16_t> pcm;require(m.next_audio(pcm)&&pcm.size()==56,"audio decode");
        for(unsigned i=0;i<28;++i)require(pcm[i*2]==int(i)*100&&pcm[i*2+1]==-int(i)*100,"PCM reset");
        require(!m.next_audio(pcm),"audio end");
        std::vector<std::uint8_t> dest(32*32*4+32,23);nfsu::blit_movie(f,dest.data()+16,32,32,128);
        for(unsigned i=0;i<16;++i)require(dest[i]==23&&dest[dest.size()-1-i]==23,"blit bounds");
        require(dest[16+3]==255,"blit alpha"); }
        // Authenticated retail duration is a full fixed-point dword. Its
        // low word must survive parsing and cumulative scheduling.
        Bytes precise;auto v=video();v[4]=0xE0;v[5]=0x5D;v[6]=0x21;v[7]=0;
        for(unsigned i=0;i<2426;++i){append(precise,"MADk",v);if(!i)append(precise,"SCHl",header());}
        append(precise,"SCDl",sound());append(precise,"SCEl",{});
        write(path,precise);
        {nfsu::MovieReader m(path.string());nfsu::MovieFrame f;unsigned i=0;
         while(m.next_video(f)){
             require(f.duration_units==2186720&&f.timestamp_units==std::uint64_t(i)*2186720,"fractional/cumulative MAD timebase");
             require(f.timestamp_ms==std::uint64_t(i)*2186720/65535,"diagnostic timestamp conversion");++i;
         }
         require(i==2426,"long fractional timeline count");}
        auto bad=original;bad[4]=7;rejects(path,bad);
        bad=original;bad.resize(25);rejects(path,bad);
        bad=original;bad[16]=255;rejects(path,bad);
        bad=original;bad[0]='X';rejects(path,bad);
        bad=original;bad[24]=bad[25]=0;rejects(path,bad);
        bad=original;bad.resize(bad.size()-9);rejects(path,bad,true);
        for(const char* name:{"na_boot.mad","PSA.mad","e3_title.mad"})write(dir/"Movies"/name,fixture());
        const auto normal=[] {return nfsu::IntroControl::continue_playback;};
        const auto noop=[](const nfsu::MovieFrame&){};
        auto r=nfsu::play_original_intro(dir.string(),[]{return nfsu::IntroControl::skip;},noop);
        require(r.outcome==nfsu::IntroOutcome::skipped&&starts==0,"initial skip");
        r=nfsu::play_original_intro(dir.string(),[]{return nfsu::IntroControl::quit;},noop);
        require(r.outcome==nfsu::IntroOutcome::quit&&starts==0,"initial quit");
        unsigned shown=0;rendered.clear();
        r=nfsu::play_original_intro(dir.string(),normal,[&](const nfsu::MovieFrame& f){require(f.display_width==640&&f.display_height==480,"original display metadata");++shown;});
        require(r.outcome==nfsu::IntroOutcome::completed&&r.movies_completed==3&&shown==3&&starts==3&&stops==3,"sequence completion/output cleanup");
        require(rendered.size()>=62,"rendered audio missing");
        for(unsigned i=0;i<31;++i){const unsigned phase=i*44100;const unsigned sample=std::min(27U,phase/48000);const unsigned next=std::min(27U,sample+1);const int expected=int((sample*100ULL*(48000-phase%48000)+next*100ULL*(phase%48000))/48000);require(rendered[i*2]==expected&&rendered[i*2+1]==-expected,"44.1kHz resampling");}
        // Drive presentation with the actual fake-device sample position,
        // including non-integral deadlines. This rejects 33ms/highword-only
        // pacing and compares every presentation deadline to its source PTS.
        Bytes timed;for(unsigned i=0;i<30;++i){append(timed,"MADk",v);if(!i)append(timed,"SCHl",header());}
        append(timed,"SCDl",sound());append(timed,"SCEl",{});
        for(const char* name:{"na_boot.mad","PSA.mad","e3_title.mad"})write(dir/"Movies"/name,timed);
        unsigned index=0;clock_step=800;
        r=nfsu::play_original_intro(dir.string(),normal,[&](const nfsu::MovieFrame& f){
            const auto expected=std::uint64_t(index%30)*2186720;
            require(f.timestamp_units==expected,"scheduled source timestamp");
            const auto due=(expected*48+65534)/65535;
            require(observed_clock>=due&&observed_clock<=due+clock_step,"fractional audio-clock presentation deadline");++index;
        });
        if(r.outcome!=nfsu::IntroOutcome::completed)std::fprintf(stderr,"timing error: %s index=%u\n",r.error.c_str(),index);
        require(r.outcome==nfsu::IntroOutcome::completed&&index==90&&starts==stops,"fractional clocked completion");
        clock_step=100;
        for(const char* name:{"na_boot.mad","PSA.mad","e3_title.mad"})write(dir/"Movies"/name,fixture());
        bool suspended=false;frozen_polls=2;
        r=nfsu::play_original_intro(dir.string(),[&]{
            if(!suspended && starts>3){suspended=true;std::this_thread::sleep_for(std::chrono::milliseconds(2100));}
            return nfsu::IntroControl::continue_playback;
        },noop);
        require(r.outcome==nfsu::IntroOutcome::completed&&starts==stops,"resume after suspended wall time");
        shown=0;r=nfsu::play_original_intro(dir.string(),[&]{return shown?nfsu::IntroControl::skip:nfsu::IntroControl::continue_playback;},[&](const nfsu::MovieFrame&){++shown;});
        require(r.outcome==nfsu::IntroOutcome::skipped&&starts==stops,"active skip cleanup");
        r=nfsu::play_original_intro(dir.string(),normal,[](const nfsu::MovieFrame&){throw std::runtime_error("presentation failed");});
        require(r.outcome==nfsu::IntroOutcome::error&&starts==stops,"presentation error cleanup");
        r=nfsu::play_original_intro((dir/"absent").string(),normal,noop);
        require(r.outcome==nfsu::IntroOutcome::error&&starts==stops,"missing media cleanup");
        write(dir/"Movies"/"01_DAY.mad",timed);
        for(bool refuse:{true,false}) {
            refuse_output=refuse;lose_output=!refuse;
            shown=0;suspended=false;std::uint64_t next_ms=0;
            r=nfsu::play_underground_prologue(dir.string(),[&] {
                if(shown==1&&!suspended) {
                    suspended=true;
                    std::this_thread::sleep_for(std::chrono::milliseconds(550));
                }
                return shown>=2?nfsu::IntroControl::skip:normal();
            },[&](const nfsu::MovieFrame& f){++shown;next_ms=f.timestamp_ms;});
            require(r.outcome==nfsu::IntroOutcome::skipped&&shown==2&&suspended&&next_ms<500&&starts==stops,
                    "silent movie excludes suspended poll time after device refusal or loss");
        }
        refuse_output=lose_output=false;
        write(dir/"Movies"/"01_DAY.mad",fixture(7));
        shown=0;
        r=nfsu::play_underground_prologue(dir.string(),normal,[&](const nfsu::MovieFrame& f){
            require(f.display_width==640&&f.display_height==480,"prologue display geometry");++shown;
        });
        require(r.outcome==nfsu::IntroOutcome::completed&&r.movies_completed==1&&shown==1&&starts==stops,"UG0 prologue only, complete and release audio");
        for(bool refuse:{true,false}) {
            refuse_output=refuse;lose_output=!refuse;
            shown=0;
            r=nfsu::play_underground_prologue(dir.string(),normal,[&](const nfsu::MovieFrame&){++shown;});
            require(r.outcome==nfsu::IntroOutcome::completed&&shown==1&&starts==stops,"video continues after output failure");
            r=nfsu::play_underground_prologue(dir.string(),[&]{return shown==2?nfsu::IntroControl::quit:normal();},[&](const nfsu::MovieFrame&){++shown;});
            require(r.outcome==nfsu::IntroOutcome::quit&&starts==stops,"silent playback honors quit");
        }
        refuse_output=true;lose_output=false;
        auto malformed=fixture();
        // SCDl has a valid outer size but cannot satisfy the declared count.
        const auto bad_count=malformed.size()-sound().size()-8;
        malformed[bad_count]=27;
        write(dir/"Movies"/"01_DAY.mad",malformed);
        r=nfsu::play_underground_prologue(dir.string(),normal,noop);
        require(r.outcome==nfsu::IntroOutcome::error&&starts==stops,"silent mode preserves audio decode errors");
        write(dir/"Movies"/"01_DAY.mad",fixture());
        refuse_output=lose_output=false;
        const auto before=starts;
        r=nfsu::play_underground_prologue(dir.string(),[]{return nfsu::IntroControl::skip;},noop);
        require(r.outcome==nfsu::IntroOutcome::skipped&&starts==before,"prologue skip does not start audio");
        // Only the actual fresh-career filename exists: a wrong suffix or
        // accidentally replaying the prologue must fail this sequence.
        std::filesystem::remove(dir/"Movies"/"01_DAY.mad");
        write(dir/"Movies"/"02_FAN_s.mad",fixture(11));
        shown=0;r=nfsu::play_underground_epilogue(dir.string(),normal,[&](const nfsu::MovieFrame& f){
            require(f.display_width==640&&f.display_height==480,"epilogue display geometry");++shown;
        });
        require(r.outcome==nfsu::IntroOutcome::completed&&r.movies_completed==1&&shown==1&&starts==stops,"UG0 epilogue filename and cleanup");
        shown=0;r=nfsu::play_underground_epilogue(dir.string(),[&]{return shown?nfsu::IntroControl::skip:nfsu::IntroControl::continue_playback;},[&](const nfsu::MovieFrame&){++shown;});
        require(r.outcome==nfsu::IntroOutcome::skipped&&starts==stops,"epilogue active skip cleanup");
        for(const char* name:{"02_FAN_e.mad","04_GUM_s.mad"}) {
            write(dir/"Movies"/name,fixture(13));shown=0;
            r=nfsu::play_career_movie(dir.string(),name,normal,[&](const nfsu::MovieFrame&){++shown;});
            require(r.outcome==nfsu::IntroOutcome::completed&&r.movies_completed==1&&shown==1&&starts==stops,"career movie complete and output released");
            shown=0;r=nfsu::play_career_movie(dir.string(),name,[&]{return shown?nfsu::IntroControl::skip:nfsu::IntroControl::continue_playback;},[&](const nfsu::MovieFrame&){++shown;});
            require(r.outcome==nfsu::IntroOutcome::skipped&&starts==stops,"career movie active skip releases output");
            shown=0;r=nfsu::play_career_movie(dir.string(),name,[&]{return shown?nfsu::IntroControl::quit:nfsu::IntroControl::continue_playback;},[&](const nfsu::MovieFrame&){++shown;});
            require(r.outcome==nfsu::IntroOutcome::quit&&starts==stops,"career movie quit is not completion");
        }
        for(const char* name:{"04_GUM_e.mad","NASCAR.mad","THX_logo.mad"}) {
            r=nfsu::play_career_movie(dir.string(),name,normal,noop);
            require(r.outcome==nfsu::IntroOutcome::error && starts==stops,"unverified edition omitted a movie");
        }
        r=nfsu::play_career_movie(dir.string(),"../movie.mad",normal,noop);
        require(r.outcome==nfsu::IntroOutcome::error&&starts==stops,"career movie basename remains inside Movies");
        std::filesystem::remove_all(dir);std::puts("PASS intro decoder/player lifecycle");return 0;
    } catch(const std::exception& e){std::filesystem::remove_all(dir);std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}
