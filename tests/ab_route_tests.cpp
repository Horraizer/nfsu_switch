#include "nfsu/ab_route.h"
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace nfsu;
void check(bool b,const char* s){if(!b)throw std::runtime_error(s);}
int main(){
 try {
    AbRoute route;route.context="1:SKYLINE:recovered1:1:540";
    for(unsigned frame=0;frame<180;++frame){
        AbFrame f;f.count=frame%9;f.state=std::to_string(frame)+" sha\n";f.camera=frame*987654321ULL;
        for(unsigned i=0;i<f.count;++i){GamepadFrame in;
            in.time_us=(frame*8+i)*4167;in.sample_time_us=998877665544ULL+frame*16667;
            in.display_frame=frame+1;in.sample_clock_available=true;in.pads[0].connected=true;
            in.pads[0].buttons=(frame+i)&0xffff;in.pads[0].axes[0]=-32768;in.pads[0].axes[1]=32767;
            in.pads[0].has_trigger_pressure=(frame+i)%4!=0;
            in.pads[0].trigger_pressure[0]=(frame+i)%4==1?kAxisMax:0;
            in.pads[0].trigger_pressure[1]=(frame+i)%4==2?12345:0;
            in.pads[0].axes[2]=int(frame)-90;f.inputs[i]=AbInput::pack(in);
        }route.frames.push_back(f);
    }
    std::stringstream saved;route.save(saved);const auto text=saved.str();
    AbRoute loaded;check(loaded.load(saved,route.context),"round trip refused");
    std::stringstream again;loaded.save(again);check(again.str()==text,"round trip changed data");
    for(unsigned f=0;f<180;++f)for(unsigned i=0;i<route.frames[f].count;++i){
        const auto a=route.frames[f].inputs[i].unpack(),b=loaded.frames[f].inputs[i].unpack();
        check(a.time_us==b.time_us && a.sample_time_us==b.sample_time_us && a.display_frame==b.display_frame &&
              a.sample_clock_available==b.sample_clock_available && a.pads[0].buttons==b.pads[0].buttons,"input clocks/buttons differ");
        check(a.pads[0].has_trigger_pressure==b.pads[0].has_trigger_pressure &&
              a.pads[0].trigger_pressure[0]==b.pads[0].trigger_pressure[0] &&
              a.pads[0].trigger_pressure[1]==b.pads[0].trigger_pressure[1],"trigger pressure lost");
        for(unsigned j=0;j<4;++j)check(a.pads[0].axes[j]==b.pads[0].axes[j],"axis changed");
    }
    for(const auto& bad:std::vector<std::string>{text.substr(0,text.size()/2),text+"junk","NFSU_AB_ROUTE_2 \"x\" 6001\n",
        "NFSU_AB_ROUTE_2 \"x\" 1\n9 \"state\" 0\n","NFSU_AB_ROUTE_2 \"x\" 1\n1 \"state\" 0\n1 2 3 1 1 0 99999 0 0 0\n"}){
        std::stringstream in(bad);check(!loaded.load(in,"x"),"malformed accepted");
        check(loaded.frames.size()==180 && loaded.context==route.context,"failure changed old route");
    }
    for(const auto* pedals:{"1 0 32768","1 -1 0","1 0","2 0 0","0 0 65536"}) {
        std::stringstream in;
        in<<"NFSU_AB_ROUTE_2 \"x\" 1\n1 \"state\" 0\n1 2 3 1 1 0 0 0 0 0 "<<pedals<<"\n";
        check(!loaded.load(in,"x"),"malformed trigger data accepted");
    }
    std::stringstream legacy("NFSU_AB_ROUTE_1 \"x\" 1\n1 \"state\" 0\n1 2 3 1 1 0 0 0 0 0\n");
    check(!loaded.load(legacy,"x"),"old route lacks trigger validity");
    QuickRaceOptions quick;quick.mode=QuickRaceMode::circuit;
    quick.seed=quick_race_launch_seed(10,true,false);
    check(quick.seed==quick_race_launch_seed(20,false,true),"AB launch seed changed on replay");
    const auto context=[](const QuickRaceOptions& q,unsigned round=0,RaceType backing=RaceType::circuit) {
        return ab_quick_race_context(q,round,quick_race_type(q.mode,backing));
    };
    for(auto mode:{QuickRaceMode::sprint,QuickRaceMode::drag,QuickRaceMode::lap_knockout,QuickRaceMode::free_run}) {
        auto fresh=quick;fresh.mode=mode;
        auto previous=fresh;previous.laps=5;
        check(context(fresh)==context(previous),"Fixed laps rejected after five-lap Circuit");
        ++previous.traffic;
        check(context(fresh)!=context(previous),"Effective traffic change ignored");
    }
    auto drift=quick;drift.mode=QuickRaceMode::drift;
    auto previous=drift;previous.traffic=0;previous.opponents=0;previous.catch_up=false;
    check(context(drift)==context(previous),"Drift retained traffic or rivals");
    ++previous.laps;
    check(context(drift)!=context(previous),"Drift laps ignored");
    auto practice=quick;practice.mode=QuickRaceMode::free_run;
    previous=practice;previous.opponents=0;previous.catch_up=false;++previous.difficulty;
    check(context(practice)==context(previous),"Free Run retained rival settings");
    previous=practice;++previous.difficulty;
    for(auto type:{RaceType::drag,RaceType::drift})
        check(context(practice,0,type)!=context(previous,0,type),"Free Run handling difficulty ignored");
    previous=practice;previous.traffic=0;
    check(context(practice,0,RaceType::drift)==context(previous,0,RaceType::drift),"Free Run Drift retained traffic");
    auto solo=quick;solo.opponents=0;
    previous=solo;previous.catch_up=false;++previous.difficulty;
    check(context(solo)==context(previous),"Solo Circuit retained rival settings");
    solo.mode=previous.mode=QuickRaceMode::drag;previous.catch_up=solo.catch_up;
    check(context(solo)!=context(previous),"Solo Drag shift timing ignored");
    const auto setup=context(quick);
    for(unsigned i=0;i<9;++i) {
        auto other=quick;
        switch(i) {
        case 0: other.mode=QuickRaceMode::free_run;break;
        case 1: ++other.traffic;break;
        case 2: --other.opponents;break;
        case 3: ++other.laps;break;
        case 4: ++other.difficulty;break;
        case 5: other.catch_up=!quick.catch_up;break;
        case 6: ++other.seed;break;
        case 7: other.m3_gtr=!quick.m3_gtr;break;
        }
        check(setup!=context(other,i==8?1:0),"Quick Race setting missing from route identity");
    }
    const auto baseline=ab_presentation_context(720,false,false,false,false,false);
    for(unsigned i=0;i<6;++i)
        check(baseline!=ab_presentation_context(i==0?1080:720,i==1,i==2,i==3,i==4,i==5),
              "effective presentation setting missing from route identity");
    std::stringstream truncated(text.substr(0,text.size()/2));check(!loaded.load(truncated,route.context),"truncated accepted");
    std::stringstream trailing(text+"junk");check(!loaded.load(trailing,route.context),"trailing accepted");
    std::stringstream wrong(text);check(!loaded.load(wrong,"wrong"),"wrong scene accepted");
    GamepadFrame extra;extra.pads[1].connected=true;bool refused=false;
    try{AbInput::pack(extra);}catch(const std::exception&){refused=true;}check(refused,"extra pad lost silently");
    std::cout<<"PASS AB route: 180 frames, clocks/buttons/axes/pedals preserved, malformed/truncated/context/multipad refusal transactional\n";
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
