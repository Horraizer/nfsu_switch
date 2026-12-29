// Included inside nfsu::audio. MW pvehicle/bmwm3gtre46 points at
// engineaudio/tvr_cerb. All decoding and cycle preparation are load-time.
// Two neighboring, pitch-matched RPM bands crossfade on each GIN layer.
// The UG engine voices are joined by the available human effect slots
// for the fuel cut loop and the two CAR_Sputter players.
struct M3EngineAudio {
    struct Sweep {
        float low=0,high=0;
        std::array<PcmClip,51> bands;
        std::array<float,51> rpm{};

        void decode(const std::vector<std::uint8_t>& b) {
            auto word=[&](std::size_t off) {
                return std::uint32_t(b.at(off))|(std::uint32_t(b.at(off+1))<<8)|
                    (std::uint32_t(b.at(off+2))<<16)|(std::uint32_t(b.at(off+3))<<24);
            };
            const auto cycles=word(20),samples=word(24),rate=word(28);
            const auto first=236+4*(cycles+1);
            if(word(0)!=0x75736e47||word(4)!=0x3032||word(16)!=50||rate!=24000||
               cycles<5||cycles>300||samples>200000||b.size()!=first+19*((samples+31)/32))
                throw std::runtime_error("unsupported Ginsu sweep");
            std::memcpy(&low,b.data()+8,4);std::memcpy(&high,b.data()+12,4);
            // EA-XAS v0. Each block stores two signed 12-bit histories
            // followed by 30 high-nibble-first ADPCM differences.
            std::vector<std::int16_t> pcm;
            pcm.reserve(samples+31);
            for(std::size_t pos=first;pos<b.size();pos+=19) {
                const auto header=word(pos);
                const unsigned mode=header&15,shift=(header>>16)&15;
                constexpr int a[]={0,240,460,392},c[]={0,0,-208,-220};
                if(mode>3)throw std::runtime_error("invalid Ginsu predictor");
                int previous=std::int16_t(header&65520),last=std::int16_t((header>>16)&65520);
                pcm.push_back(std::int16_t(previous));pcm.push_back(std::int16_t(last));
                for(unsigned i=0;i<30;++i) {
                    const unsigned bits=(b[pos+4+i/2]>>((i&1)?0:4))&15;
                    const int delta=std::int16_t(bits<<12)>>shift;
                    const int next=std::clamp((delta*256+a[mode]*last+c[mode]*previous)/256,-32768,32767);
                    pcm.push_back(std::int16_t(next));previous=last;last=next;
                }
            }
            // The RPM map descends for engine braking. Both sets of grain
            // boundaries advance in sample order. Keep three whole cycles,
            // blending the fourth into the first across the loop seam.
            std::vector<std::uint32_t> marks;
            for(unsigned i=0;i<=cycles;++i) {
                const auto at=word(236+4*i);
                if(at>=samples||(i&&at<=marks.back()))throw std::runtime_error("invalid Ginsu cycle");
                marks.push_back(at);
            }
            for(unsigned j=0;j<bands.size();++j) {
                const auto sample=word(32+j*4);
                const int at=int(std::lower_bound(marks.begin(),marks.end(),sample)-marks.begin());
                const auto index=unsigned(std::clamp(at-2,0,int(cycles)-4));
                const auto start=marks[index],end=marks[index+3];
                const auto n=marks[index+1]-start,m=marks[index+4]-end;
                auto& clip=bands[j];
                clip.rate=rate;clip.channels=1;clip.loop_end=end-start;
                clip.pcm.assign(pcm.begin()+start,pcm.begin()+end);
                for(unsigned i=0;i<n;++i) {
                    const float u=float(i)/float(n);
                    const auto tail=pcm[end+std::min(unsigned(u*float(m)),m-1)];
                    clip.pcm[i]=std::int16_t(u*float(clip.pcm[i])+(1.F-u)*float(tail));
                }
                rpm[j]=360.F*float(rate)/float(end-start);
            }
        }
    };
    Sweep power,coast;
    std::array<PcmClip,8> loops;
    PcmClip whine;
    std::array<PcmClip,12> sweets;
    std::array<const PcmClip*,8> playing{};
    static constexpr unsigned limiter=95,crackle=96,sputter=97;
    int gear=0;
    unsigned releases=0;
    bool loaded_pedal=false;
    float throttle=0,cut=0;

    // The PS2 donor keeps its EE bank and both GINs. Only the two SPU
    // ADPCM banks are expanded to PCM by builder/mwps_audio.py.
    static constexpr std::size_t ps2_bytes=112984+97472+40045+52980+111072;

    static std::shared_ptr<M3EngineAudio> try_load(const std::filesystem::path& root) noexcept {
        try {
            std::ifstream f(root/"Addons"/"M3GTR.audio.bin",std::ios::binary|std::ios::ate);
            if(!f)return {};
            const auto size=f.tellg();
            const bool ps2=size==std::streamoff(ps2_bytes);
            if(!ps2&&size!=std::streamoff(kM3AudioBytes))return {};
            f.seekg(0);
            auto result=std::make_shared<M3EngineAudio>();
            result->load(f,ps2);
            return result;
        }catch(const std::exception&){
            // Never publish partially decoded voices. The caller will load
            // the normal UG banks even if a local conversion is damaged.
            return {};
        }
    }

    void load(std::ifstream& f,bool ps2) {
        std::vector<std::uint8_t> audio(ps2?ps2_bytes:kM3AudioBytes);
        const char* expected=ps2
            ? "7EE6868ADAC986D20FCA6B7E8541DC4AC7D79D29269EE4CADC9E88E915A36E4B"
            : "E5F297A36BB368DDAC11FB2A3F3933459E595C64F09AEC0DAE5E6C659CDE861C";
        if(!f.read(reinterpret_cast<char*>(audio.data()),std::streamsize(audio.size()))||
           sha256_hex(sha256(audio.data(),audio.size()))!=expected)
            throw std::runtime_error("invalid M3 engine audio");
        auto next=audio.cbegin();
        const auto take=[&](std::size_t size) {
            if(size>std::size_t(audio.cend()-next))throw std::runtime_error("short M3 audio");
            const auto pos=next;next+=std::ptrdiff_t(size);
            return std::vector<std::uint8_t>(pos,next);
        };
        auto b=take(ps2?112984:111960);auto bank=parse_abk(b);
        // Both donors bind sample 8 to the fuel cut. The PS2 player
        // table also has an empty entry before it, so use sample IDs.
        for(unsigned i=0;i<loops.size();++i)loops[i]=decode_clip(b,bank,i+1);
        power.decode(take(97472));coast.decode(take(40045));
        b=take(ps2?52980:21236);whine=decode_clip(b,parse_abk(b),1);
        b=take(ps2?111072:35168);bank=parse_abk(b);
        if(next!=audio.cend())throw std::runtime_error("trailing M3 audio");
        // SWTN_CAR_66_MB has two modules. CAR_SWTN uses shift
        // selectors 0/1. CAR_Sputter shares table 0x958 (PC) or 0xa18 (PS2).
        for(unsigned i=0;i<sweets.size();++i)sweets[i]=decode_clip(b,bank,i+1);
    }

    std::size_t resident_bytes() const noexcept {
        std::size_t size=sizeof(*this);
        for(const auto* s:{&power,&coast})for(const auto& clip:s->bands)size+=2*clip.pcm.capacity();
        for(const auto& clip:loops)size+=2*clip.pcm.capacity();
        size+=2*whine.pcm.capacity();
        for(const auto& clip:sweets)size+=2*clip.pcm.capacity();
        return size;
    }

    void reset(Mixer& mixer) noexcept {
        for(auto slot:{limiter,crackle,sputter})mixer.stop(slot);
        playing.fill(nullptr);gear=0;throttle=0;cut=0;releases=0;loaded_pedal=false;
    }

    static float sputter_level(float rpm) noexcept {
        // Original CAR_Sputter gain curve at 0xb20, input 0..10000 RPM.
        constexpr float levels[]={0,0,0,0,0,0,939,2351,4016,5638,7536,9420,
            11441,13612,15914,18166,20316,22452,24372,26015,27408,28633,
            29650,30470,31236,31695,32155,32461,32767,32920};
        const float index=std::clamp(rpm,0.F,10000.F)*29.F/10000.F;
        const unsigned i=std::min(28U,unsigned(index));
        return std::min(1.F,(levels[i]+(index-float(i))*(levels[i+1]-levels[i]))/32767.F);
    }

    void update(const RaceAudioSnapshot& input,Mixer& mixer,int category,int shift_category,std::uint16_t pan) {
        const float rpm=float(finite_clamp(input.rpm,800,9500));
        const float speed=float(finite_clamp(std::abs(input.speed_mps),0,150));
        const float request=float(finite_clamp(input.throttle,0,1));
        throttle+=std::clamp(request-throttle,-.10F,.25F);
        // The pedal can stay fully pressed through every fuel cut on the
        // grid. Use the engine state, including the neutral gear cutoff,
        // without driving the overrun trigger from the limiter pulses.
        cut=input.engine_cutoff?1.F:std::max(0.F,cut-.5F);
        const float drive=throttle*(1.F-.70F*cut);
        const float release=1.F-throttle;
        const auto gain=[](float level,int volume) {
            return RaceAudioMix::engine_output(unsigned(std::clamp(level,0.F,32767.F)*29204.F/32768.F),volume);
        };
        // Match the UG engine bus on the same idle and full-load RPM trace.
        // Only the local V8 needs a level lift above idle.
        const float trim=.85F+1.55F*std::clamp((rpm-850.F)/2500.F,0.F,1.F);
        const auto voice=[&](unsigned i,const PcmClip& clip,float pitch,float volume) {
            const unsigned slot=i==7?limiter:(i<4?i:i+8);
            const auto p=unsigned(std::clamp(pitch,.25F,4.F)*65536.F);
            const auto g=unsigned(std::min(32767.F,trim*float(gain(volume,category))));
            if(playing[i]!=&clip||!mixer.active(slot)) {
                if(!mixer.play(slot,&clip,true,g,p,true))throw std::runtime_error("M3 engine voice unavailable");
                playing[i]=&clip;
            }else mixer.control(slot,g,p);
            mixer.pan(slot,pan);
        };
        const auto ramp=[](float x){return std::clamp(x,0.F,1.F);};
        const auto sweep=[&](const Sweep& s,unsigned base,float volume) {
            const float index=50*ramp((rpm-s.low)/(s.high-s.low));
            const auto left=std::min(unsigned(index),49U);
            for(unsigned j=left;j<=left+1;++j) {
                const float mix=std::sqrt(ramp(1.F-std::abs(index-float(j))));
                voice(base+(j&1),s.bands[j],rpm/s.rpm[j],mix*volume);
            }
        };
        // Use the original source levels, with UG master, camera and
        // category controls. Blend to the sweeps above their lower limits.
        const float accel=ramp((rpm-1500.F)/1300.F),decel=ramp((rpm-2079.F)/1300.F);
        sweep(power,0,25500*drive*accel);
        sweep(coast,2,20000*release*decel);
        // Denominators used by the bank pitch nodes at 0x2038..0x22c8.
        constexpr float keys[]={1500,2880,3360,6240};
        const unsigned low=rpm<keys[1]?0U:rpm<keys[2]?1U:2U;
        const float t=ramp((rpm-keys[low])/(keys[low+1]-keys[low]));
        const bool lifting=throttle<.5F;
        const float level=24500*drive*(1-.5F*accel)+18000*release*(1-.8F*decel);
        for(unsigned j=low;j<=low+1;++j) {
            const unsigned id=lifting&&j?j+3:j;
            const float source=id==6?6540.F:keys[j];
            voice(4+(j&1),loops[id],rpm/source,std::sqrt(j==low?1-t:t)*level);
        }
        // CAR_WHINE_00 is a loop, not a continuous tone at standstill.
        voice(6,whine,rpm/3200.F,17000*ramp(speed/12.F)*(.55F+.45F*drive));
        if(cut>0.F)voice(7,loops[7],rpm/6540.F,18000.F*cut);
        else if(playing[7]) {
            // Let the gain ramp finish before freeing the looping voice.
            mixer.control(limiter,0,unsigned(rpm/6540.F*65536.F));
            playing[7]=nullptr;
        }else if(mixer.active(limiter))mixer.stop(limiter);
        const auto play=[&](unsigned slot,unsigned index,float level,int bus) {
            mixer.play(slot,&sweets[index],false,gain(level,bus),65536,true);
            mixer.pan(slot,pan);
        };
        // MW 4EC5C1 and 4EC794 select 0/1 for the shift sweeteners.
        if(gear>=2&&input.gear>=2&&gear!=input.gear)
            play(15,input.gear>gear?1U:0U,25000,shift_category);
        // MW 4ED3E6..4ED453 passes RPM, pedal and Vol_Sputters to the
        // shared bank. Adapt a lift edge to the two original player groups.
        // Alternate the 20/21 table entries (samples 11/12) and vary the
        // short transient locally, leaving the race random streams alone.
        if(request>.5F)loaded_pedal=true;
        if(loaded_pedal&&request<.29F) {
            loaded_pedal=false;
            const float volume=32000.F*sputter_level(rpm);
            if(volume>0.F&&!input.engine_cutoff) {
                play(sputter,10+(releases&1U),volume,category);
                constexpr unsigned hits[]={6,3,7,4,8,5};
                play(crackle,hits[releases%6],volume*.55F,category);
                ++releases;
            }
        }
        gear=input.gear;
    }
};
