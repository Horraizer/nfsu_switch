#pragma once
#include "nfsu/race_statistics_sample.h"
#include "nfsu/input.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nfsu {
// Explicit fields for the port's LAN protocol, never ABI dumps.
constexpr std::size_t kLanDatagramLimit=1200;
constexpr unsigned kLanPort=34783;
constexpr std::uint32_t kLanConfig=0x04000307; // Per-driver lap times and guest collision audio.
struct LanCourseOption {const char* name;unsigned event,round;};
constexpr LanCourseOption kLanCourses[]={
    {"Olympic Square",1,0},{"Olympic Square Reverse",6,1},
    {"Atlantic",8,0},{"Atlantic Reverse",52,0}
};
constexpr const char* kLanPerformance[]={"Stock","Street","Pro","Extreme"};
struct LanRide {
    std::uint32_t car=0; // Retail car name hash; zero selects the default Civic.
    std::array<std::uint32_t,120> installed{};
    int turbo_brand=-1;
    bool operator==(const LanRide& other)const noexcept {
        return car==other.car&&installed==other.installed&&turbo_brand==other.turbo_brand;
    }
};
struct LanRaceOptions {
    std::uint8_t course=0,laps=2,tier=0;
    std::array<LanRide,2> rides{};
    bool operator==(const LanRaceOptions& other)const noexcept {
        return course==other.course&&laps==other.laps&&tier==other.tier&&rides==other.rides;
    }
};
constexpr bool valid_lan_options(const LanRaceOptions& options) noexcept {
    return options.course<sizeof(kLanCourses)/sizeof(kLanCourses[0])&&
        options.laps>=1&&options.laps<=6&&options.tier<sizeof(kLanPerformance)/sizeof(kLanPerformance[0])&&
        options.rides[0].turbo_brand>=-1&&options.rides[0].turbo_brand<=4&&
        options.rides[1].turbo_brand>=-1&&options.rides[1].turbo_brand<=4;
}
enum class LanMessageKind : std::uint8_t { hello=1,welcome,ready,input,snapshot,bye };
struct LanCarFrame {
    std::array<float,3> position{},velocity{},angular_velocity{};
    std::array<float,4> orientation{{1,0,0,0}},compression{},wheel_phase{};
    float steering=0,rpm=0,progress=0,parameter=0,throttle=0,drive_load=0,turbo=0;
    std::int32_t gear=2,lap=-1,highest_lap=0,checkpoint=-1,highest_checkpoint=-1;
    std::int32_t lap_start=0,best_lap=0,finish_ticks=0;
    // The hold starts at the timing update, not the backdated crossing.
    bool lap_shown_valid=false;
    std::int32_t lap_shown_since=0,lap_shown_ticks=0;
    std::uint32_t nitrous_capacity=0,nitrous_remaining=0;
    std::uint8_t place=0,status=0;
    bool braking=false,finished=false,nitrous_active=false;
    std::array<std::int32_t,kRaceLapSlots> lap_ticks{},lap_total_ticks{};
};
// Host observations for the guest listener. A short history survives
// skipped snapshots. The solver clock identifies consumed events.
struct LanContactSound {
    std::uint32_t step=0,pair=0;
    std::array<float,3> impulse{},point{},forward{},up{};
    float slide=0;
    std::uint8_t kind=3,subtype=0;
};
struct LanGuestSound {
    std::uint32_t step=0,reset=0;
    std::array<float,2> longitudinal{},lateral{};
    std::array<LanContactSound,6> hits{};
    std::uint8_t count=0;
};
// An unusable optional event must never prevent the host publishing the
// entire world. Validate before recording as well as after deserializing.
inline bool valid_lan_contact_sound(const LanContactSound& hit) noexcept {
    if(hit.subtype>1||
       (hit.kind!=0&&hit.kind!=3&&hit.kind!=4)||
       (hit.kind==0&&hit.pair!=0x80000000U)||
       (hit.kind==3&&hit.pair>=0x20000000U)||
       (hit.kind==4&&(hit.pair&0xe0000000U)!=0xc0000000U)||
       !std::isfinite(hit.slide)||std::abs(hit.slide)>100000.F)return false;
    for(float v:hit.point)if(!std::isfinite(v)||std::abs(v)>1000000.F)return false;
    for(float v:hit.impulse)if(!std::isfinite(v)||std::abs(v)>1000000.F)return false;
    for(float v:hit.forward)if(!std::isfinite(v)||std::abs(v)>2.F)return false;
    for(float v:hit.up)if(!std::isfinite(v)||std::abs(v)>2.F)return false;
    return true;
}
struct LanRaceFrame {
    std::uint32_t step=0;
    std::int32_t world_ticks=0,race_ticks=0,start_ticks=0,countdown_start=0;
    std::uint8_t stage=3,outcome=0,countdown=0;
    bool go=false;
    // Host latches this only after both terminal records and driver holds.
    // It is a UI handoff, not a replacement race outcome or a physics step.
    bool finish_ready=false;
    std::array<LanCarFrame,2> cars{};
    bool statistics_valid=false;
    std::array<RaceStatisticsSample,2> statistics{};
    LanGuestSound sound;
};
struct LanMessage {
    LanMessageKind kind=LanMessageKind::hello;
    std::uint32_t session=0,sequence=0,ack=0,config=kLanConfig;
    LanRaceOptions race;
    bool launch=false;
    LanRide guest_ride;
    bool guest_ready=false;
    GamepadState input;
    LanRaceFrame frame;
};
bool lan_encode(const LanMessage&,std::vector<std::uint8_t>&,std::string&);
bool lan_decode(const std::uint8_t*,std::size_t,LanMessage&,std::string&);
// Serial arithmetic admits wraparound and rejects duplicates/old datagrams.
bool valid_lan_frame(const LanRaceFrame&) noexcept;
bool lan_newer(std::uint32_t value,std::uint32_t previous) noexcept;
}
