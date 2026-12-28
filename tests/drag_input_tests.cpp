#include "drag_input.h"
#include "gyro_steering.h"
#include "full_race_controller.h"
#include "local_race_input.h"
#include "nfsu/drive_controls.h"
#include <cmath>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
std::vector<HidNpadCommonState> history;
std::size_t requested=0;
u32 read_style=0;
struct MotionSource {
    HidSixAxisSensorState state{};
    bool running=false;
};
std::array<MotionSource,4> motion;
void tilt(unsigned index,u64 sample,float turns,float ax,float ay,float az=0.F) {
    auto& state=motion[index].state;
    state.sampling_number=sample;state.angle.z=turns;
    state.attributes=HidSixAxisSensorAttribute_IsConnected;
    state.acceleration={ax,ay,az};
}
HidNpadIdType read_id=HidNpadIdType_No1;
constexpr u64 up=1ULL<<7; // Npad R (mapping verified below by behavior).
constexpr u64 down=1ULL<<6; // Npad L.
constexpr u64 nos=1ULL; // Npad A.
constexpr u64 gas=1ULL<<9; // Npad ZR.
constexpr u64 left=1ULL<<12,right=1ULL<<14; // Npad D-pad.
void check(bool p,const char* why){if(!p)throw std::runtime_error(why);}
std::size_t read(HidNpadIdType id,HidNpadCommonState* out,std::size_t n,u32 style) {
    requested=n;read_style=style;read_id=id;
    n=std::min(n,history.size());std::copy_n(history.begin(),n,out);return n;
}
void states(std::initializer_list<std::pair<u64,u64>> list) {
    history.clear();for(auto [number,buttons]:list){HidNpadCommonState s;s.sampling_number=number;s.buttons=buttons;history.push_back(s);}
}
void stick_states(std::initializer_list<std::pair<u64,std::int32_t>> list,u64 buttons=0) {
    history.clear();for(auto [number,y]:list){HidNpadCommonState s;s.sampling_number=number;s.buttons=buttons;s.analog_stick_r.y=y;history.push_back(s);}
}
void lane_states(std::initializer_list<std::pair<u64,std::int32_t>> list,u64 buttons=0) {
    history.clear();for(auto [number,x]:list){HidNpadCommonState s;s.sampling_number=number;s.buttons=buttons;s.analog_stick_l.x=x;history.push_back(s);}
}
struct Rig {
    DragPadInput input;
    nfsu::DriveControls controls;
    PadState pad;
    std::uint64_t tick=0;
    Rig() {
        std::string error;
        check(controls.configure(nfsu::default_drag_controls_config(),error),"drag bindings");
        states({{1,0}});input.poll(pad);check(step()==nfsu::VehicleShift::none,"connect baseline");
    }
    nfsu::VehicleShift step() {
        auto f=input.take(tick++);controls.update(f);
        return controls.step(20,nfsu::kVehicleGearFirst,nfsu::VehicleGearbox::manual).shift;
    }
    void stick(u64 number,std::int32_t y,bool discard=false) {
        pad.sticks[1].y=y;stick_states({{number,y}},pad.buttons_cur);input.poll(pad,discard);
    }
    int lane_mode=0;
    int lane() {
        for(auto event:controls.update_drag_lane(input.take(tick++))) {
            if(event==nfsu::DragLaneEvent::left)lane_mode=-1;
            if(event==nfsu::DragLaneEvent::right)lane_mode=1;
            if(event==nfsu::DragLaneEvent::release)lane_mode=0;
        }
        return lane_mode;
    }
};
}
Result hidGetSixAxisSensorHandles(HidSixAxisSensorHandle* handles,s32 count,HidNpadIdType id,HidNpadStyleTag) {
    if(id>HidNpadIdType_No2)return 1;
    for(s32 side=0;side<count;++side)handles[side].index=unsigned(id)*2+unsigned(side);
    return 0;
}
Result hidStartSixAxisSensor(HidSixAxisSensorHandle handle) {
    motion.at(handle.index).running=true;return 0;
}
Result hidStopSixAxisSensor(HidSixAxisSensorHandle handle) {
    motion.at(handle.index).running=false;return 0;
}
std::size_t hidGetSixAxisSensorStates(HidSixAxisSensorHandle handle,HidSixAxisSensorState* out,std::size_t count) {
    const auto& source=motion.at(handle.index);
    if(!count||!source.running||!source.state.sampling_number)return 0;
    *out=source.state;return 1;
}
std::size_t hidGetNpadStatesFullKey(HidNpadIdType i,HidNpadFullKeyState* s,std::size_t n){return read(i,s,n,HidNpadStyleTag_NpadFullKey);}
std::size_t hidGetNpadStatesHandheld(HidNpadIdType i,HidNpadHandheldState* s,std::size_t n){return read(i,s,n,HidNpadStyleTag_NpadHandheld);}
std::size_t hidGetNpadStatesJoyDual(HidNpadIdType i,HidNpadJoyDualState* s,std::size_t n){return read(i,s,n,HidNpadStyleTag_NpadJoyDual);}
std::size_t hidGetNpadStatesJoyLeft(HidNpadIdType i,HidNpadJoyLeftState* s,std::size_t n){return read(i,s,n,HidNpadStyleTag_NpadJoyLeft);}
std::size_t hidGetNpadStatesJoyRight(HidNpadIdType i,HidNpadJoyRightState* s,std::size_t n){return read(i,s,n,HidNpadStyleTag_NpadJoyRight);}

namespace {
struct ControllerSupport {
    u32 allowed=kRacePadStyles,attached=0,replacement=0;
    unsigned prompts=0;
    bool fail=false;
} support;
}
Result hidSetSupportedNpadStyleSet(u32 styles) {
    if(support.fail)return 1;
    support.allowed=styles;
    return 0;
}
void padConfigureInput(unsigned count,u32 styles) {
    check(count==1,"restore one player after full-pad mode");
    support.allowed=styles;
}
void padUpdate(PadState* pad) {
    pad->style_set=support.attached&support.allowed;
    pad->attributes=pad->style_set?HidNpadAttribute_IsConnected:0;
}
Result hidLaShowControllerSupport(HidLaControllerSupportResultInfo*,HidLaControllerSupportArg* args) {
    check(args->hdr.player_count_min==1&&args->hdr.player_count_max==1,"one player support prompt");
    ++support.prompts;
    if(!support.replacement)return 1;
    support.attached=support.replacement;
    return 0;
}
static void full_pad_modes() {
    using namespace nfsu;
    for(u32 single:{HidNpadStyleTag_NpadJoyLeft,HidNpadStyleTag_NpadJoyRight}) {
        for(u32 full:{HidNpadStyleTag_NpadFullKey,HidNpadStyleTag_NpadJoyDual,
                      HidNpadStyleTag_NpadHandheld,HidNpadStyleTag_NpadGc}) {
            for(bool pair:{false,true}) {
                support={};support.attached=pair?single:full;support.replacement=full;
                PadState pad;padUpdate(&pad);
                {
                    FullRaceController controller(pad);
                    check(controller.ready()&&support.prompts==unsigned(pair),"enter with full pad or pair once");
                    support.attached=single;padUpdate(&pad);
                    check(!padIsConnected(&pad),"single Joy-Con became active in solo or LAN after hotplug");
                    support.attached=full;padUpdate(&pad);
                    check(padIsConnected(&pad)&&padGetStyleSet(&pad)==full,"reconnect full controller");
                }
                support.attached=single;padUpdate(&pad);
                check(padIsConnected(&pad)&&padGetStyleSet(&pad)==single,"return to single-pad menu");
            }
        }
        for(bool fail:{false,true}) {
            support={};support.attached=single;support.fail=fail;
            PadState pad;padUpdate(&pad);
            {
                FullRaceController controller(pad);
                check(!controller.ready(),"cancel or style failure must not open solo or LAN");
            }
            check(support.allowed==kRacePadStyles&&padGetStyleSet(&pad)==single,"restore menu after cancel");
        }
    }
    std::cout<<"PASS full-pad mode includes hotplug, cancellation and menu restoration\n";
}
static void split_controls() {
    using namespace nfsu;
    for(const u32 style:{u32(HidNpadStyleTag_NpadFullKey),u32(HidNpadStyleTag_NpadJoyLeft),
                         u32(HidNpadStyleTag_NpadJoyRight)}) {
        const bool l=style==HidNpadStyleTag_NpadJoyLeft,r=style==HidNpadStyleTag_NpadJoyRight;
        const u64 accept=l?HidNpadButton_Down:r?HidNpadButton_X:HidNpadButton_A;
        const u64 back=l?HidNpadButton_Left:r?HidNpadButton_A:HidNpadButton_B;
        const u64 pedal=l?1ULL<<25:r?1ULL<<27:HidNpadButton_ZR;
        const u64 pause=l?HidNpadButton_Minus:HidNpadButton_Plus;
        const u64 top=l?HidNpadButton_Right:r?HidNpadButton_Y:HidNpadButton_X;
        check(local_buttons(style,top)==HidNpadButton_X,"top face button selects decal color");
        check(local_buttons(style,accept)==HidNpadButton_A&&local_buttons(style,back)==HidNpadButton_B&&
              local_buttons(style,pause)==HidNpadButton_Plus,"single-pad return to Multiplayer and title");
        for(unsigned mode=0;mode<3;++mode)for(unsigned slot=0;slot<2;++slot) {
            const bool drag=mode==2,gears=mode!=0;
            SplitRaceInput source(drag,mode==1);
            PadState pad;
            pad.active_handheld=false;pad.active_id_mask=1U<<slot;pad.style_set=style;
            unsigned poll=0;
            const auto observe=[&](u64 keys) {
                pad.buttons_down=keys&~pad.buttons_cur;pad.buttons_cur=keys;
                states({{++poll,keys}});
                source.poll(pad);
            };
            const auto nos_bit=gamepad_button_bit(GamepadButton::shoulder_left);
            const auto brake=gamepad_button_bit(GamepadButton::face_south);
            const auto throttle=gamepad_button_bit(GamepadButton::trigger_right);
            const auto view=gamepad_button_bit(GamepadButton::face_north);
            const auto reset=gamepad_button_bit(GamepadButton::select);
            const auto next=[&]{return source.take(poll).pads[0].buttons;};
            for(auto carried:{accept,back}) {
                pad.buttons_cur=carried|pedal;source.close_menu(pad);
                for(unsigned tick=0;tick<10;++tick) {
                    observe(carried|pedal);
                    check(next()==throttle,"launch and resume keep gas, gate handbrake and purge until release");
                }
                observe(0);check(!next(),"release after menu");
                observe(carried);
                check(next()==(carried==accept?nos_bit:brake),"fresh purge and handbrake rearm");
            }
            const u64 camera=l?(gears?HidNpadButton_ZL:HidNpadButton_Right):
                             r?(gears?HidNpadButton_ZR:HidNpadButton_Y):HidNpadButton_X;
            const auto keys=camera|(l||r?0:u64(HidNpadButton_Minus));
            const auto actions=view|(l||r?0:reset);
            observe(0);next();
            observe(keys);observe(0);
            check(next()==actions&&next()==0,"camera/reset tap between steps");
            observe(keys);check(next()==actions,"camera and reset down");
            observe(0);observe(keys);
            check(next()==0&&next()==actions&&next()==actions,"camera/reset deliver release before second press");
            observe(0);observe(keys);
            source.close_menu(pad);
            observe(keys);check(next()==0,"reassignment drops queued and held actions");
            observe(0);next();
            if(!l&&!r) {
                observe(keys);
                pad.sticks[0].x=4321;pad.sticks[1].y=26000;
                pad.buttons_cur=0;pad.buttons_down=0;
                stick_states({{++poll,26000}});history.front().analog_stick_l.x=4321;
                source.poll(pad);
                const auto live=source.take(poll).pads[0];
                check(live.axes[0]==4321&&live.buttons==(actions|(gears?gamepad_button_bit(GamepadButton::shoulder_right):0)),
                      "queued camera never delays latest steering or a simultaneous shift");
                if(gears) {
                    // The HID ring can include a brief disconnect missed by padUpdate.
                    states({{poll+2,0},{poll+1,0}});
                    history[1].attributes=0;
                    source.poll(pad);
                    check(!source.take(poll+1).pads[0].connected&&source.take(poll+2).pads[0].connected,
                          "camera queue preserves shift history disconnect and reconnect");
                }
            }
        }
    }
    check(!single_joy(HidNpadStyleTag_NpadHandheld|HidNpadStyleTag_NpadFullKey),
          "merged handheld remains full layout");
    history.clear();
}
int main(){try{
    full_pad_modes();
    split_controls();
    {
        using namespace nfsu;
        for(bool single_left:{false,true}) {
            const auto style=single_left?HidNpadStyleTag_NpadJoyLeft:HidNpadStyleTag_NpadJoyRight;
            const auto direction=single_left?HidNpadButton_StickLDown:HidNpadButton_StickRUp;
            check((local_buttons(style,direction)&HidNpadButton_Right)!=0,"menu still folds the stick");
            const auto held=local_race_input(style,direction,{0,-18500},{0,18500},false);
            const auto edge=local_race_input(style,direction,{},{},false);
            check(!held.buttons&&!edge.buttons&&held.axes[0]==18500,"sideways stick preserves proportional steering");
            const auto y=single_left?HidNpadButton_Up:HidNpadButton_B;
            const auto camera=single_left?HidNpadButton_ZL:HidNpadButton_ZR;
            check(single_pad_gears(style,true)&&!single_pad_gears(style,false)&&
                  local_race_input(style,y,{},{},true).buttons==gamepad_button_bit(GamepadButton::face_east)&&
                  local_race_input(style,camera,{},{},true).buttons==gamepad_button_bit(GamepadButton::face_north),
                  "single manual or Drag downshift reserves horn, separate view");
        }
        check(!single_pad_gears(HidNpadStyleTag_NpadFullKey,true)&&
              local_race_input(HidNpadStyleTag_NpadFullKey,HidNpadButton_Right,{},{},false).buttons==
              gamepad_button_bit(GamepadButton::dpad_right),"full pad keeps D-pad and horn");
    }
    {
        using namespace nfsu;
        DriveButtonQueue q(gamepad_button_bit(GamepadButton::select));
        GamepadFrame now;now.pads[0].connected=true;now.sample_clock_available=true;
        q.reset(now);q.take(now);
        now.pads[0].buttons=gamepad_button_bit(GamepadButton::select);
        now.sample_time_us=10;now.display_frame=1;q.observe(now);
        now.pads[0].buttons=0;now.sample_time_us=20;now.display_frame=2;q.observe(now);
        now.sample_time_us=30;now.display_frame=3;now.pads[0].axes[0]=123;
        const auto a=q.take(now),b=q.take(now),held=q.take(now);
        check(a.sample_time_us==10&&a.display_frame==1&&a.pads[0].axes[0]==123&&b.sample_time_us==20&&
              held.sample_time_us==30,"queued press/release keeps observation time and latest axis");
    }
    {
        using namespace nfsu;
        const auto carried=kNpadButtonA|kNpadButtonX|kNpadButtonB|kNpadButtonMinus;
        PauseButtonCarry carry;carry.close(carried|kNpadButtonZR);
        auto live=race_grid_pad(true,0).pads[0];
        live.buttons=switch_race_buttons(carried|kNpadButtonZR);carry.filter(live);
        check(live.buttons==gamepad_button_bit(GamepadButton::trigger_right),"pause filters carried actions, keeps gas");
        live.buttons=0;carry.filter(live);live.buttons=switch_race_buttons(carried);carry.filter(live);
        check(live.buttons==switch_race_buttons(carried),"pause actions rearm on release");
        for(const auto pedal:{kNpadButtonZR,kNpadButtonZL})for(bool attached:{false,true}) {
            DriveControls controls;
            const auto baseline=race_grid_pad(attached,carried|pedal);
            controls.update(baseline);
            auto input=baseline;input.pads[0].connected=true;
            input.pads[0].buttons=switch_race_buttons(carried|pedal);
            for(int i=0;i<180;++i) {
                controls.update(input);
                const auto& state=controls.frame_state();
                check(!state.reset&&!state.camera,"menu action leaked into live race");
                check((pedal==kNpadButtonZR?state.throttle_digital:state.brake_digital)==(attached?1:0),
                      "attached launch pedal or late hotplug");
            }
            controls.update(GamepadFrame{});controls.update(input);
            check(!controls.frame_state().throttle_digital&&!controls.frame_state().brake_digital,
                  "real reconnect is still latched");
            controls.update(race_grid_pad(true,0));controls.update(input);
            check(controls.frame_state().reset,"fresh reset after release");
        }
    }
    {
        Rig r;
        r.pad.active_handheld=false;
        r.pad.active_id_mask=1;
        r.pad.style_set=HidNpadStyleTag_NpadFullKey;
        r.pad.buttons_cur=gas|HidNpadButton_ZL;
        DragPadInput solo{PedalMode::solo};
        solo.poll(r.pad);
        check(!solo.take(0).pads[0].has_trigger_pressure && stub_mc::opens==0,
              "missing optional service must not block opening a race");
        stub_mc::present=true;
        stub_mc::now=3000000001ULL;
        solo.poll(r.pad);
        check(!solo.take(1).pads[0].has_trigger_pressure,"no valid DualSense falls back to HID");
        stub_mc::now+=200000001ULL;
        stub_mc::reply[2]=1;
        for(unsigned value=0;value<=255;++value){
            stub_mc::reply[0]=static_cast<u8>(255-value);
            stub_mc::reply[1]=static_cast<u8>(value);
            states({{value+2,r.pad.buttons_cur}});
            solo.poll(r.pad);
            const auto expected=[](unsigned byte) {
                if(byte<=30)return 0.;
                if(byte<96)return double(byte*128/96)/255.;
                if(byte<=160)return 128./255.;
                return double(128+(byte-160)*127/95)/255.;
            };
            for(bool neutral:{false,true}) {
                const auto frame=solo.take(value+2,neutral);
                r.controls.update(frame);
                const auto& pedals=r.controls.frame_state();
                const double gas_level=neutral?nfsu::drive_retail_throttle_curve(expected(value)):expected(value);
                check(frame.pads[0].has_trigger_pressure && !pedals.throttle_from_button &&
                    !pedals.brake_from_button && std::abs(pedals.throttle_analog-gas_level)<0.000016 &&
                    std::abs(pedals.brake_analog-expected(255-value))<0.000016,
                    "Xbox trigger response in gear and neutral despite digital clicks");
            }
        }
        const auto reads=stub_mc::reads;
        r.input.poll(r.pad);
        check(!r.input.take(0).pads[0].has_trigger_pressure && reads==stub_mc::reads,
              "multiplayer must not read the global trigger pair");
        stub_mc::second_pad=true;
        solo.poll(r.pad);
        check(!solo.take(258).pads[0].has_trigger_pressure && reads==stub_mc::reads,
              "ambiguous controller assignment falls back to per-pad HID");
        stub_mc::second_pad=false;
        stub_mc::version="0.16.0-official";
        MissionControlPedals stock;
        nfsu::GamepadState sample{};
        check(!stock.read(sample) && reads==stub_mc::reads,"stock MissionControl never receives command 8");
        states({});
    }
    {
        Rig r;
        r.pad.active_handheld=false;
        r.pad.active_id_mask=1;
        r.pad.style_set=HidNpadStyleTag_NpadGc;
        for (const auto travel : {0U,8192U,16384U,24576U,32767U}) {
            r.pad.gc_triggers[1]=travel;
            r.pad.gc_triggers[0]=32767-travel;
            r.pad.buttons_cur=gas; // A reported click must not replace analog travel.
            states({{2+travel,gas}});
            r.input.poll(r.pad);
            const auto frame=r.input.take(r.tick++);
            r.controls.update(frame);
            const auto& control=r.controls.frame_state();
            check(!control.throttle_from_button && !control.brake_from_button &&
                std::abs(control.throttle_analog-travel/32767.0)<1e-8 &&
                std::abs(control.brake_analog-(32767-travel)/32767.0)<1e-8,
                "independent GC pedal travel survives drag sampling and bindings");
            std::vector<nfsu::GamepadFrame> replay;
            std::string error;
            check(nfsu::parse_input_recording(nfsu::format_input_recording({frame}),replay,error) &&
                replay.size()==1 && replay[0].pads[0].has_trigger_pressure &&
                replay[0].pads[0].trigger_pressure[1]==travel &&
                replay[0].pads[0].trigger_pressure[0]==32767-travel,"pedal tape round trip");
        }
        r.pad.style_set=HidNpadStyleTag_NpadFullKey;
        r.input.poll(r.pad);auto frame=r.input.take(r.tick++);
        r.controls.update(frame);
        check(!frame.pads[0].has_trigger_pressure && r.controls.frame_state().throttle_from_button,
            "digital pedal restored on controller change");
    }
    using nfsu::VehicleShift;
    check(nfsu::gamepad_buttons_from_npad(up)==nfsu::gamepad_button_bit(nfsu::GamepadButton::shoulder_right),"R mapping");
    check(switch_track_step(up)==1&&switch_track_step(down)==-1&&
          !switch_track_step(up|down)&&!switch_track_step(0),"one track step per shoulder edge");
    check(!switch_race_buttons(up|down|nfsu::kNpadButtonY),"radio and horn never reach physics");
    check(switch_race_buttons(nfsu::kNpadButtonX,true)==nfsu::gamepad_button_bit(nfsu::GamepadButton::shoulder_right)&&
          switch_race_buttons(nfsu::kNpadButtonY,true)==nfsu::gamepad_button_bit(nfsu::GamepadButton::face_east),
          "sideways single Joy-Con retains both manual shifts");
    {
        Rig r;states({{5,0},{4,up},{3,0},{2,down},{1,0}});r.input.poll(r.pad);
        for(unsigned i=0;i<6;++i)check(r.step()==VehicleShift::none,"radio taps in HID history never shift");
    }
    check(switch_race_buttons(nos)==nfsu::gamepad_button_bit(nfsu::GamepadButton::shoulder_left),"A maps to NOS");
    {
        Rig r;r.pad.buttons_cur=nos;states({{2,nos},{1,0}});r.input.poll(r.pad);
        auto frame=r.input.take(1);r.controls.update(frame);
        check(frame.pads[0].buttons==switch_race_buttons(nos),"drag live A delivers held NOS");
        check(r.controls.step(20,nfsu::kVehicleGearFirst,nfsu::VehicleGearbox::manual).shift==VehicleShift::none,
            "drag live A does not shift");
    }
    check(nfsu::gamepad_buttons_from_npad(left)==nfsu::gamepad_button_bit(nfsu::GamepadButton::dpad_left),"D-pad left mapping");
    check(nfsu::gamepad_buttons_from_npad(right)==nfsu::gamepad_button_bit(nfsu::GamepadButton::dpad_right),"D-pad right mapping");
    {
        // 574590 keeps its previous state at byte 64/191. Check both
        // approach directions at equality and at the adjacent byte.
        Rig r;
        u64 sample=1;
        for(auto [byte,expected]:std::vector<std::pair<int,int>>{
                {64,0},{63,-1},{64,-1},{65,0},{191,0},{192,1},{191,1},{190,0}}) {
            lane_states({{++sample,(byte-128)*256}});
            r.input.poll(r.pad);
            check(r.lane()==expected,"native drag axis threshold or equality changed");
        }
    }
    {
        // 574590 emits a release when leaving the threshold toward center,
        // even if the stick approached equality from center and never pressed.
        // That release cancels a held D-pad lane command. Queue both samples
        // from one HID read, also exercising the overlapping next read.
        using Event=nfsu::DragLaneEvent;
        for(int edge:{191,64}) {
            Rig r;
            lane_states({{2,0}},left);r.input.poll(r.pad);
            check(r.lane()==-1,"expected held D-pad left");
            const int inside=edge==191?190:65;
            lane_states({{4,(inside-128)*256},{3,(edge-128)*256},{2,0}},left);
            r.input.poll(r.pad);
            const auto scan=[&] { return r.controls.update_drag_lane(r.input.take(r.tick++)); };
            check(scan()==nfsu::DragLaneEvents{},"threshold itself fired an event");
            r.input.poll(r.pad);
            nfsu::DragLaneEvents expected{};
            expected[edge==191?3:2]=Event::release;
            check(scan()==expected,edge==191?"lost A9 release at 191 -> 190":"lost A8 release at 64 -> 65");
            check(scan()==nfsu::DragLaneEvents{},"threshold release repeated without a new sample");
        }
    }
    {
        Rig r;lane_states({{3,0},{2,-20000},{1,0}});r.input.poll(r.pad);
        check(r.lane()==-1&&r.lane()==0,"left flick entirely between display polls survives with its release");
        r.input.poll(r.pad);check(r.lane()==0,"overlapping left-axis history never repeats a flick");
    }
    {
        // A single right gesture with a small opposite rebound must deliver
        // a release, even when all HID samples arrive in one display poll.
        Rig r;lane_states({{5,0},{4,-5000},{3,18000},{2,5000},{1,0}});r.input.poll(r.pad);
        check(r.lane()==1&&r.lane()==0&&r.lane()==0,"partial excursions do not become opposite lane commands");
    }
    {
        Rig r;lane_states({{5,0},{4,20000},{3,0},{2,-20000},{1,0}});r.input.poll(r.pad);
        check(r.lane()==-1&&r.lane()==0&&r.lane()==1&&r.lane()==0,"lane reversal retains chronological press and release");
    }
    {
        Rig r;states({{5,0},{4,right},{3,0},{2,left},{1,0}});r.input.poll(r.pad);
        check(r.lane()==-1&&r.lane()==0&&r.lane()==1&&r.lane()==0,"D-pad lane taps survive between polls");
    }
    {
        // Both edges of one HID sample reach a single world step, in the
        // original binding order. The digital scanner has no timed repeat.
        using Event=nfsu::DragLaneEvent;
        for(bool stick:{false,true})for(int first:{-1,1}) {
            Rig r;u64 number=1;
            const auto poll=[&](int dir) {
                lane_states({{++number,stick?dir*32767:0}},stick||!dir?0:dir<0?left:right);
                r.input.poll(r.pad);
                return r.controls.update_drag_lane(r.input.take(r.tick++));
            };
            const unsigned offset=stick?2:0;
            nfsu::DragLaneEvents expected{};
            expected[offset+(first>0)]=first>0?Event::right:Event::left;
            check(poll(first)==expected,"first lane press");
            expected[offset]=first>0?Event::left:Event::release;
            expected[offset+1]=first>0?Event::release:Event::right;
            check(poll(-first)==expected,"same-poll reversal event order");
            for(unsigned age=1;age<=40;++age) {
                expected={};
                if(stick&&(age==26||age==33||age==40))
                    expected[offset+(first<0)]=first>0?Event::left:Event::right;
                check(poll(-first)==expected,"held lane scanner repeat deadline");
            }
        }
    }
    {
        Rig r;history.clear();
        for(int i=17;i>=2;--i){HidNpadCommonState s;s.sampling_number=u64(i);s.analog_stick_l.x=12000+i*100;history.push_back(s);}
        r.pad.buttons_cur=gas;r.input.poll(r.pad);
        auto f=r.input.take(1);
        check(f.pads[0].axes[0]==13700,"held lane consumes the newest analog magnitude, not its oldest sample");
        check((f.pads[0].buttons&nfsu::gamepad_buttons_from_npad(gas))!=0,"queued lane keeps gas fresh");
        for(int i=0;i<20;++i)check(r.input.take(2+i).pads[0].axes[0]==13700,"magnitude-only HID changes do not create latency");
        r.pad.sticks[0].x=25000;lane_states({{18,0},{17,13700}});r.input.poll(r.pad);
        check(r.input.take(30).pads[0].axes[0]==0,"newer HID center overrides stale padUpdate magnitude");
    }
    {
        Rig r;lane_states({{3,0},{2,-20000},{1,0}});r.input.poll(r.pad);
        r.input.poll(r.pad,true);check(r.lane()==0,"pause discards pending lane flicks");
        lane_states({{4,25000},{3,0}});r.input.poll(r.pad);
        check(r.lane()==1,"lane input resumes after pause");
        history[0].attributes=0;r.pad.attributes=0;r.input.poll(r.pad); // duplicate sample cannot claim a new event
        history[0].sampling_number=5;r.input.poll(r.pad);
        check(r.lane()==0,"disconnect cancels a held lane direction");
    }
    {
        Rig r;r.pad.active_id_mask=1;history.clear();r.input.poll(r.pad);r.lane();
        r.pad.sticks[0].x=-18000;r.input.poll(r.pad);
        r.pad.sticks[0].x=0;r.input.poll(r.pad);
        check(r.lane()==-1&&r.lane()==0,"merged-source snapshot fallback preserves observed lane flicks");
    }
    {
        // Before the fix RaceRun only received the newest display snapshot.
        // A press+release with no world tick therefore supplied two identical
        // released snapshots, and a missed release prevented the next edge.
        nfsu::DriveControls old;nfsu::GamepadFrame f;f.pads[0].connected=true;
        old.update(f);old.step(20,2,nfsu::VehicleGearbox::manual);
        old.update(f);check(old.step(20,2,nfsu::VehicleGearbox::manual).shift==VehicleShift::none,"historical lost-tap witness");
        f.pads[0].buttons=nfsu::gamepad_buttons_from_npad(up);old.update(f);
        check(old.step(20,2,nfsu::VehicleGearbox::manual).shift==VehicleShift::up,"historical first edge");
        old.update(f);check(old.step(20,2,nfsu::VehicleGearbox::manual).shift==VehicleShift::none,"historical lost-release witness");
    }
    {
        Rig r;stick_states({{3,0},{2,32767},{1,0}});r.input.poll(r.pad);
        check(requested==17,"read complete bounded HID history");
        check(r.step()==VehicleShift::up,"tap entirely between display polls survives");
        check(r.step()==VehicleShift::none,"release follows short tap");
        r.input.poll(r.pad);check(r.step()==VehicleShift::none,"overlapping HID histories do not replay a tap");
    }
    {
        Rig r;r.pad.sticks[1].y=32767;stick_states({{2,32767},{1,0}});r.input.poll(r.pad);
        r.pad.sticks[1].y=0;stick_states({{3,0},{2,32767},{1,0}});r.input.poll(r.pad); // no world tick
        check(r.step()==VehicleShift::up,"press and release on zero-tick display frames survive");
        check(r.step()==VehicleShift::none,"queued release is not a repeat");
        r.pad.sticks[1].y=32767;stick_states({{5,32767},{4,0},{3,0}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::up,"later press is accepted");
        // Latest pad still held up, but HID captured a release then a second flick.
        stick_states({{7,32767},{6,0},{5,32767}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::none&&r.step()==VehicleShift::up,"release between polls rearms a second press");
        for(unsigned i=0;i<8;++i){r.input.poll(r.pad);check(r.step()==VehicleShift::none,"held stick never repeats in catch-up ticks");}
    }
    {
        Rig r;stick_states({{3,0},{2,32767},{1,0}});r.input.poll(r.pad);
        nfsu::VehicleModel model(nfsu::stock_240sx_vehicle_spec());nfsu::VehicleState car;
        nfsu::VehiclePose pose;pose.gearbox=nfsu::VehicleGearbox::manual;
        check(model.reset(car,pose),"physical manual car reset");
        r.controls.update(r.input.take(1));
        auto input=r.controls.step(0,car.gear,car.gearbox);input.throttle=1;input.drag_mode=true;
        nfsu::VehicleTelemetry t;
        check(model.step(car,input,nfsu::VehicleFlatGround(),t),"recovered tap reaches physics");
        check(car.transmission.requested_gear==nfsu::kVehicleGearFirst+1,"recovered flick changes requested gear exactly once");
        input.shift=VehicleShift::none;
        for(unsigned i=0;i<240&&car.gear==nfsu::kVehicleGearFirst;++i)
            check(model.step(car,input,nfsu::VehicleFlatGround(),t),"physical clutch phases after recovered flick");
        check(car.gear==nfsu::kVehicleGearFirst+1,"recovered tap commits second through actual clutch phases");
    }
    {
        Rig r;stick_states({{5,0},{4,-32767},{3,0},{2,32767},{1,0}});
        r.pad.buttons_cur=gas;r.pad.sticks[0].y=2345;r.input.poll(r.pad);
        auto f=r.input.take(1);
        check(f.pads[0].axes[1]==2345&&(f.pads[0].buttons&nfsu::gamepad_buttons_from_npad(gas)),"queued buttons do not delay unselected analog/gas input");
        r.controls.update(f);check(r.controls.step(20,2,nfsu::VehicleGearbox::manual).shift==VehicleShift::up,"ordered up");
        check(r.step()==VehicleShift::none&&r.step()==VehicleShift::down&&r.step()==VehicleShift::none,"ordered release/down/release");
    }
    {
        Rig r;stick_states({{3,0},{2,32767},{1,0}});r.input.poll(r.pad);
        r.input.poll(r.pad,true);check(r.step()==VehicleShift::none,"pause cancels undelivered press");
        r.pad.sticks[1].y=32767;stick_states({{4,32767},{3,0}});r.input.poll(r.pad,true);
        check(r.step()==VehicleShift::none,"stick held during pause cannot shift on resume");
        stick_states({{6,32767},{5,0},{4,32767}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::up,"release and fresh press after resume work");
    }
    {
        Rig r;r.pad.sticks[1].y=32767;stick_states({{2,32767},{1,0}});r.input.poll(r.pad);
        r.pad.active_handheld=false;r.pad.attributes=0;history.clear();r.input.poll(r.pad);
        check(r.step()==VehicleShift::none,"disconnect cancels pending shift");
        r.pad.active_handheld=true;r.pad.attributes=1;stick_states({{1,32767}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::none,"reconnect held stick is latched");
        r.pad.sticks[1].y=0;stick_states({{3,0},{2,0},{1,32767}});r.input.poll(r.pad);r.step();
        r.pad.sticks[1].y=32767;stick_states({{4,32767},{3,0}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::up,"reconnect release rearms stick");
    }
    for(u32 style:{u32(HidNpadStyleTag_NpadFullKey),u32(HidNpadStyleTag_NpadJoyDual),u32(HidNpadStyleTag_NpadJoyLeft),u32(HidNpadStyleTag_NpadJoyRight)}) {
        Rig r;r.pad.active_handheld=false;r.pad.active_id_mask=1;r.pad.style_set=style;
        stick_states({{100,0}});r.input.poll(r.pad);r.step();
        stick_states({{102,0},{101,32767},{100,0}});r.input.poll(r.pad);
        check(read_style==style&&read_id==HidNpadIdType_No1,"correct docked/joycon history stream");
        check(r.step()==VehicleShift::up,"short flick works for each configured common style");
    }
    {
        Rig first,second;
        for(auto* rig:{&first,&second}) {
            rig->pad.active_handheld=false;rig->pad.style_set=HidNpadStyleTag_NpadFullKey;
            rig->pad.active_id_mask=rig==&first?1:2;
            stick_states({{100,0}});rig->input.poll(rig->pad);rig->step();
        }
        stick_states({{102,0},{101,32767},{100,0}});
        second.input.poll(second.pad);
        check(read_id==HidNpadIdType_No2&&second.step()==VehicleShift::up&&
              second.step()==VehicleShift::none,"P2 keeps a short stick shift in its own HID queue");
        stick_states({{102,0},{101,0},{100,0}});
        first.input.poll(first.pad);
        check(read_id==HidNpadIdType_No1&&first.step()==VehicleShift::none,
              "P1 never receives P2 history");
    }
    {
        Rig r;r.pad.active_id_mask=1; // merged Handheld + No1 uses snapshot fallback
        r.input.poll(r.pad);r.step();r.pad.sticks[1].y=32767;r.input.poll(r.pad);
        r.pad.sticks[1].y=0;r.input.poll(r.pad);
        check(r.step()==VehicleShift::up&&r.step()==VehicleShift::none,"fallback also retains zero-tick tap");
    }
    {
        Rig r;r.stick(2,19999);check(r.step()==VehicleShift::none,"subthreshold right Y is not a shift");
        r.stick(3,20000);check(r.step()==VehicleShift::up,"right stick up shifts up at threshold");
        r.stick(4,19000);check(r.step()==VehicleShift::none,"activation jitter does not release");
        r.stick(5,25000);check(r.step()==VehicleShift::none,"activation jitter does not repeat");
        for(unsigned i=0;i<8;++i)check(r.step()==VehicleShift::none,"held right stick does not repeat in catch-up");
        r.stick(6,8000);check(r.step()==VehicleShift::none,"center releases the gesture");
        r.stick(7,-20000);check(r.step()==VehicleShift::down,"right stick down shifts down");
        r.stick(8,32767);check(r.step()==VehicleShift::none,"direct opposite-side jump requires center");
        r.stick(9,-32767);check(r.step()==VehicleShift::none,"sign oscillation without center cannot repeat");
        r.stick(10,0);r.step();r.stick(11,32767);check(r.step()==VehicleShift::up,"center rearms a fresh upward flick");
    }
    {
        Rig r;stick_states({{5,0},{4,-32767},{3,0},{2,32767},{1,0}});r.input.poll(r.pad);
        check(r.step()==VehicleShift::up&&r.step()==VehicleShift::none&&
              r.step()==VehicleShift::down&&r.step()==VehicleShift::none,"short stick flicks between render polls survive in order");
        r.stick(6,32767);r.stick(7,0); // two display polls, no simulation tick
        check(r.step()==VehicleShift::up&&r.step()==VehicleShift::none,"zero-world-tick stick flick survives");
    }
    {
        Rig r;r.stick(2,32767,true);check(r.step()==VehicleShift::none,"stick held on resume cannot shift");
        r.stick(3,32767);check(r.step()==VehicleShift::none,"held stick stays blocked until center");
        r.stick(4,0);r.step();r.stick(5,-32767);check(r.step()==VehicleShift::down,"post-resume center rearms down");
        r.pad.active_handheld=false;r.pad.active_id_mask=1;r.pad.style_set=HidNpadStyleTag_NpadJoyDual;
        r.stick(100,-32767);check(r.step()==VehicleShift::none,"controller change blocks held deflection");
        r.stick(101,0);r.step();r.stick(102,32767);check(r.step()==VehicleShift::up,"changed controller rearms after center");
    }
    {
        Rig r;r.pad.buttons_cur=up;r.stick(2,32767);
        check(r.step()==VehicleShift::up,"R and stick together issue one shift");
        r.pad.buttons_cur=0;r.stick(3,32767);check(r.step()==VehicleShift::none,"releasing R while stick held does not repeat");
        r.stick(4,0);r.step();r.pad.buttons_cur=nfsu::kNpadButtonStickR;
        r.stick(5,0);check(r.step()==VehicleShift::none&&r.controls.frame_state().look_back,"R3 alone still looks back without shifting");
        r.stick(6,32767);check(r.step()==VehicleShift::up&&r.controls.frame_state().look_back,"R3 hold remains independent of vertical shift");
    }
    {
        Rig r;r.pad.active_id_mask=1;r.input.poll(r.pad);r.step();
        r.pad.sticks[1].y=32767;r.input.poll(r.pad);
        r.pad.sticks[1].y=0;r.input.poll(r.pad);
        check(r.step()==VehicleShift::up&&r.step()==VehicleShift::none,"merged-source fallback retains stick flicks");
    }
    {
        nfsu::DriveButtonQueue q(nfsu::gamepad_button_bit(nfsu::GamepadButton::shoulder_right));
        nfsu::GamepadFrame f;f.pads[0].connected=true;q.observe(f);
        for(unsigned i=0;i<64;++i){f.pads[0].buttons^=nfsu::gamepad_button_bit(nfsu::GamepadButton::shoulder_right);q.observe(f);}
        check(q.overflows()==1&&q.pending()<=64,"bounded queue reports overflow without unbounded allocation");
    }
    {
        nfsu::GyroSteering first(HidNpadIdType_No1),second(HidNpadIdType_No2);
        PadState p1{},p2{};
        p1.style_set=HidNpadStyleTag_NpadFullKey;
        p2.style_set=HidNpadStyleTag_NpadJoyRight;
        nfsu::GamepadState a{},b{};a.connected=b.connected=true;
        tilt(0,1,.93F,0,1);tilt(2,1,0,1,0);
        first.poll(p1,0);second.poll(p2,0);
        tilt(0,2,.01F,0,1);tilt(2,2,0,1,0);
        first.poll(p1,10000);second.poll(p2,10000);
        first.steer(a,false);second.steer(b,false);
        check(a.axes[0]==0&&b.axes[0]==0,"fresh samples set the center for each grip");
        tilt(0,3,.9683333F,-.258819F,.965926F);
        tilt(2,3,.0416667F,.965926F,-.258819F);
        first.poll(p1,26000);second.poll(p2,26000);
        first.steer(a,false);second.steer(b,false);
        check(a.axes[0]<-6800&&a.axes[0]>-7000&&b.axes[0]>6800&&b.axes[0]<7000,
              "tilt direction and scale are separate even across one turn and sideways grips");
        a.axes[0]=-17000;first.steer(a,false);
        check(a.axes[0]==-17000,"physical stick overrides tilt");
        tilt(2,4,.0666667F,.913545F,-.406737F);second.poll(p2,42000);
        b.axes[0]=0;second.steer(b,true);
        check(b.axes[0]==30000,"drag accepts a decisive tilt for one lane request");
        tilt(2,5,.03888889F,.970296F,-.241922F);
        second.poll(p2,50000);b.axes[0]=0;second.steer(b,true);
        check(b.axes[0]==30000,"drag holds its lane request until returning toward center");
        tilt(2,6,0,1,0);second.poll(p2,58000);b.axes[0]=0;second.steer(b,true);
        check(b.axes[0]==0,"drag re-arms at neutral");
        p1.buttons_down=HidNpadButton_StickL;
        tilt(0,4,.9683333F,-.258819F,.965926F);
        first.poll(p1,58000);a.axes[0]=0;first.steer(a,false);
        check(a.axes[0]==0,"manual recenter cancels the old tilt");
        p1.buttons_down=0;
        tilt(0,5,.90F,-.642788F,.766044F);
        first.poll(p1,74000);first.steer(a,false);
        check(a.axes[0]<-10000,"steering resumes from the new center");
        a.axes[0]=0;first.poll(p1,250000);first.steer(a,false);
        check(a.axes[0]==0,"stale motion returns control to the stick");
        first.release();second.release();
        check(!motion[0].running&&!motion[2].running,"both sensors stop when the race releases them");
        p2.style_set=HidNpadStyleTag_NpadJoyDual;
        p2.attributes|=HidNpadAttribute_IsRightConnected;
        second.poll(p2,300000);
        check(!motion[2].running&&motion[3].running,"paired Joy-Cons select the connected right sensor");
        p2.attributes&=~u32(HidNpadAttribute_IsRightConnected);
        second.poll(p2,310000);
        check(motion[2].running&&!motion[3].running,"Joy-Con side changes reopen the sensor");
    }
    std::cout<<"PASS gyro steering calibration, two slots, drag and sensor lifecycle\n";
    std::cout<<"PASS drag lane/shift HID transitions, held magnitudes, reversals, zero-world-step polls, pause, reconnect and HID styles\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
