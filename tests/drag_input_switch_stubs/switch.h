#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
using u8=std::uint8_t;
using u16=std::uint16_t;
using u32=std::uint32_t;
using s32=std::int32_t;
using Result=std::uint32_t;
using u64=std::uint64_t;
enum HidNpadIdType {HidNpadIdType_No1=0,HidNpadIdType_No2=1,HidNpadIdType_No8=7,HidNpadIdType_Handheld=32};
enum HidNpadStyleTag {HidNpadStyleTag_NpadFullKey=1,HidNpadStyleTag_NpadHandheld=2,
      HidNpadStyleTag_NpadJoyDual=4,HidNpadStyleTag_NpadJoyLeft=8,
      HidNpadStyleTag_NpadJoyRight=16,HidNpadStyleTag_NpadGc=32};
constexpr u32 HidNpadStyleSet_NpadStandard=31;
enum {HidNpadAttribute_IsConnected=1,HidNpadAttribute_IsRightConnected=16,
      HidSixAxisSensorAttribute_IsConnected=1};
enum : u64 {HidNpadButton_L=1ULL<<6,HidNpadButton_R=1ULL<<7,HidNpadButton_StickL=1ULL<<4,
    HidNpadButton_ZL=1ULL<<8,HidNpadButton_ZR=1ULL<<9,
    HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Y=8,HidNpadButton_StickR=32,
    HidNpadButton_Plus=1ULL<<10,HidNpadButton_Minus=1ULL<<11,
    HidNpadButton_Left=1ULL<<12,HidNpadButton_Up=1ULL<<13,HidNpadButton_Right=1ULL<<14,HidNpadButton_Down=1ULL<<15,
    HidNpadButton_StickLLeft=1ULL<<16,HidNpadButton_StickLUp=1ULL<<17,HidNpadButton_StickLRight=1ULL<<18,HidNpadButton_StickLDown=1ULL<<19,
    HidNpadButton_StickRLeft=1ULL<<20,HidNpadButton_StickRUp=1ULL<<21,HidNpadButton_StickRRight=1ULL<<22,HidNpadButton_StickRDown=1ULL<<23,
    HidNpadButton_AnySL=(1ULL<<24)|(1ULL<<26),HidNpadButton_AnySR=(1ULL<<25)|(1ULL<<27)
};
struct HidSixAxisSensorHandle {unsigned index=0;};
struct HidSixAxisSensorState {
    u64 sampling_number=0;
    struct Vector {float x=0,y=0,z=0;} acceleration{},angle{};
    u32 attributes=0;
};
inline bool R_SUCCEEDED(Result r){return r==0;}
inline bool R_FAILED(Result r){return !R_SUCCEEDED(r);}
namespace stub_mc {
inline bool present=false,second_pad=false;
inline u8 reply[4]{};
inline u64 now=0;
inline unsigned reads=0,opens=0;
inline const char* version="0.16.0-dualsense-triggers-4cf605e";
}
struct Service { bool active=false; };
inline u64 armGetSystemTick(){return stub_mc::now;}
inline u64 armNsToTicks(u64 ns){return ns;}
inline bool hosversionIsAtmosphere(){return true;}
inline bool hosversionAtLeast(int,int,int){return true;}
inline const char* smEncodeName(const char* name){return name;}
inline Service* smGetServiceSessionTipc(){return nullptr;}
inline Result tipcDispatchInOut(Service*,u32 cmd,const char* name,u8& present){
    present=stub_mc::present;return cmd!=65100||std::strcmp(name,"mc")!=0;
}
inline Result smGetService(Service* service,const char* name){
    ++stub_mc::opens;service->active=stub_mc::present;return !service->active||std::strcmp(name,"mc")!=0;
}
inline bool serviceIsActive(Service* service){return service->active;}
inline void serviceClose(Service* service){service->active=false;}
template<typename T> Result serviceDispatchOut(Service* service,u32 cmd,T& out){
    if(!service->active)return 1;
    if constexpr(sizeof(T)==64){
        if(cmd!=1)return 1;
        std::strncpy(out,stub_mc::version,sizeof(out));
    }else{
        static_assert(sizeof(T)==4);
        if(cmd!=8)return 1;
        ++stub_mc::reads;std::memcpy(&out,stub_mc::reply,sizeof(out));
    }
    return 0;
}
inline u32 hidGetNpadStyleSet(HidNpadIdType id){
    return id==HidNpadIdType_No2&&stub_mc::second_pad?HidNpadStyleTag_NpadFullKey:0;
}
Result hidGetSixAxisSensorHandles(HidSixAxisSensorHandle*,s32,HidNpadIdType,HidNpadStyleTag);
Result hidStartSixAxisSensor(HidSixAxisSensorHandle);
Result hidStopSixAxisSensor(HidSixAxisSensorHandle);
std::size_t hidGetSixAxisSensorStates(HidSixAxisSensorHandle,HidSixAxisSensorState*,std::size_t);
struct HidAnalogStickState {std::int32_t x=0,y=0;};
struct HidNpadCommonState {
    u64 sampling_number=0,buttons=0;
    HidAnalogStickState analog_stick_l{},analog_stick_r{};
    u32 attributes=HidNpadAttribute_IsConnected,reserved=0;
};
using HidNpadFullKeyState=HidNpadCommonState;
using HidNpadHandheldState=HidNpadCommonState;
using HidNpadJoyDualState=HidNpadCommonState;
using HidNpadJoyLeftState=HidNpadCommonState;
using HidNpadJoyRightState=HidNpadCommonState;
struct PadState {
    std::uint8_t active_id_mask=0;
    bool active_handheld=true;
    u32 style_set=HidNpadStyleTag_NpadHandheld,attributes=HidNpadAttribute_IsConnected;
    u64 buttons_cur=0,buttons_down=0;
    HidAnalogStickState sticks[2]{};
    u32 gc_triggers[2]{};
};
struct HidLaControllerSupportArg {
    struct { int player_count_min=0,player_count_max=0; } hdr;
};
struct HidLaControllerSupportResultInfo {};
inline void hidLaCreateControllerSupportArg(HidLaControllerSupportArg*) {}
Result hidLaShowControllerSupport(HidLaControllerSupportResultInfo*,HidLaControllerSupportArg*);
Result hidSetSupportedNpadStyleSet(u32);
void padConfigureInput(unsigned,u32);
void padUpdate(PadState*);
inline bool padIsHandheld(const PadState* p){return p->active_handheld;}
inline u32 padGetGcTriggerPos(const PadState* p,unsigned i){return p->gc_triggers[i];}
inline bool padIsConnected(const PadState* p){return (p->attributes&HidNpadAttribute_IsConnected)!=0;}
inline u32 padGetStyleSet(const PadState* p){return p->style_set;}
inline u32 padGetAttributes(const PadState* p){return p->attributes;}
inline u64 padGetButtonsDown(const PadState* p){return p->buttons_down;}
inline u64 padGetButtons(const PadState* p){return p->buttons_cur;}
inline HidAnalogStickState padGetStickPos(const PadState* p,unsigned i){return p->sticks[i];}
std::size_t hidGetNpadStatesFullKey(HidNpadIdType,HidNpadFullKeyState*,std::size_t);
std::size_t hidGetNpadStatesHandheld(HidNpadIdType,HidNpadHandheldState*,std::size_t);
std::size_t hidGetNpadStatesJoyDual(HidNpadIdType,HidNpadJoyDualState*,std::size_t);
std::size_t hidGetNpadStatesJoyLeft(HidNpadIdType,HidNpadJoyLeftState*,std::size_t);
std::size_t hidGetNpadStatesJoyRight(HidNpadIdType,HidNpadJoyRightState*,std::size_t);
