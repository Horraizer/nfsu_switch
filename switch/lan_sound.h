#pragma once
#include "nfsu/lan_protocol.h"
#include "nfsu/race_audio.h"
#include <algorithm>
#include <cmath>

namespace nfsu::audio {

inline std::array<float,3> sound_xyz(const VehicleVec3& v) {
    return {{float(v.x),float(v.y),float(v.z)}};
}

// The P1 snapshot already owns car 0 vs car 1. Only the network guest
// needs that pair again, with its impulse relative to the second car.
template<class Emit>
void second_driver_hits(const std::array<VehicleTrackTelemetry,kDriveStepsPerFrame>& rows,
                        const RacePairFrame& pairs,std::uint64_t tick,bool split,Emit emit) {
    if(!rows.back().step)return;
    for(const auto& row:rows)if(row.reset!=VehicleTrackReset::none)return;
    // Both streams are appended in solver order. Merge here so the
    // bounded wire history can use array order, without a new field.
    const auto count=pairs.step+1==tick?std::min(pairs.count,pairs.pairs.size()):0;
    std::size_t next=0;
    const auto emit_pairs=[&](std::uint32_t before) {
        while(next<count&&(!before||pairs.pairs[next].audio_order<before)) {
            CollisionContact hit;
            if(!listener_pair_hit(pairs.pairs[next++],1,rows.back().step,hit))continue;
            if(split&&hit.pair==0x80000000U)continue; // P1 owns this shared episode.
            emit(hit);
        }
    };
    for(const auto& row:rows) {
        for(std::size_t i=0;i<std::min(row.audio_contact_count,row.audio_contacts.size());++i) {
            const auto& c=row.audio_contacts[i];
            if(c.audio_order)emit_pairs(c.audio_order);
            CollisionContact hit{row.step,c.polygon,c.impulse,c.forward,c.up,c.slide_mps,3};
            hit.point=c.point;hit.point_valid=true;hit.audio_order=c.audio_order;
            emit(hit);
        }
    }
    emit_pairs(0);
}

inline void append_split_hits(RaceAudioSnapshot& snapshot,const RaceSession& world) {
    const auto& second=world.rival(0);
    snapshot.second_listener=CollisionSpatialFrame{sound_xyz(second.car().position),
        sound_xyz(second.camera().eye),sound_xyz(second.camera().forward)};
    snapshot.physics_step=std::max(snapshot.physics_step,second.telemetry().step);
    for(const auto& row:second.physics_telemetry())
        snapshot.second_collision_reset|=row.reset!=VehicleTrackReset::none;
    const auto first_count=snapshot.contact_count;
    second_driver_hits(second.physics_telemetry(),world.pair_contacts(),snapshot.tick,true,[&](CollisionContact hit) {
        if(snapshot.contact_count>=snapshot.contacts.size())return;
        hit.pair|=kSecondListenerBit;
        snapshot.contacts[snapshot.contact_count++]=hit;
    });
    if(first_count!=snapshot.contact_count)sort_collision_contacts(snapshot);
}

// Rolling history should retain a hit when a host packet is lost, without
// restarting the voice on the next presentation of the same solver step.
class GuestSoundHistory {
    LanGuestSound data_{};
public:
    const LanGuestSound& capture(const std::array<VehicleTrackTelemetry,kDriveStepsPerFrame>& rows,
                                  const RacePairFrame& pairs,std::uint64_t tick) {
        auto& s=data_;
        const auto newest=std::uint32_t(rows.back().step);
        if(newest==s.step)return s;
        if(newest<s.step)s={};
        const auto prior=s.step;
        s.step=newest;s.longitudinal={};s.lateral={};
        const auto end=std::remove_if(s.hits.begin(),s.hits.begin()+s.count,
            [newest](const auto& hit){return newest-hit.step>=36;});
        s.count=std::uint8_t(end-s.hits.begin());
        const auto& wheels=rows.back().model.wheels;
        const auto slip=[](double v){return std::isfinite(v)?float(std::min(1.,std::abs(v))):0.F;};
        for(unsigned i=0;i<wheels.size();++i)if(wheels[i].contact){
            s.longitudinal[i/2]=std::max(s.longitudinal[i/2],slip(wheels[i].slip_ratio));
            s.lateral[i/2]=std::max(s.lateral[i/2],slip(wheels[i].slip_lateral));
        }
        for(const auto& row:rows)if(row.reset!=VehicleTrackReset::none) {
            s.count=0;s.reset=newest;return s;
        }
        second_driver_hits(rows,pairs,tick,false,[&](const CollisionContact& c) {
            if(c.step<=prior||c.step>newest)return;
            if(!c.impulse.x&&!c.impulse.y&&!c.impulse.z&&!(c.slide_mps>0))return;
            const LanContactSound hit{std::uint32_t(c.step),c.pair,sound_xyz(c.impulse),sound_xyz(c.point),
                sound_xyz(c.forward),sound_xyz(c.up),float(c.slide_mps),c.other_kind,std::uint8_t(c.car_subtype)};
            if(!valid_lan_contact_sound(hit))return;
            if(s.count==s.hits.size()){
                std::move(s.hits.begin()+1,s.hits.end(),s.hits.begin());
                --s.count;
            }
            s.hits[s.count++]=hit;
        });
        return s;
    }
};

class GuestSoundPlayback {
    std::uint32_t last_=0;
public:
    void apply(const LanGuestSound& s,RaceAudioSnapshot& snapshot) {
        snapshot.physics_step=s.step;
        snapshot.collision_reset=s.reset>last_;
        snapshot.contacts_after_reset=snapshot.collision_reset&&s.step>s.reset;
        for(unsigned i=0;i<2;++i) {
            snapshot.axle_long_slip[i]=s.longitudinal[i];
            snapshot.axle_lateral_slip[i]=s.lateral[i];
            snapshot.wheel_slip=std::max({snapshot.wheel_slip,double(s.longitudinal[i]),double(s.lateral[i])});
        }
        const auto vec=[](const auto& v){return VehicleVec3{v[0],v[1],v[2]};};
        for(unsigned i=0;i<s.count&&i<s.hits.size()&&snapshot.contact_count<snapshot.contacts.size();++i) {
            const auto& hit=s.hits[i];
            if(hit.step<=last_||s.step-hit.step>=36)continue;
            auto& c=snapshot.contacts[snapshot.contact_count++];
            c={hit.step,hit.pair,vec(hit.impulse),vec(hit.forward),vec(hit.up),hit.slide,hit.kind};
            c.point=vec(hit.point);c.point_valid=true;c.car_subtype=hit.subtype;c.audio_order=i+1;
        }
        last_=std::max(last_,s.step);
    }
};
}
