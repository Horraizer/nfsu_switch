#include "nfsu/race_particles.h"
#include "nfsu/sha256.h"
#include "../src/effect_layout.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}

std::string frame_hash(const nfsu::RaceParticles& particles) {
    nfsu::RenderOptions options;
    options.width=320; options.height=180;
    options.camera.distance=5;
    options.camera.target={0,0,0};
    std::vector<unsigned char> rgba(options.width*options.height*4);
    for (std::size_t i=0; i<rgba.size(); i+=4) {
        rgba[i]=20; rgba[i+1]=30; rgba[i+2]=40; rgba[i+3]=255;
    }
    std::string error;
    check(nfsu::draw_race_particles(rgba,options,particles,error),"particle image failed");
    return nfsu::sha256_hex(nfsu::sha256(rgba.data(),rgba.size()));
}

nfsu::VehicleTrackTelemetry sample(std::uint64_t step) {
    nfsu::VehicleTrackTelemetry t;
    t.step=step;
    t.orientation.w=1;
    t.position={0,0,0.45};
    t.velocity={8,0,0};
    for (auto& wheel : t.model.wheels) {
        wheel.contact=true;
        wheel.surface=1;
        wheel.effect_slip_velocity={8.0F,6.0F};
    }
    return t;
}
} // namespace

int main() {
    try {
        {
            using namespace nfsu;
            using effect_layout::Layout;
            TexturePackSet packs;
            auto& records = packs.packs.emplace_back().textures;
            auto& beam = records.emplace_back();
            beam.name="HEADLIGHTS2"; beam.hash=0x46CE4E4EU; beam.valid=true;
            beam.width=64; beam.height=32;
            check(effect_layout::identify(packs)==Layout::gc,"GC headlight");
            records.push_back(beam);
            check(effect_layout::identify(packs)==Layout::invalid,"ambiguous headlight");
            RenderTexture dust;
            dust.hash=0x454D2975U; dust.width=dust.height=64; dust.valid=true;
            dust.rgba.resize(64*64*4);
            dust.rgba[4]=77;
            dust.rgba.back()=123;
            constexpr auto id=RaceParticleAtlas::dust;
            check(!effect_layout::fit(dust,Layout::regular,id),"small PC dust");
            check(!effect_layout::fit(dust,Layout::ps2,id),"small PS2 dust");
            check(effect_layout::fit(dust,Layout::gc,id) && dust.usable() &&
                  dust.width==256 && dust.height==256 && dust.rgba[12]==0 &&
                  dust.rgba[16]==77 && dust.rgba[(3*256+7)*4]==77 &&
                  dust.rgba[8*4]==0 && dust.rgba.back()==123,"GC particle boundaries");
            dust.width=dust.height=128;
            dust.rgba.resize(128*128*4-1);
            check(!effect_layout::fit(dust,Layout::ps2,id),"truncated PS2 dust");
            dust.rgba.push_back(63);
            check(effect_layout::fit(dust,Layout::ps2,id) && dust.rgba.back()==63,
                  "PS2 native dust");
        }
        nfsu::VehicleSpec spec;
        for (std::size_t wheel=0; wheel<4; ++wheel) {
            spec.handling.wheels[wheel].longitudinal=wheel<2?1.0F:-1.0F;
            spec.handling.wheels[wheel].lateral=wheel%2?0.65F:-0.65F;
            spec.handling.wheels[wheel].radius=0.30F;
        }
        nfsu::RaceParticles a,b;
        for (std::uint64_t step=1; step<=48; ++step) {
            const auto t=sample(step);
            a.advance(t,spec); b.advance(t,spec);
        }
        check(a.smoke_count()>0 && a.smoke_count()<=nfsu::kRaceSmokeLimit,
              "sliding did not produce bounded tyre smoke");
        check(a.spark_count()==0,"sliding produced sparks without impact");
        const auto smoke_hash=frame_hash(a);
        std::cout << "smoke-frame-sha256 " << smoke_hash << '\n';
        // A sliding tyre at fixed step 48. The hash pins the soft blended
        // quad and its step-derived drift in the CPU reference image.
        check(smoke_hash=="AF8DA763BC94DFAC4AE58BFFB6CAF1C3266F2F85D3DF6E37FB758952162C4E2A",
              "slide reference frame moved");
        check(smoke_hash==frame_hash(b),"identical steps produced different smoke frames");
        auto gap=sample(50);
        for (auto& wheel : gap.model.wheels) wheel.contact=false;
        a.advance(gap,spec);
        check(a.smoke_count()==0 && a.spark_count()==0,
              "step gap retained stale particles");
        nfsu::RaceParticles below;
        for (std::uint64_t step=1; step<=48; ++step) {
            auto t=sample(step);
            for (auto& wheel : t.model.wheels) wheel.effect_slip_velocity={3.0F,4.0F};
            below.advance(t,spec);
        }
        check(below.smoke_count()==0,"smoke threshold accepted equality");
        nfsu::RaceParticles timed;
        for (std::uint64_t step=1; step<=17; ++step) timed.advance(sample(step),spec);
        check(timed.smoke_count()==0,"smoke started before the original .15-second gate");
        for (std::uint64_t step=18; step<=24; ++step) {
            auto t=sample(step);
            for (auto& wheel : t.model.wheels) wheel.contact=false;
            timed.advance(t,spec);
        }
        timed.advance(sample(25),spec);
        timed.advance(sample(26),spec);
        check(timed.smoke_count()>0,"airborne wheel lost its original smoke timer");
        nfsu::RaceParticles distant, no_emitter;
        for (std::uint64_t step=1; step<=48; ++step) {
            distant.advance(sample(step),spec,150.0F);
            auto t=sample(step);
            for (auto& wheel : t.model.wheels) wheel.surface=17;
            no_emitter.advance(t,spec);
        }
        check(distant.smoke_count()==0,"smoke admitted the camera distance boundary");
        check(no_emitter.smoke_count()==0,"material with no skid effect emitted smoke");
        nfsu::RaceParticles wall;
        auto hit=sample(1);
        for (auto& wheel : hit.model.wheels) wheel.contact=false;
        hit.impulses=1; hit.impulse={3,0,0};
        hit.audio_contact_count=1;hit.audio_contacts[0].impulse=hit.impulse;
        hit.audio_contacts[0].point={-.85,0,.27};
        wall.advance(hit,spec);
        check(wall.smoke_count()==0 && wall.spark_count()==2,
              "wall impulse did not produce two sparks");
        check(wall.spark(0).origin.x==-.85&&wall.spark(0).origin.z==.27,"spark starts at actual solver witness");
        nfsu::RaceParticles displaced,absent;
        auto shifted=hit;shifted.audio_contacts[0].point={12,-7,3};displaced.advance(shifted,spec);
        check(displaced.spark_count()==2&&displaced.spark(0).origin.x==12&&displaced.spark(0).origin.y==-7&&displaced.spark(0).origin.z==3,
              "moving only the contact witness moves the burst without changing body or impulse");
        shifted.audio_contact_count=0;absent.advance(shifted,spec);
        check(absent.spark_count()==0,"missing witness does not invent a body-side spark origin");
        const auto spark_hash=frame_hash(wall);
        std::cout << "spark-frame-sha256 " << spark_hash << '\n';
        // A synthetic wall impulse at step 1: event1.txt has no hull hit.
        // This pins the additive burst without changing the replay input.
        check(spark_hash=="81E40F7D52F5AAC18E3A395BC27EC0B5D26663A19E25F3AB90C0D8F1A52236A3",
              "wall-hit reference frame moved");
        check(spark_hash!=frame_hash(below),"spark frame equals an empty frame");
        nfsu::RaceParticle legacy=wall.spark(0),micro=legacy;
        micro.solver_dt=1.0/240.0;
        nfsu::VehicleVec3 legacy_at,micro_at;double legacy_size=0,micro_size=0,legacy_alpha=0,micro_alpha=0;
        check(nfsu::race_particle_visual(legacy,legacy.born_step+12,legacy_at,legacy_size,legacy_alpha)&&
              nfsu::race_particle_visual(micro,micro.born_step+24,micro_at,micro_size,micro_alpha)&&
              legacy_at.x==micro_at.x&&legacy_at.y==micro_at.y&&legacy_at.z==micro_at.z&&
              legacy_size==micro_size&&legacy_alpha==micro_alpha,
              "doubling physics slices preserves particle age and fade in seconds");
        check(!nfsu::race_particle_visual(micro,micro.born_step+36,micro_at,micro_size,micro_alpha),
              "240Hz spark expires after unchanged .15 seconds");
        auto reset=sample(2);
        reset.reset=nfsu::VehicleTrackReset::zone;
        wall.advance(reset,spec);
        check(wall.smoke_count()==0 && wall.spark_count()==0,
              "reset retained stale particles");
        for (std::uint64_t step=49; step<=240; ++step) {
            auto t=sample(step);
            t.impulses=1; t.impulse={3,0,0};
            t.audio_contact_count=1;t.audio_contacts[0].impulse=t.impulse;t.audio_contacts[0].point={-.85,0,.27};
            a.advance(t,spec);
        }
        check(a.smoke_count()<=nfsu::kRaceSmokeLimit &&
              a.spark_count()<=nfsu::kRaceSparkLimit,
              "particle live cap exceeded");
        std::cout << "PASS: deterministic smoke and wall sparks; bounded live slots\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
