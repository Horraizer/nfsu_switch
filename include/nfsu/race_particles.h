#pragma once

#include "nfsu/race_session.h"
#include "nfsu/scene.h"
#include "nfsu/track_ground.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nfsu {

// Visual state only. It is never encoded into RaceSession or fed into physics.
// Authored vehicle emitters run once per visual world frame, independently
// of solver slices. Particle lifetimes use the native1024Hz visual clock.
enum class RaceParticleKind : std::uint8_t { smoke, spark };
enum class RaceParticleAtlas : unsigned { smoke, sparks, dust, colored, water_spray, bottom_flash, gravel, glass, grass, wood, electrical, birds, fire, count };

struct RaceParticleAtlasInfo {
    const char* name;
    std::uint32_t hash;
    unsigned width, height, columns, rows, first_cell;
};
inline constexpr std::array<RaceParticleAtlasInfo,static_cast<unsigned>(RaceParticleAtlas::count)> kRaceParticleAtlases{{
    {"SMOKE_CS",       0x09DC04B3U, 128,128,4,4, 0},
    {"XE_SPARKSA",     0xA4C28190U, 256,128,4,2,16},
    {"SMOKEB_CS",      0x454D2975U, 256,256,4,4,24},
    {"SFX_SMOKE_A_CS", 0x0DE30D23U,  64, 64,2,2,40},
    {"DUSTA_CS",       0xA3C7BF15U, 256,128,4,2,44},
    {"HEADLIGHTGLOW",  0x3394FE62U, 128,128,1,1,84},
    {"XETT_GRAVELA",   0xCC770B05U, 128, 64,4,2,85},
    {"XETT_GLASSB",    0xB832243FU, 128, 64,4,2,93},
    {"XETT_GRASS",     0xEE5262A3U, 128, 64,4,2,101},
    {"XE_WOODSPLINTERSA",0x20C68659U,256,128,4,2,109},
    {"SFX_RJBSPARKS",  0x75B5D261U,  64, 32,4,2,52},
    {"FLOCKOFSEAGULLS",0x9F7A8CA3U, 128,128,4,4,60},
    {"FIREA_CS",       0xDD2BF79BU, 256,128,4,2,76},
}};
// The same grass bitmap also has a two-frame view for rear-wheel spew.
constexpr RaceParticleAtlasInfo kGrassWheelLayout{"XETT_GRASS",0xEE5262A3U,128,64,2,1,117};
constexpr unsigned kRaceParticleAtlasCells = 119;
constexpr std::size_t kRaceVehicleAtlasCount = static_cast<unsigned>(RaceParticleAtlas::electrical);
constexpr unsigned kRaceWaterPresetCount = 19;

enum class RaceParticleEffect : unsigned {
    fixture, road, rough_road, dirt, grass, blue, yellow, red, wall,
    water_first, purge_first = water_first + kRaceWaterPresetCount,
    purge_right, car_impact, road_spray, car_impact_smoke, bottom_flash, bottom_smoke, bottom_sparks, nitrous,
    loose_gravel, loose_dust, head_left, head_right, brake_left, brake_right,
    windshield, rear_glass, left_front, left_rear, right_front, right_rear,
    grass_contact, wall_glow, wood_contact, rough_a, rough_b, rough_wheel,
    dirt_gravel, dirt_dust, dirt_wheel, grass_wheel, count
};

inline bool is_driving_water_effect(RaceParticleEffect effect) noexcept {
    return effect>=RaceParticleEffect::water_first && effect<RaceParticleEffect::purge_first;
}

// Negative burst budget, PC4030E0/40396A: round each subtraction to float.
unsigned race_particle_burst_size(float strength,float interval) noexcept;

constexpr unsigned kFirstSurfaceFx=static_cast<unsigned>(RaceParticleEffect::loose_gravel);
constexpr unsigned kSurfaceFxCount=static_cast<unsigned>(RaceParticleEffect::count)-kFirstSurfaceFx;
inline const RaceParticleAtlasInfo& particle_layout(RaceParticleAtlas atlas,RaceParticleEffect effect) noexcept {
    return effect==RaceParticleEffect::grass_wheel?kGrassWheelLayout:kRaceParticleAtlases[unsigned(atlas)];
}

struct RaceParticlePreset {
    std::array<std::array<float,4>,4> rgba{};
    std::array<float,4> size{};
    float life=0, life_spread=0, speed=0, speed_spread=0;
    float arc=0, tilt=0, inherit=0, inherit_spread=0, gravity=0, drag=0;
    float interval=1;
    VehicleVec3 offset;
    RaceParticleAtlas atlas = RaceParticleAtlas::smoke;
    unsigned frame_period=0;
    bool random_start_cell=true;
    bool generic_draw=true; // Native40425E excludes one live road record.
    bool planar=false; // Native18, retained for bottom-out birth directions.
};

struct RaceParticle {
    RaceParticleKind kind = RaceParticleKind::smoke;
    std::uint8_t water_owner = 255; // Car0..3; pair and environment effects have no car owner.
    std::uint32_t water_node = 0;
    std::uint64_t born_step = 0;
    double solver_dt = kVehicleStepSeconds;
    double elapsed_seconds = -1; // Managed age after a world-dt transition.
    VehicleVec3 origin;
    VehicleVec3 velocity;
    double size = 0.0; // initial diameter in metres
    unsigned initial_cell = 0;
    RaceParticleEffect effect = RaceParticleEffect::fixture;
    unsigned life_ticks = 0, frame_period = 0, environment_preset = 0;
    RaceParticleAtlas atlas = RaceParticleAtlas::smoke;
    unsigned environment_source = 0;
    VehicleVec3 displacement;
};

constexpr std::size_t kRaceSmokeLimit = 16;
constexpr std::size_t kRaceWaterPool = 1000; // 40272B, shared native particle pool ceiling.
struct WaterParticleView {
    std::array<std::uint16_t,kRaceWaterPool> indices{};
    std::size_t count = 0;
};
constexpr std::size_t kRaceSparkLimit = 8;
constexpr std::size_t kRaceParticleLimit = kRaceSmokeLimit + kRaceSparkLimit; // Asset-free fixture.
constexpr std::size_t kRaceVehicleParticleDraws = 2; // Packed alpha and additive streams.
// Authored sources share the native ceiling and drop new births at capacity.
// The asset-free fixture alone retains its original small replacement pools.
struct RacePairFrame;

class RaceParticles {
public:
    bool load_presets(const std::vector<unsigned char>& global, std::string& error);
    bool load_environment(const std::vector<unsigned char>& track, std::string& error);
    bool load_environment(const std::filesystem::path& track, std::string& error);
    void reset() noexcept;
    bool load_exhaust(const std::vector<unsigned char>& global,std::string& error);
    void set_exhaust(unsigned owner,unsigned pipe,const VehicleVec3& marker,
                     const VehicleVec3& outlet_axis={}) noexcept;
    void advance_exhaust(const RaceSession& session,const RaceSession* second) noexcept;
    std::size_t exhaust_count() const noexcept { return exhaust_count_; }
    const RaceParticle& exhaust(std::size_t i) const noexcept { return exhaust_[i]; }
    std::uint64_t exhaust_bytes() const noexcept { return exhaust_.capacity()*sizeof(RaceParticle); }
    void advance_environment(std::uint64_t frame,const VehicleVec3& eye,const VehicleVec3* other_eye=nullptr) noexcept;
    std::size_t environment_emitter_count() const noexcept { return emitters_.size(); }
    std::size_t environment_draw_limit() const noexcept {
        return environment_draw_limit_;
    }
    std::uint64_t environment_bytes() const noexcept;
    std::size_t environment_alpha_count() const noexcept { return environment_alpha_count_; }
    std::size_t environment_additive_count() const noexcept { return environment_additive_count_; }
    const RaceParticle& environment_alpha(std::size_t i) const noexcept { return environment_alpha_[environment_order_[0][i]]; }
    const RaceParticle& environment_additive(std::size_t i) const noexcept { return environment_additive_[environment_order_[1][i]]; }
    // Native 404240 walks active placements, then each placement's children.
    template<class Visitor>
    void visit_environment(Visitor&& visit) const {
        for(std::size_t i=0;i<active_environment_count_;++i) {
            const auto& source=emitters_[active_environment_sources_[i]];
            const bool additive=environment_presets_[source.preset].additive;
            const auto& pool=additive?environment_additive_:environment_alpha_;
            const auto& order=environment_order_[additive];
            for(auto j=source.child_offset-source.children;j<source.child_offset;++j)
                visit(pool[order[j]]);
        }
    }
    bool visual(const RaceParticle& particle, VehicleVec3& position, double& diameter,
                double& opacity, std::array<unsigned,3>& rgb) const noexcept;
    void advance(const RaceSession& session,const RaceSession* second_driver=nullptr,bool vehicle_only=false) noexcept;
    void advance(const VehicleTrackTelemetry& step, const VehicleSpec& spec,
                 float camera_distance = 0, unsigned driving_surface = 0,
                 const TrackContactWorld* contact_world = nullptr, const VehicleVec3* camera_eye = nullptr,
                 const VehicleVec3* second_eye = nullptr) noexcept;
    void emit_car_impact_sparks(const RacePairFrame&,const VehicleVec3& eye,const VehicleVec3* other_eye=nullptr) noexcept;
    std::uint64_t step() const noexcept { return step_; }
    std::size_t smoke_count() const noexcept { return authored_?vehicle_alpha_count_:smoke_count_; }
    std::uint64_t vehicle_bytes() const noexcept { return vehicle_.capacity()*sizeof(RaceParticle); }
    WaterParticleView visible_water(const CameraFrame& camera) const noexcept;
    std::size_t water_count() const noexcept { return water_count_; }
    const RaceParticle& water(std::size_t i) const noexcept { return water_[i]; }
    std::size_t spark_count() const noexcept { return authored_?vehicle_spark_count_:spark_count_; }
    const RaceParticle& smoke(std::size_t i) const noexcept {
        return authored_?vehicle_[vehicle_order_[0][i]]:smoke_[i];
    }
    const RaceParticle& spark(std::size_t i) const noexcept {
        return authored_?vehicle_[vehicle_order_[1][i]]:sparks_[i];
    }
private:
    friend struct RaceParticleBirthProbe;
    struct EnvironmentPreset {
        RaceParticlePreset particle;
        VehicleVec3 offset, extent;
        float radius = 0, on_time = 0, on_spread = 0, off_time = 0, off_spread = 0, rate_spread = 0;
        float rate = 0;
        bool additive = false, planar = false, inherit_during_update = false;
    };
    struct EnvironmentEmitter {
        VehicleVec3 origin;
        std::array<VehicleVec3,3> basis;
        unsigned preset = 0;
        std::uint32_t seed = 0, random = 0;
        float remaining = 0, phase_time = 0;
        unsigned children = 0, child_offset = 0;
        bool active = true, listed = false, pending_list = false;
    };
    RaceParticle spawn_environment(EnvironmentEmitter&,const EnvironmentPreset&) const noexcept;
    void index_environment_children() noexcept;
    void advance_environment_phase(std::uint64_t,const VehicleVec3&,const VehicleVec3*,bool flames) noexcept;
    const RaceParticlePreset& preset_for(const RaceParticle&) const noexcept;
    void advance_water(double frame_dt) noexcept;
    void advance_vehicle(const VehicleTrackTelemetry&,const VehicleSpec&,float,unsigned,
        const TrackContactWorld*,const VehicleVec3*,const VehicleVec3*) noexcept;
    void advance_purge(const RaceSession&,unsigned actor=0) noexcept;
    bool emit_vehicle(const RaceParticle&) noexcept;
    void index_vehicle() noexcept;
    void reset_driver(unsigned actor) noexcept;
    void advance_track_events(const RaceSession&,float,const TrackContactWorld*,const VehicleVec3*,const VehicleVec3*,unsigned) noexcept;
    void finish_vehicle_frame(double dt) noexcept;
    void advance_authored_driver(const VehicleTrackTelemetry&,const VehicleSpec&,double,float,unsigned,
        const TrackContactWorld*,float human_distance,std::array<float,4>&,unsigned,const VehicleState* current=nullptr) noexcept;
    void emit_wheel_smoke(const VehicleTrackTelemetry&,const VehicleSpec&,float,
                          std::array<float,kVehicleWheelCount>&,std::uint64_t,bool,unsigned,double emission_dt=0) noexcept;
    std::array<VehicleVec3,2> purge_offsets_{};
    std::vector<RaceParticle> vehicle_;
    std::array<std::array<std::uint16_t,kRaceWaterPool>,2> vehicle_order_{};
    std::size_t vehicle_count_=0,vehicle_alpha_count_=0,vehicle_spark_count_=0;
    std::array<std::uint64_t,4> purge_frame_{},owner_resets_{},contact_steps_{};
    std::uint64_t vehicle_frame_=0;
    bool vehicle_frame_valid_=false;
    double vehicle_sample_seconds_=0;
    std::array<float,4> tyre_timers_{};
    std::vector<EnvironmentPreset> environment_presets_;
    std::vector<EnvironmentEmitter> emitters_;
    std::vector<unsigned> active_environment_sources_;
    std::size_t active_environment_count_ = 0, environment_draw_limit_ = 0;
    std::array<std::vector<std::uint16_t>,2> environment_order_;
    std::vector<RaceParticle> environment_alpha_;
    std::vector<RaceParticle> environment_additive_;
    std::size_t environment_alpha_count_ = 0, environment_additive_count_ = 0;
    std::uint64_t environment_frame_ = 0;
    std::array<RaceParticlePreset,static_cast<unsigned>(RaceParticleEffect::count)> presets_{};
    bool authored_ = false;
    std::array<RaceParticle, kRaceSmokeLimit> smoke_{};
    std::array<RaceParticle, kRaceSparkLimit> sparks_{};
    std::array<float,kVehicleWheelCount> smoke_timers_{};
    struct CarEmitter {
        std::array<VehicleVec3,3> basis;
        VehicleVec3 offset, extent;
        float radius = 0;
        unsigned marker = 0;
    };
    std::array<CarEmitter,kRaceWaterPresetCount> water_emitters_{};
    CarEmitter road_emitter_{};
    VehicleVec3 wall_extent_{};
    bool within_radius(const CarEmitter&,const VehicleVec3&) const noexcept;
    // Actual views for the per-emitter radius check, separate from the
    // human-actor distance used to authorize terrain effects.
    VehicleVec3 fx_eye_{},fx_other_{};
    bool have_view_=false,have_other_view_=false;
    float fx_distance_=0;
    std::array<CarEmitter,3> bottom_emitters_{};
    CarEmitter exhaust_emitter_{};
    std::array<CarEmitter,kSurfaceFxCount> surface_emitters_{};
    std::array<std::uint32_t,4> previous_damage_{};
    void emit_surface(RaceParticleEffect,float,unsigned,const VehicleVec3&,const VehicleQuat&,
                      const VehicleVec3&,const VehicleVec3&,unsigned salt=0) noexcept;
    void emit_damage(const RaceSession&,unsigned) noexcept;
    void emit_wheel_debris(const VehicleTrackTelemetry&,const VehicleSpec&,float,unsigned) noexcept;
    struct Outlet {
        VehicleVec3 marker{};
        std::array<VehicleVec3,3> basis{};
        bool oriented=false;
    };
    std::array<std::array<Outlet,3>,4> exhaust_markers_{};
    std::array<unsigned,4> exhaust_mask_{},exhaust_resets_{};
    std::array<std::uint32_t,4> exhaust_random_{};
    std::vector<RaceParticle> exhaust_;
    float exhaust_radius_=0;
    std::uint64_t exhaust_frame_=0;
    std::size_t exhaust_count_=0;
    bool exhaust_started_=false;
    std::size_t live_count() const noexcept {
        return vehicle_count_+environment_alpha_count_+environment_additive_count_+water_count_+exhaust_count_;
    }
    RaceParticle spawn_car_particle(const CarEmitter&,RaceParticleEffect,const VehicleVec3& body,
        const VehicleQuat&,const VehicleVec3& anchor,const VehicleVec3& carrier,std::uint32_t& random) const noexcept;
    RaceParticle spawn_bottom_particle(unsigned part,const VehicleVec3& body,const VehicleQuat&,
        const VehicleVec3& anchor,const VehicleVec3& carrier,std::uint32_t random) const noexcept;
    std::array<unsigned,kRaceWaterPresetCount> water_placement_order_{};
    std::array<std::uint32_t,kRaceWaterPresetCount> cached_water_node_{};
    std::uint64_t water_frame_ = 0;
    double water_sample_seconds_ = 0;
    struct SpraySource {
        TrackGroundCache ground;
        unsigned surface=0;
    };
    void emit_driving_spray(const VehicleTrackTelemetry&,const VehicleSpec&,float,unsigned,
        const TrackContactWorld*,SpraySource&,unsigned) noexcept;
    void emit_bottom_out(const VehicleTrackTelemetry&,const VehicleSpec&,float,unsigned,
        const TrackContactWorld*,SpraySource&,unsigned,const VehicleState* current=nullptr) noexcept;
    void emit_track_sparks(const VehicleTrackTelemetry&,float,const TrackContactWorld*,
        const VehicleVec3*,const VehicleVec3*,std::uint64_t,unsigned,
        const VehicleContactObservation* event=nullptr,unsigned event_index=0) noexcept;
    struct RivalSmokeState {
        SpraySource spray;
        std::array<float,kVehicleWheelCount> timers{};
        std::uint64_t step=0;
    };
    std::array<RivalSmokeState,3> rival_smoke_{};
    std::vector<RaceParticle> water_;
    std::size_t water_count_ = 0;
    SpraySource player_spray_;
    std::size_t smoke_count_ = 0;
    std::size_t spark_count_ = 0;
    std::uint64_t step_ = 0;
    double seconds_=0,last_solver_dt_=0;
    bool variable_time_=false;
};

// A particle's evaluated state at the most recently completed physics step.
// Asset-free reference fixture. Real races use RaceParticles::visual.
bool race_particle_visual(const RaceParticle& particle, std::uint64_t step,
                          VehicleVec3& position, double& diameter,
                          double& opacity) noexcept;

struct TexturePackSet;
using RaceParticleTextures = std::array<RenderTexture,kRaceParticleAtlases.size()>;

bool decode_race_particle_textures(const std::vector<unsigned char>& bytes,
                                   const TexturePackSet& packs, RaceParticleTextures& textures,
                                   std::string& error, bool environment = false,
                                   const std::vector<unsigned char>* global = nullptr,
                                   const TexturePackSet* global_packs = nullptr);
unsigned race_particle_atlas_cell(const RaceParticle& particle, std::uint64_t step) noexcept;

// Procedural fixture texel for the asset-free CPU renderer tests.
std::array<std::uint8_t,4> race_particle_texel(RaceParticleKind kind,
                                                unsigned x, unsigned y) noexcept;

// Reference overlay. Real races supply the same atlases as the GPU renderer.
bool draw_race_particles(std::vector<unsigned char>& rgba,
                         const RenderOptions& options,
                         const RaceParticles& particles,
                         std::string& error,
                         const Frame* track = nullptr,
                         const Frame* car = nullptr,
                         const RaceParticleTextures* textures = nullptr);

} // namespace nfsu
