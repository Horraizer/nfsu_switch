#include "nfsu/race_particles.h"
#include "nfsu/race_events.h"
#include "nfsu/player_powertrain.h"
#include "nfsu/texture_decode.h"
#include "effect_layout.h"

#include <algorithm>
#include <iterator>
#include <cmath>
#include <cstring>
#include <map>

namespace nfsu {
unsigned race_particle_burst_size(float budget,float interval) noexcept {
    if(!(budget>0) || !(interval>0))return 0;
    unsigned count=0;
    do { ++count;budget-=interval; } while(budget>=0 && count<kRaceWaterPool);
    return count;
}
namespace {
constexpr std::uint64_t kSmokeLife = 60;
constexpr std::uint64_t kSparkLife = 18;

struct WaterGroup {
    const char* name;
    unsigned count;
};
constexpr std::array<WaterGroup,4> kWaterGroups{{
    {"XETT_PUDDLE_DRSL",2}, {"XETT_PUDDLE_DR",3},
    {"XETT_DEEPWATER_DRSL",8}, {"XETT_DEEPWATER_DR",6},
}};
constexpr unsigned kWaterFirst = static_cast<unsigned>(RaceParticleEffect::water_first);
static_assert(kWaterGroups[0].count+kWaterGroups[1].count+
    kWaterGroups[2].count+kWaterGroups[3].count == kRaceWaterPresetCount);
bool water_surface(unsigned surface) noexcept { return surface==13 || surface==14; }
bool road_spray_surface(unsigned surface) noexcept {
    return (surface>=1 && surface<=3) || surface==7;
}

// 402E6D accepts a negative intensity as a fresh burst budget. It admits
// the initial particle even below one interval and resets the delay on exit.
unsigned burst_size(double strength, const RaceParticlePreset& preset) noexcept {
    return race_particle_burst_size(static_cast<float>(strength),preset.interval);
}

// 428722..4288CE. An airborne wheel skips the timer update; a grounded
// wheel below the speed band or beyond the camera gate resets it.
float wheel_smoke_strength(const VehicleWheelTelemetry& wheel, float dt,
                           float camera_distance, float& timer) noexcept {
    if (!wheel.contact) return 0;
    const auto& slip = wheel.effect_slip_velocity;
    const float speed = std::sqrt(slip[0]*slip[0] + slip[1]*slip[1]);
    const auto surface = wheel.surface;
    const bool has_effect = surface >= 1 && surface <= 16;
    const float minimum = has_effect ? 5.0F : (surface < 17 ? 50.0F :
                                               surface <= 21 ? 20.0F : 2.0F);
    if (!(camera_distance < 150.0F && speed > minimum)) {
        timer = 0;
        return 0;
    }
    timer += dt;
    if (!has_effect || timer < 0.15F) return 0;
    const float maximum = surface <= 7 ? 40.0F : 20.0F;
    const float ramp = timer < 0.7F ? 0.25F : timer < 2.0F ? 0.5F :
                       timer < 4.0F ? 0.75F : 1.0F;
    return std::min(1.0F, ((speed - minimum) / (maximum - minimum)) * ramp);
}

VehicleVec3 rotate(const VehicleQuat& q, const VehicleVec3& v) noexcept {
    const double xx = q.x*q.x, yy = q.y*q.y, zz = q.z*q.z;
    const double xy = q.x*q.y, xz = q.x*q.z, yz = q.y*q.z;
    const double wx = q.w*q.x, wy = q.w*q.y, wz = q.w*q.z;
    return {
        (1-2*(yy+zz))*v.x + 2*(xy-wz)*v.y + 2*(xz+wy)*v.z,
        2*(xy+wz)*v.x + (1-2*(xx+zz))*v.y + 2*(yz-wx)*v.z,
        2*(xz-wy)*v.x + 2*(yz+wx)*v.y + (1-2*(xx+yy))*v.z};
}

VehicleVec3 add(const VehicleVec3& a, const VehicleVec3& b) noexcept {
    return {a.x+b.x, a.y+b.y, a.z+b.z};
}

float distance_to_views(const VehicleVec3& point,const VehicleVec3& eye,
                        const VehicleVec3* other_eye) noexcept {
    const auto squared_distance=[&](const VehicleVec3& camera) {
        const double x=point.x-camera.x,y=point.y-camera.y,z=point.z-camera.z;
        return x*x+y*y+z*z;
    };
    const auto distance=squared_distance(eye);
    return static_cast<float>(std::sqrt(other_eye?
        std::min(distance,squared_distance(*other_eye)):distance));
}

// Stateless integer mixing. The step and wheel uniquely determine each
// direction; changing render frequency cannot change a particle.
std::uint32_t seed(std::uint64_t step, std::uint32_t wheel, std::uint32_t lane) noexcept {
    std::uint32_t x = static_cast<std::uint32_t>(step) ^
        static_cast<std::uint32_t>(step >> 32) ^ (wheel+1)*0x9E3779B9U ^
        (lane+1)*0x85EBCA6BU;
    x ^= x >> 16; x *= 0x7FEB352DU; x ^= x >> 15;
    x *= 0x846CA68BU; x ^= x >> 16;
    return x;
}

double jitter(std::uint64_t step, std::uint32_t wheel, std::uint32_t lane) noexcept {
    return static_cast<double>(seed(step,wheel,lane) & 0xFFFFU)/32767.5-1.0;
}

constexpr unsigned kParticleTicksPerSecond = 1024;

// PC 403A8D and Xbox 13B4A truncate the visual frame duration once.
double particle_clock_delta(double frame_dt) noexcept {
    return std::trunc(static_cast<float>(frame_dt)*kParticleTicksPerSecond)/kParticleTicksPerSecond;
}

double particle_age(const RaceParticle& p, std::uint64_t step) noexcept {
    return p.elapsed_seconds >= 0 ? p.elapsed_seconds :
        static_cast<double>(step - p.born_step) * p.solver_dt;
}

double particle_life(const RaceParticle& p) noexcept {
    return p.life_ticks ? double(p.life_ticks) / kParticleTicksPerSecond :
        (p.kind == RaceParticleKind::smoke ? kSmokeLife : kSparkLife) * kVehicleStepSeconds;
}

RaceParticleEffect smoke_effect(unsigned surface) noexcept {
    switch (surface) {
    case 4: return RaceParticleEffect::blue;
    case 5: return RaceParticleEffect::yellow;
    case 6: return RaceParticleEffect::red;
    case 8: case 9: return RaceParticleEffect::dirt;
    case 10: case 11: case 12: case 16: return RaceParticleEffect::rough_road;
    case 15: return RaceParticleEffect::grass;
    case 13: case 14: return RaceParticleEffect::fixture; // No skid preset in GLOBALB.
    default: return RaceParticleEffect::road;
    }
}

double next_particle_random(std::uint32_t& state) noexcept {
    state ^= state << 17;
    state ^= state >> 13;
    state ^= state << 5;
    return double(state & 0x7FFFFFFFU) / 2147483648.0;
}

VehicleVec3 sample_spawn_box(VehicleVec3 origin,const VehicleVec3& offset,const VehicleVec3& extent,
                            const std::array<VehicleVec3,3>& basis,std::uint32_t& random) noexcept {
    const double components[]{
        offset.x+(next_particle_random(random)-.5)*extent.x,
        offset.y+(next_particle_random(random)-.5)*extent.y,
        offset.z+(next_particle_random(random)-.5)*extent.z};
    for (unsigned k=0;k<3;++k) {
        origin.x+=components[k]*basis[k].x;
        origin.y+=components[k]*basis[k].y;
        origin.z+=components[k]*basis[k].z;
    }
    return origin;
}

float environment_phase(float duration,float spread,std::uint32_t& random) noexcept {
    if (!duration) return 0;
    const float range=duration*spread;
    const float unit=float(next_particle_random(random));
    return (duration-range)+unit*range;
}

void spawn_particle(RaceParticle& p, const RaceParticlePreset& preset,
                    RaceParticleEffect effect, const VehicleVec3& carrier,
                    VehicleVec3 axis, std::uint32_t random) noexcept {
    const auto& atlas = kRaceParticleAtlases[static_cast<unsigned>(preset.atlas)];
    p.effect = effect;
    p.atlas = preset.atlas;
    p.frame_period = preset.frame_period;
    const auto cell=next_particle_random(random);
    p.initial_cell=preset.random_start_cell?unsigned(cell*atlas.columns*atlas.rows):0;
    const auto sample = [&](float base, float spread) {
        return base * (1.0 - spread) + next_particle_random(random) * base * spread;
    };
    p.life_ticks = std::max(1U, static_cast<unsigned>(
        sample(preset.life,preset.life_spread) * kParticleTicksPerSecond));
    constexpr double radians = 3.14159265358979323846 / 180.0;
    const double angle = (next_particle_random(random) - .5) * preset.arc * radians;
    const double launch = sample(preset.speed,preset.speed_spread);
    const double inherited = sample(preset.inherit,preset.inherit_spread);
    const double tilt = (next_particle_random(random) - .5) * preset.tilt * radians;
    const double length = std::sqrt(axis.x*axis.x + axis.y*axis.y + axis.z*axis.z);
    if (length > 1e-6 && std::isfinite(length))
        axis = {axis.x/length,axis.y/length,axis.z/length};
    else
        axis = {0,0,1};
    const VehicleVec3 perpendicular = std::abs(axis.z) > .95 ? VehicleVec3{1,0,0} :
        VehicleVec3{-axis.y,axis.x,0};
    const double tangent_length = std::sqrt(perpendicular.x*perpendicular.x +
        perpendicular.y*perpendicular.y);
    const VehicleVec3 u{perpendicular.x/tangent_length,perpendicular.y/tangent_length,0};
    const VehicleVec3 v{-axis.z*u.y,axis.z*u.x,axis.x*u.y-axis.y*u.x};
    const double along = launch * std::cos(tilt);
    const double around = launch * std::sin(tilt);
    const double u_scale = around * std::cos(angle), v_scale = around * std::sin(angle);
    p.velocity = {axis.x*along+u.x*u_scale+v.x*v_scale+carrier.x*inherited,
                  axis.y*along+u.y*u_scale+v.y*v_scale+carrier.y*inherited,
                  axis.z*along+v.z*v_scale+carrier.z*inherited};
}

void update_packed_particle(RaceParticle& p,const RaceParticlePreset& preset,double frame_dt) noexcept {
    //403E36..404037 decodes the packed velocity each visual frame, applies
    //component drag and world gravity, moves, then packs the NEW velocity.
    const float dt=static_cast<float>(frame_dt),drag=preset.drag;
    const auto damp=[&](float v){return v-v*std::abs(v)*drag*dt;};
    const float x=damp(static_cast<float>(p.velocity.x));
    const float y=damp(static_cast<float>(p.velocity.y));
    const float old_z=static_cast<float>(p.velocity.z);
    const float z=old_z+(-old_z*std::abs(old_z)*drag-preset.gravity)*dt;
    const auto move=[&](double origin,double displacement,float v) {
        return double(float(float(origin+displacement)+v*dt))-origin;
    };
    p.displacement={move(p.origin.x,p.displacement.x,x),move(p.origin.y,p.displacement.y,y),
                    move(p.origin.z,p.displacement.z,z)};
    const float length=std::sqrt((z*z+y*y)+x*x);
    const float inverse=length>0?1.F/length:0;
    const float speed=float(std::min(65535U,unsigned(length*128.F)))/128.F;
    const auto component=[&](float v) {
        const int direction=static_cast<int>((v*inverse)*127.F);
        return float(float(direction)*(1.F/127.F))*speed;
    };
    p.velocity={component(x),component(y),component(z)};
}

template<typename Slots,typename Presets>
void update_particles(Slots& slots, std::size_t& count,
                      const Presets& presets, std::uint64_t step, double dt) noexcept {
    std::size_t keep = 0;
    for (std::size_t i=0; i<count; ++i) {
        auto& p = slots[i];
        if (step < p.born_step || particle_age(p,step) >= particle_life(p)) continue;
        if (p.life_ticks) {
            const auto& preset = presets(p);
            // Driving water uses the same original403A60 packed primitive.
            // Keeping an unpacked double velocity here accumulates metres of
            // drift even when the first position update appears correct.
            if(!p.environment_preset && (is_driving_water_effect(p.effect) ||
                (p.effect>=RaceParticleEffect::bottom_flash && p.effect<=RaceParticleEffect::bottom_sparks) ||
                p.effect==RaceParticleEffect::wall || unsigned(p.effect)>=kFirstSurfaceFx)) {
                update_packed_particle(p,preset,dt);slots[keep++]=p;continue;
            }
            const auto damp = [&](double value) {
                return value * std::max(0.0,1.0-preset.drag*std::abs(value)*dt);
            };
            p.velocity = {damp(p.velocity.x),damp(p.velocity.y),
                          damp(p.velocity.z)-preset.gravity*dt};
            p.displacement = add(p.displacement,{p.velocity.x*dt,p.velocity.y*dt,p.velocity.z*dt});
        }
        slots[keep++] = p;
    }
    count = keep;
}

template<std::size_t N>
void emit(std::array<RaceParticle,N>& slots, std::size_t& count,
          const RaceParticle& particle) noexcept {
    if (count == N) {
        for (std::size_t i=1; i<N; ++i) slots[i-1] = slots[i];
        --count;
    }
    slots[count++] = particle;
}
std::uint32_t word(const unsigned char* p) noexcept {
        return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
            (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
float number(const unsigned char* p) noexcept {
        float value;
        const auto bits = word(p);
        std::memcpy(&value,&bits,sizeof value);
        return value;
}

VehicleVec3 vector_at(const unsigned char* p) noexcept {
    return {number(p),number(p+4),number(p+8)};
}
bool finite_vector(const VehicleVec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool read_preset(RaceParticlePreset& preset, const unsigned char* record,
             const char* name, std::string& error) {
    const auto atlas = std::find_if(kRaceParticleAtlases.begin(),kRaceParticleAtlases.end(),
        [&](const auto& value) { return value.hash == word(record+0x0c); });
    const bool exhaust=word(record+0x0c)==0xB3095EB7U && word(record+8)==bin_hash("XES_NOS_FlameA");
    // XETT_GRASS has both a 4x2 contact grid and a 2x1 tire grid.
    const bool wheel_grass=word(record+8)==bin_hash("XETT_GrassSP_Grass") &&
        word(record+12)==kGrassWheelLayout.hash;
    if (wheel_grass ? (record[0x19]!=1 || record[0x1a]!=0) : exhaust ? (record[0x19]!=1 || record[0x1a]!=1) :
        (atlas == kRaceParticleAtlases.end() || record[0x19] > 2 || record[0x1a] > 2 ||
        (1U << record[0x19]) != atlas->columns || (1U << record[0x1a]) != atlas->rows)) {
        error = std::string("invalid atlas for particle group ") + name;
        return false;
    }
    if(!exhaust)preset.atlas = static_cast<RaceParticleAtlas>(atlas-kRaceParticleAtlases.begin());
    preset.random_start_cell=record[0x1c]!=0;
    preset.planar=record[0x18]!=0;
    //4041F0..40425E skips this key in the main and secondary view pass.
    //Keep its allocation, RNG, age and shared-pool occupancy intact.
    preset.generic_draw=word(record+8)!=bin_hash("XETT_RoadSDr_SprayA");
    preset.frame_period = record[0x1b] ? kParticleTicksPerSecond/record[0x1b] : 0;
    for (unsigned row=0; row<4; ++row) {
        preset.size[row] = number(record+0x140+row*16);
        for (unsigned c=0; c<4; ++c)
            preset.rgba[row][c] = number(record+0x100+row*16+c*4);
    }
    preset.life = number(record+0x38); preset.life_spread = number(record+0x3c);
    preset.speed = number(record+0x40); preset.speed_spread = number(record+0x44);
    preset.arc = number(record+0x48); preset.tilt = number(record+0x4c);
    preset.inherit = number(record+0x50); preset.inherit_spread = number(record+0x54);
    preset.gravity = number(record+0x84); preset.drag = number(record+0x88);
    const float rate = number(record+0x30);
    preset.interval = rate > 0 ? 1.0F/rate : 0.1F;
    const auto bounded = [](float v,float low,float high) { return v >= low && v <= high; };
    bool valid = bounded(preset.life,.001F,30) && bounded(preset.life_spread,0,1) &&
        bounded(preset.speed,0,100) && bounded(preset.speed_spread,0,1) &&
        bounded(preset.arc,0,360) && bounded(preset.tilt,0,360) &&
        bounded(preset.inherit,0,1) && bounded(preset.inherit_spread,0,1) &&
        bounded(preset.gravity,-50,50) &&
        // The authored loose gravel spray accelerates slightly (drag -0.05).
        bounded(preset.drag,word(record+8)==bin_hash("XETT_DrtRdDR_GravelA")?-.05F:0.F,10) && bounded(rate,0,240);
    for (unsigned row=0; row<4; ++row) {
        valid = valid && bounded(preset.size[row],-1000,1000);
        for (float v : preset.rgba[row]) valid = valid && bounded(v,-10000,10000);
    }
    if (!valid) error = std::string("invalid coefficients for particle group ") + name;
    return valid;
}
} // namespace

bool RaceParticles::load_exhaust(const std::vector<unsigned char>& global,std::string& error) {
    // PC 5697F1, 56C0F0: owner group -> emitter definition -> placement.
    // The XES_NOS_FlameA atlas is dedicated, not in the packed road sheet.
    const auto key=bin_hash("XES_NOS_FlameA");
    const auto find=[&](unsigned tag,unsigned version,unsigned stride,unsigned offset) {
        RaceChunkPayload chunk;
        std::vector<RaceTableIssue> issues;
        const unsigned char* found=nullptr;
        if(!find_race_chunk(global.data(),global.size(),tag,chunk,issues))return found;
        const auto header=(chunk.begin+15)&~std::uint64_t{15};
        if(header+16>chunk.end)return found;
        const auto* data=global.data()+header;
        const auto count=word(data+12);
        if(word(data+8)!=version || count>(chunk.end-header-16)/stride)return found;
        for(unsigned i=0;i<count;++i) {
            const auto* row=data+16+i*stride;
            if(word(row+offset)!=key)continue;
            if(found)return static_cast<const unsigned char*>(nullptr);
            found=row;
        }
        return found;
    };
    const auto* row=find(0x35021,4,0x220,8);
    const auto* placement=find(0x35020,5,0xc0,12);
    if(!row || !placement || word(row+0x10)!=bin_hash("CARFX_NITRO") ||
       word(row+0x0c)!=0xB3095EB7U || word(row+0x58)!=10 || !row[0x1e]) {
        error="invalid or missing CARFX_NITRO exhaust emitter";return false;
    }
    auto& preset=presets_[unsigned(RaceParticleEffect::nitrous)];
    if(!read_preset(preset,row,"CARFX_NITRO",error))return false;
    exhaust_radius_=number(row+0x80);
    auto& emitter=exhaust_emitter_;
    emitter.offset=vector_at(row+0x60);emitter.extent=vector_at(row+0x70);
    for(unsigned i=0;i<3;++i)emitter.basis[i]=vector_at(placement+0x30+i*16);
    if(!(exhaust_radius_>0 && std::isfinite(exhaust_radius_)) ||
       !finite_vector(emitter.offset) || !finite_vector(emitter.extent) ||
       !std::all_of(emitter.basis.begin(),emitter.basis.end(),finite_vector)) {
        error="invalid CARFX_NITRO placement";return false;
    }
    exhaust_.resize(kRaceWaterPool);
    return true;
}

void RaceParticles::set_exhaust(unsigned owner,unsigned pipe,const VehicleVec3& marker,
                                const VehicleVec3& axis) noexcept {
    if(owner>=exhaust_markers_.size() || pipe>=exhaust_markers_[owner].size() || !finite_vector(marker))return;
    auto& outlet=exhaust_markers_[owner][pipe];
    outlet.marker=marker;outlet.oriented=false;
    // MW side-pipe marker Z is the jet, X is horizontal. Construct this
    // frame once so the whole emitter (including its birth box) turns
    // with the pipe. Zero axes keep the original UG placement.
    const auto xy=std::hypot(axis.x,axis.y),length=std::hypot(xy,axis.z);
    if(xy>1e-6 && std::isfinite(length)) {
        const VehicleVec3 x{-axis.y/xy,axis.x/xy,0};
        const VehicleVec3 z{axis.x/length,axis.y/length,axis.z/length};
        outlet.basis={{x,{-z.z*x.y,z.z*x.x,z.x*x.y-z.y*x.x},z}};
        outlet.oriented=true;
    }
    exhaust_mask_[owner]|=1U<<pipe;
}

void RaceParticles::advance_exhaust(const RaceSession& world,const RaceSession* second) noexcept {
    if(exhaust_.empty())return;
    const auto frame=world.timing().step;
    if(exhaust_started_ && frame==exhaust_frame_)return; // Both split views share one world.
    if(!exhaust_started_ || frame<exhaust_frame_) {
        exhaust_count_=0;exhaust_random_={};exhaust_resets_={};
    }
    exhaust_frame_=frame;exhaust_started_=true;
    const auto& preset=presets_[unsigned(RaceParticleEffect::nitrous)];
    const auto dt=world.world_frame_seconds();
    const auto elapsed=particle_clock_delta(dt);
    const unsigned owners=unsigned(std::min<std::size_t>(4,world.rival_count()+1));
    const auto driver=[&](unsigned i)->const RaceSession& {return i?world.rival(i-1):world;};
    std::size_t keep=0;
    for(std::size_t i=0;i<exhaust_count_;++i) {
        auto& p=exhaust_[i];
        if(p.water_owner>=owners)continue;
        const auto& actor=driver(p.water_owner);
        if(exhaust_resets_[p.water_owner]!=actor.telemetry().resets)continue;
        p.elapsed_seconds+=elapsed;
        if(p.elapsed_seconds>=particle_life(p))continue;
        update_packed_particle(p,preset,dt);
        const auto& v=actor.car().velocity;
        p.displacement=add(p.displacement,{v.x*dt,v.y*dt,v.z*dt});
        exhaust_[keep++]=p;
    }
    exhaust_count_=keep;
    const auto* other=second?&second->camera().eye:nullptr;
    for(unsigned i=0;i<owners;++i) {
        const auto& actor=driver(i);
        exhaust_resets_[i]=actor.telemetry().resets;
        const auto& car=actor.car();
        const bool active=i==0 || &actor==second ? actor.nitrous_boosting() || actor.nitrous_purging()
            : world.timing().stage==RaceStage::racing && actor.nitrous().active;
        if(!active || !exhaust_mask_[i] || (i && !world.actor_visible(i)))continue;
        const auto& com=actor.spec().handling.centre_of_mass;
        const auto body=add(car.position,rotate(car.orientation,{-com[0],-com[1],-com[2]}));
        auto& random=exhaust_random_[i];
        if(!random)random=seed(frame,i,bin_hash("XES_NOS_FlameA"))|1U;
        for(unsigned pipe=0;pipe<3;++pipe) {
            if(!(exhaust_mask_[i]&(1U<<pipe)))continue;
            const auto& outlet=exhaust_markers_[i][pipe];
            const auto& marker=outlet.marker;
            if(distance_to_views(add(body,rotate(car.orientation,marker)),world.camera().eye,other)>exhaust_radius_)continue;
            auto emitter=exhaust_emitter_;
            if(outlet.oriented)emitter.basis=outlet.basis;
            // 428E4F -> 569A00 group 10 -> 402D30 negative unit budget.
            const auto count=race_particle_burst_size(1.F,preset.interval);
            for(unsigned j=0;j<count && live_count()<kRaceWaterPool;++j) {
                auto& p=exhaust_[exhaust_count_++];
                p=spawn_car_particle(emitter,RaceParticleEffect::nitrous,body,car.orientation,marker,car.velocity,random);
                p.water_owner=static_cast<std::uint8_t>(i);
                p.water_node=pipe;
                next_particle_random(random); // 4038E2 samples rate even with zero spread.
            }
        }
    }
}

bool RaceParticles::load_presets(const std::vector<unsigned char>& global, std::string& error) {
    RaceChunkPayload chunk;
    std::vector<RaceTableIssue> issues;
    if (!find_race_chunk(global.data(),global.size(),0x35021,chunk,issues)) {
        error = "GLOBALB.BUN has no particle preset chunk";
        return false;
    }
    const auto header = (chunk.begin + 15) & ~std::uint64_t{15};
    constexpr unsigned stride = 0x220;
    if (header + 16 > chunk.end || word(global.data()+header+8) != 4 ||
        word(global.data()+header+12) > (chunk.end-header-16)/stride) {
        error = "invalid GLOBALB.BUN particle preset table";
        return false;
    }
    constexpr const char* groups[]{
        "XETT_ROAD_SK","XETT_RRCSSW_SK","XETT_DIRTRD_SK","XETT_GRASS_SK",
        "XEM_ROADSKBLUE","XEM_ROADSKYELW","XEM_ROADSKRED","XECS_SOLID_WALL"
    };
    static_assert(std::size(groups)+1 == kWaterFirst);
    auto loaded = presets_;
    const auto rows = word(global.data()+header+12);
    const auto row_at = [&](unsigned row) { return global.data()+header+16+row*stride; };
    VehicleVec3 wall_extent{};
    for (unsigned effect=0; effect<std::size(groups); ++effect) {
        const auto* name = groups[effect];
        const auto hash = bin_hash(name);
        const unsigned char* record = nullptr;
        for (unsigned i=0; i<rows; ++i) {
            const auto* row = row_at(i);
            if (word(row+0x10) != hash ||
                (effect+1 == static_cast<unsigned>(RaceParticleEffect::wall) &&
                 word(row+0x08) != bin_hash("XECS_SolidWall_SprksA"))) continue;
            if (record) {
                error = std::string("ambiguous particle group ") + name;
                return false;
            }
            record = row;
        }
        if (!record) {
            error = std::string("missing particle group ") + name;
            return false;
        }
        if (!read_preset(loaded[effect+1],record,name,error)) return false;
        if(effect+1==unsigned(RaceParticleEffect::wall)) {
            wall_extent=vector_at(record+0x70);
            if(!finite_vector(wall_extent)){error="invalid wall spawn box";return false;}
        }
    }
    const auto car_sparks=bin_hash("XECI_Car_SprksA");
    const auto road_spray=bin_hash("XETT_ROAD_DR");
    const auto car_group=bin_hash("XECI_CAR");
    const auto radius=[&](CarEmitter& e,const unsigned char* row) {
        e.radius=number(row+0x80);
        if(e.radius>0 && std::isfinite(e.radius))return true;
        error="invalid car particle radius";return false;
    };
    CarEmitter road;std::uint32_t road_key=0;
    for (unsigned i=0;i<rows;++i) {
        const auto* row=row_at(i);
        const auto group=word(row+0x10);
        if (group==car_group) {
            const auto effect=word(row+0x08)==car_sparks ? RaceParticleEffect::car_impact :
                RaceParticleEffect::car_impact_smoke;
            if (!read_preset(loaded[static_cast<unsigned>(effect)],row,"XECI_CAR",error))
                return false;
        } else if (group==road_spray) {
            auto& preset=loaded[static_cast<unsigned>(RaceParticleEffect::road_spray)];
            if (!read_preset(preset,row,"XETT_ROAD_DR",error)) return false;
            if(road_key || word(row+0x58)!=0){error="invalid road marker0 preset";return false;}
            if(!radius(road,row))return false;
            road_key=word(row+8);road.offset=vector_at(row+0x60);road.extent=vector_at(row+0x70);
        }
    }
    for (auto effect : {RaceParticleEffect::car_impact,RaceParticleEffect::car_impact_smoke,
                        RaceParticleEffect::road_spray}) {
        if (loaded[static_cast<unsigned>(effect)].life==0) {
            error="missing authored road spray or car collision preset";
            return false;
        }
    }
    // 569A00 copies each placement's rotation and replaces its translation
    // with the selected car marker. The translation in GLOBALB is an editor
    // position. Joining by the preset key also works with reordered records.
    RaceChunkPayload placements;
    if (!find_race_chunk(global.data(),global.size(),0x35020,placements,issues)) {
        error="missing car effect placements"; return false;
    }
    const auto ph=(placements.begin+15)&~std::uint64_t{15};
    if (ph+16>placements.end || word(global.data()+ph+8)!=5 ||
        word(global.data()+ph+12)>(placements.end-ph-16)/0xc0) {
        error="invalid car effect placement table"; return false;
    }
    //569A00 keeps the stock placement orientation. Marker0 replaces only
    // its editor translation with the body origin;402D30 samples the box.
    bool have_road=false;
    for(unsigned j=0;j<word(global.data()+ph+12);++j) {
        const auto* entry=global.data()+ph+16+0xc0*j;
        if(word(entry+12)!=road_key)continue;
        if(have_road){error="ambiguous road placement";return false;}
        have_road=true;
        for(unsigned k=0;k<3;++k)road.basis[k]=vector_at(entry+0x30+16*k);
    }
    if(!have_road || !finite_vector(road.offset) || !finite_vector(road.extent) ||
       !std::all_of(road.basis.begin(),road.basis.end(),finite_vector)) {
        error="missing or invalid road placement vectors";return false;
    }
    // The dispatch table uses named presets, never GLOBALB row numbers.
    // Car emitters use the placement axes and replace the editor position.
    struct Extra {const char* group;const char* name;unsigned marker;};
    constexpr Extra extra[]{
        {"XEBO_DIRT","XEBO_ROAD_DirtA01",2},{"XEBO_DIRT","XEBO_ROAD_SmokeA01",0},
        {"CARFX_BREAK_HEADLIGHT_LEFT","XECD_Headlight_LEFT_Glass",20},
        {"CARFX_BREAK_HEADLIGHT_RIGHT","XECD_Headlight_RIGHT_Glass",21},
        {"CARFX_BREAK_BRAKELIGHT_LEFT","XECD_BrakeLight_LEFT_Glass",22},
        {"CARFX_BREAK_BRAKELIGHT_RIGHT","XECD_BrakeLight_RIGHT_Glass",23},
        {"CARFX_BREAK_WINDSHIELD","XECD_WindShieldA",12},
        {"CARFX_BREAK_WINDOW_REAR","XECD_WindowRearA",13},
        {"CARFX_BREAK_WINDOW_LEFT_FRONT","XECD_Window_LEFT_FRONT_Glass",14},
        {"CARFX_BREAK_WINDOW_LEFT_REAR","XECD_Window_LEFT_REAR_Glass",15},
        {"CARFX_BREAK_WINDOW_RIGHT_FRONT","XECD_Window_RIGHT_FRONT_Glass",16},
        {"CARFX_BREAK_WINDOW_RIGHT_REAR","XECD_Window_RIGHT_REAR_Glass",17},
        {"XECS_GRASS","XECS_Grass_GrassA",0},{"XECS_SOLID_WALL","XECS_SolidWall_GlowA",0},
        {"XECS_WOOD_WALL","XECS_WoodWall_SpltrA",0},
        {"XETT_RRCSSW_DR","XETT_CRSdr_SmkA_01",0},{"XETT_RRCSSW_DR","XETT_CRSdr_SmkA_02",0},
        {"XETT_RRCSSW_SP","XETT_CRSsp_SmkA_01",0},
        {"XETT_DIRTRD_DR","XETT_DrtRdDR_GravelA",2},{"XETT_DIRTRD_DR","XETT_DrtRdDR_Smoke",2},
        {"XETT_DIRTRD_SP","XETT_DrtRdSp_Gravel",0},{"XETT_GRASS_SP","XETT_GrassSP_Grass",0}
    };
    static_assert(std::size(extra)==kSurfaceFxCount);
    std::array<CarEmitter,kSurfaceFxCount> additions{};
    for(unsigned i=0;i<additions.size();++i) {
        const auto key=bin_hash(extra[i].name);
        const unsigned char* record=nullptr;const unsigned char* placement=nullptr;
        for(unsigned j=0;j<rows;++j)if(word(row_at(j)+8)==key) {
            if(record){error="ambiguous surface preset";return false;}
            record=row_at(j);
        }
        for(unsigned j=0;j<word(global.data()+ph+12);++j) {
            const auto* entry=global.data()+ph+16+0xc0*j;
            if(word(entry+12)!=key)continue;
            if(placement){error="ambiguous surface placement";return false;}
            placement=entry;
        }
        if(!record || !placement || word(record+16)!=bin_hash(extra[i].group) ||
           word(record+0x58)!=extra[i].marker) {
            error=std::string("invalid placement for ")+extra[i].name;return false;
        }
        if(!read_preset(loaded[kFirstSurfaceFx+i],record,extra[i].name,error))return false;
        if(!radius(additions[i],record))return false;
        auto& e=additions[i];e.marker=word(record+0x58);
        e.offset=vector_at(record+0x60);e.extent=vector_at(record+0x70);
        for(unsigned k=0;k<3;++k)e.basis[k]=vector_at(placement+0x30+16*k);
        if(!finite_vector(e.offset)||!finite_vector(e.extent)||
           !std::all_of(e.basis.begin(),e.basis.end(),finite_vector)) {
            error="invalid particle placement vectors";return false;
        }
    }
    //428C4D dispatches the surface's bottom-out group.569A00 uses each
    //descriptor's marker, placement basis and spawn box, not the hull contact.
    constexpr const char* bottom_names[]{"XEBO_ROAD_FlashA","XEBO_ROAD_SmokeA","XEBO_ROAD_SprksA"};
    constexpr auto bottom_first=static_cast<unsigned>(RaceParticleEffect::bottom_flash);
    std::array<CarEmitter,3> bottom{};
    for(unsigned part=0;part<bottom.size();++part) {
        const auto key=bin_hash(bottom_names[part]);const unsigned char* record=nullptr;
        for(unsigned j=0;j<rows;++j)if(word(row_at(j)+8)==key) {
            if(record){error="ambiguous bottom-out preset";return false;}record=row_at(j);
        }
        if(!record || word(record+0x10)!=bin_hash("XEBO_ROAD") || word(record+0x58)>4) {
            error="missing or invalid bottom-out preset";return false;
        }
        if(!read_preset(loaded[bottom_first+part],record,bottom_names[part],error))return false;
        if(!radius(bottom[part],record))return false;
        auto& emitter=bottom[part];emitter.marker=word(record+0x58);
        emitter.offset=vector_at(record+0x60);emitter.extent=vector_at(record+0x70);
        const unsigned char* placement=nullptr;
        for(unsigned j=0;j<word(global.data()+ph+12);++j) {
            const auto* entry=global.data()+ph+16+0xc0*j;
            if(word(entry+12)!=key)continue;
            if(placement){error="ambiguous bottom-out placement";return false;}placement=entry;
        }
        if(!placement){error="missing bottom-out placement";return false;}
        for(unsigned k=0;k<3;++k)emitter.basis[k]=vector_at(placement+0x30+16*k);
        if(!finite_vector(emitter.offset)||!finite_vector(emitter.extent)||
           !std::all_of(emitter.basis.begin(),emitter.basis.end(),finite_vector)) {
            error="invalid bottom-out placement vectors";return false;
        }
    }
    auto water=water_emitters_;
    std::array<unsigned,kRaceWaterPresetCount> order{},placement_indices{};
    unsigned effect = kWaterFirst;
    for (const auto& group : kWaterGroups) {
        const auto hash = bin_hash(group.name);
        const unsigned group_begin=effect-kWaterFirst;
        const unsigned end = effect + group.count;
        for (unsigned i=0; i<rows; ++i) {
            const auto* row = row_at(i);
            if (word(row+0x10) != hash) continue;
            const auto wheel = word(row+0x58);
            if (effect == end || wheel == 0 || wheel > kVehicleWheelCount) {
                error = std::string("invalid water emitter list ") + group.name;
                return false;
            }
            auto& preset = loaded[effect++];
            if (!read_preset(preset,row,group.name,error)) return false;
            auto& emitter=water[effect-kWaterFirst-1];
            if(!radius(emitter,row))return false;
            emitter.marker=wheel-1;
            emitter.offset=vector_at(row+0x60);
            emitter.extent=vector_at(row+0x70);
            const auto key=word(row+8);
            const unsigned char* placement=nullptr;
            for (unsigned j=0;j<word(global.data()+ph+12);++j) {
                const auto* entry=global.data()+ph+16+0xc0*j;
                if (word(entry+12)!=key) continue;
                if (placement) { error="ambiguous water placement"; return false; }
                placement=entry;
                const unsigned index=effect-kWaterFirst-1;
                order[index]=index;
                placement_indices[index]=j;
            }
            if (!placement) { error="missing water placement"; return false; }
            for (unsigned j=0;j<3;++j) emitter.basis[j]=vector_at(placement+0x30+16*j);
            const auto finite=[](const VehicleVec3& v) {
                return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
            };
            if (!finite(emitter.extent)||!finite(emitter.offset)||
                !std::all_of(emitter.basis.begin(),emitter.basis.end(),finite)) {
                error="invalid water placement vectors"; return false;
            }
        }
        if (effect != end) {
            error = std::string("incomplete water emitter list ") + group.name;
            return false;
        }
        std::sort(order.begin()+group_begin,order.begin()+(end-kWaterFirst),
            [&](unsigned a,unsigned b){return placement_indices[a]<placement_indices[b];});
    }
    constexpr auto purge_first = static_cast<unsigned>(RaceParticleEffect::purge_first);
    constexpr auto purge_group = "CARFX_NOS_BLOWOFF";
    const auto purge_hash=bin_hash(purge_group);
    std::array<VehicleVec3,2> offsets{};
    unsigned purge_count = 0;
    for (unsigned i=0; i<rows; ++i) {
        const auto* row = row_at(i);
        if (word(row+0x10) != purge_hash) continue;
        if (purge_count==offsets.size()) {
            error = "ambiguous nitrous purge emitters";
            return false;
        }
        if (!read_preset(loaded[purge_first+purge_count],row,purge_group,error)) return false;
        // Car FX assets store lateral, vertical and longitudinal coordinates.
        const VehicleVec3 offset{number(row+0x68),number(row+0x60),number(row+0x64)};
        if (!(std::abs(offset.x)<10 && std::abs(offset.y)<10 && std::abs(offset.z)<10)) {
            error = "invalid nitrous purge emitter position";
            return false;
        }
        offsets[purge_count++] = offset;
    }
    if (purge_count!=offsets.size()) {
        error = "missing nitrous purge emitters";
        return false;
    }
    water_.resize(kRaceWaterPool);
    vehicle_.resize(kRaceWaterPool);
    wall_extent_=wall_extent;surface_emitters_=additions;
    water_emitters_=water;road_emitter_=road;bottom_emitters_=bottom;
    water_placement_order_=order;
    purge_offsets_ = offsets;
    presets_ = loaded;
    authored_ = true;
    reset();
    error.clear();
    return true;
}

bool RaceParticles::load_environment(const std::filesystem::path& path, std::string& error) {
    std::vector<unsigned char> track;
    std::vector<RaceTableIssue> issues;
    if (!load_race_image(path,track,issues)) {
        error = "cannot read track particle data";
        return false;
    }
    return load_environment(track,error);
}

bool RaceParticles::load_environment(const std::vector<unsigned char>& track, std::string& error) {
    constexpr std::uint32_t preset_tag = 0x35021, emitter_tag = 0x35020;
    constexpr std::size_t preset_stride = 0x220, emitter_stride = 0xc0;
    const auto table = [&](std::uint32_t tag, unsigned version, std::size_t stride,
                           unsigned& count) -> const unsigned char* {
        RaceChunkPayload chunk;
        std::vector<RaceTableIssue> issues;
        if (!find_race_chunk(track.data(),track.size(),tag,chunk,issues)) return nullptr;
        const auto header = (chunk.begin+15)&~std::uint64_t{15};
        if (header+16>chunk.end || word(track.data()+header+8)!=version) return nullptr;
        count=word(track.data()+header+12);
        if (count>(chunk.end-header-16)/stride) return nullptr;
        return track.data()+header+16;
    };
    unsigned emitter_count=0, preset_count=0;
    const auto* placements=table(emitter_tag,5,emitter_stride,emitter_count);
    const auto* definitions=table(preset_tag,4,preset_stride,preset_count);
    if (!placements || !definitions) {
        error="invalid track particle tables";
        return false;
    }
    std::map<std::uint32_t,const unsigned char*> definition_by_key;
    for (unsigned i=0;i<preset_count;++i) {
        const auto* row=definitions+i*preset_stride;
        if (!definition_by_key.emplace(word(row+8),row).second) {
            error="duplicate track particle preset";
            return false;
        }
    }
    std::map<std::uint32_t,unsigned> preset_by_key;
    std::vector<EnvironmentPreset> presets;
    std::vector<EnvironmentEmitter> emitters;
    emitters.reserve(emitter_count);
    for (unsigned i=0;i<emitter_count;++i) {
        const auto* row=placements+i*emitter_stride;
        const auto key=word(row+12);
        const auto definition=definition_by_key.find(key);
        if (word(row+0x10)!=1 || definition==definition_by_key.end()) {
            error="unresolved or unsupported track particle placement";
            return false;
        }
        const auto inserted=preset_by_key.emplace(key,static_cast<unsigned>(presets.size()));
        if (inserted.second) {
            const auto* data=definition->second;
            EnvironmentPreset preset;
            if (!read_preset(preset.particle,data,"track emitter",error)) return false;
            preset.offset=vector_at(data+0x60);
            preset.extent=vector_at(data+0x70);
            preset.radius=number(data+0x80);
            preset.on_time=number(data+0x20);
            preset.on_spread=number(data+0x24);
            preset.off_time=number(data+0x28);
            preset.off_spread=number(data+0x2c);
            preset.rate=number(data+0x30);
            preset.rate_spread=number(data+0x34);
            preset.planar=data[0x18]!=0;
            preset.inherit_during_update=data[0x1e]!=0;
            preset.additive=preset.particle.atlas==RaceParticleAtlas::electrical ||
                            preset.particle.atlas==RaceParticleAtlas::fire;
            if (!(finite_vector(preset.offset) && finite_vector(preset.extent) && preset.radius>0 && preset.radius<=10000 && preset.on_time>=0 && preset.on_time<=60 &&
                  preset.on_spread>=0 && preset.on_spread<=1 && preset.off_time>=0 && preset.off_time<=60 &&
                  preset.off_spread>=0 && preset.off_spread<=1 &&
                  preset.rate_spread>=0 && preset.rate_spread<=1)) {
                error="invalid track particle scheduling data";
                return false;
            }
            presets.push_back(preset);
        }
        EnvironmentEmitter emitter;
        emitter.origin=vector_at(row+0x60);
        for(unsigned i=0;i<emitter.basis.size();++i)emitter.basis[i]=vector_at(row+0x30+16*i);
        if (!finite_vector(emitter.origin) || !std::all_of(emitter.basis.begin(),emitter.basis.end(),finite_vector)) {
            error="invalid track particle transform";
            return false;
        }
        emitter.preset=inserted.first->second;
        emitter.seed=seed(word(row+8),i,key)|1U;
        emitters.push_back(emitter);
    }
    environment_presets_=std::move(presets);
    emitters_=std::move(emitters);
    const auto capacity=emitters_.empty()?0:kRaceWaterPool;
    environment_alpha_.resize(capacity);
    environment_additive_.resize(capacity);
    active_environment_sources_.resize(emitters_.size());
    const std::size_t additives=std::count_if(emitters_.begin(),emitters_.end(),[&](const auto& e) {
        return environment_presets_[e.preset].additive;
    });
    // Alternating fixed-pipeline slots start with alpha. The first may be
    // skipped. A change of blend always consumes a different live source.
    const auto minority=std::min(additives,emitters_.size()-additives);
    environment_draw_limit_=emitters_.empty()?0:std::min(emitters_.size()+1,2*minority+2);
    for(auto& order:environment_order_)order.resize(capacity);
    reset();
    error.clear();
    return true;
}

std::uint64_t RaceParticles::environment_bytes() const noexcept {
    return environment_presets_.capacity()*sizeof(EnvironmentPreset)+
           emitters_.capacity()*sizeof(EnvironmentEmitter)+active_environment_sources_.capacity()*sizeof(unsigned)+
           (environment_order_[0].capacity()+environment_order_[1].capacity())*sizeof(std::uint16_t)+
           (environment_alpha_.capacity()+environment_additive_.capacity())*sizeof(RaceParticle);
}

const RaceParticlePreset& RaceParticles::preset_for(const RaceParticle& p) const noexcept {
    return p.environment_preset ? environment_presets_[p.environment_preset-1].particle :
                                 presets_[static_cast<unsigned>(p.effect)];
}

RaceParticle RaceParticles::spawn_environment(EnvironmentEmitter& source,const EnvironmentPreset& params) const noexcept {
    const auto& preset=params.particle;
    auto& random=source.random;
    // 4030E0: choose the launch orientation before drawing the position.
    const auto angle=[&](float span) {
        const auto degrees=(next_particle_random(random)-.5)*span;
        return static_cast<std::uint16_t>(static_cast<int>(degrees*65536.0)/360);
    };
    const auto cs=[](std::uint16_t a){return player_angle_sin(static_cast<std::uint16_t>(a+0x4000));};
    const auto x=angle(preset.tilt);
    VehicleVec3 direction;
    if(params.planar) {
        const auto turn=angle(360);
        const double horizontal=cs(turn);
        const std::array<double,3> local{horizontal*cs(x),player_angle_sin(turn),-horizontal*player_angle_sin(x)};
        for(unsigned i=0;i<3;++i)direction=add(direction,{local[i]*source.basis[i].x,
            local[i]*source.basis[i].y,local[i]*source.basis[i].z});
    } else {
        const auto y=angle(preset.tilt);
        const auto z=angle(preset.tilt);
        const auto& up=source.basis[2];
        const double rx=cs(x)*up.y-player_angle_sin(x)*up.z;
        const double rz=player_angle_sin(x)*up.y+cs(x)*up.z;
        const double horizontal=cs(y)*up.x+player_angle_sin(y)*rz;
        direction={cs(z)*horizontal-player_angle_sin(z)*rx,player_angle_sin(z)*horizontal+cs(z)*rx,
                   -player_angle_sin(y)*up.x+cs(y)*rz};
    }
    RaceParticle p;
    p.kind=params.additive?RaceParticleKind::spark:RaceParticleKind::smoke;
    p.born_step=step_;
    p.elapsed_seconds=0;
    p.environment_preset=source.preset+1;
    p.environment_source=static_cast<unsigned>(&source-emitters_.data());
    p.atlas=preset.atlas;
    p.frame_period=preset.frame_period;
    p.origin=sample_spawn_box(source.origin,params.offset,params.extent,source.basis,random);
    const auto& atlas=kRaceParticleAtlases[static_cast<unsigned>(p.atlas)];
    const auto cell=next_particle_random(random);
    p.initial_cell=preset.random_start_cell?unsigned(cell*atlas.columns*atlas.rows):0;
    const auto sample=[&](float base,float spread) {
        const float range=base*spread;
        return float((base-range)+next_particle_random(random)*range);
    };
    p.life_ticks=std::max(1U,unsigned(sample(preset.life,preset.life_spread)*kParticleTicksPerSecond));
    next_particle_random(random); // Rotation of the billboard at 4035EE.
    float speed=sample(preset.speed,preset.speed_spread);
    const float inherit_range=preset.inherit*preset.inherit_spread;
    if(preset.inherit-inherit_range!=0) {
        const float inherit=float(preset.inherit-inherit_range+next_particle_random(random)*inherit_range);
        if(inherit>0 && !params.inherit_during_update) {
            // 4036ED: the carrier is stationary, but a scaled placement
            // still changes the magnitude before the unit direction is packed.
            const float vx=float(direction.x)*speed,vy=float(direction.y)*speed,vz=float(direction.z)*speed;
            speed=std::sqrt((vz*vz+vy*vy)+vx*vx);
            const float length=std::sqrt((vx*vx+vy*vy)+vz*vz);
            if(length>0) {
                const float inverse=1.F/length;
                direction={vx*inverse,vy*inverse,vz*inverse};
            } else direction={1,0,0};
        }
    }
    const auto packed=std::min(65535,int(speed*128))/128.0;
    const auto component=[&](double d){return std::trunc(std::clamp(d,-1.0,1.0)*127)*packed/127.0;};
    p.velocity={component(direction.x),component(direction.y),component(direction.z)};
    return p;
}

void RaceParticles::index_environment_children() noexcept {
    // Keep the particle arrays compact for simulation. Build the two draw
    // orders by counting children in each live source, preserving birth order.
    for(std::size_t i=0;i<active_environment_count_;++i)emitters_[active_environment_sources_[i]].children=0;
    for(std::size_t i=0;i<environment_alpha_count_;++i)++emitters_[environment_alpha_[i].environment_source].children;
    for(std::size_t i=0;i<environment_additive_count_;++i)++emitters_[environment_additive_[i].environment_source].children;
    std::array<unsigned,2> offsets{};
    std::size_t keep=0;
    for(std::size_t i=0;i<active_environment_count_;++i) {
        const auto source=active_environment_sources_[i];
        auto& emitter=emitters_[source];
        emitter.listed=emitter.children!=0;
        if(!emitter.listed)continue;
        active_environment_sources_[keep++]=source;
        auto& offset=offsets[environment_presets_[emitter.preset].additive];
        emitter.child_offset=offset;
        offset+=emitter.children;
    }
    active_environment_count_=keep;
    const auto index=[&](const auto& pool,std::size_t count,auto& order) {
        for(std::size_t i=0;i<count;++i)order[emitters_[pool[i].environment_source].child_offset++]=static_cast<std::uint16_t>(i);
    };
    index(environment_alpha_,environment_alpha_count_,environment_order_[0]);
    index(environment_additive_,environment_additive_count_,environment_order_[1]);
}

void RaceParticles::advance_environment(std::uint64_t frame,const VehicleVec3& eye,const VehicleVec3* other_eye) noexcept {
    advance_environment_phase(frame,eye,other_eye,true);
    advance_environment_phase(frame,eye,other_eye,false);
}

void RaceParticles::advance_environment_phase(std::uint64_t frame,const VehicleVec3& eye,
    const VehicleVec3* other_eye,bool flames) noexcept {
    if (emitters_.empty() || frame<=environment_frame_) return;
    const double dt=std::min(frame-environment_frame_,std::uint64_t{4})*kDriveFrameSeconds;
    if(!flames)environment_frame_=frame;
    const auto preset=[this](const RaceParticle& p) -> const RaceParticlePreset& { return preset_for(p); };
    const auto update=[&](auto& pool, std::size_t& count) {
        for (std::size_t i=0;i<count;++i) pool[i].elapsed_seconds+=particle_clock_delta(dt);
        update_particles(pool,count,preset,step_,dt);
    };
    // Admit only due flame births before wheel spray can consume all free
    // slots. No reserved pool, extra births or eviction. Register sources
    // in the usual reverse placement order (PC 402CB0, Xbox 1233B).
    const float visual_dt=float(dt);
    for(auto cursor=emitters_.rbegin();cursor!=emitters_.rend();++cursor) {
        auto& emitter=*cursor;
        const auto& params=environment_presets_[emitter.preset];
        const auto list_source=[&] {
            if(!emitter.listed) {
                active_environment_sources_[active_environment_count_++]=unsigned(&emitter-emitters_.data());
                emitter.listed=true;
            }
        };
        if((params.particle.atlas==RaceParticleAtlas::fire)!=flames) {
            if(!flames && emitter.pending_list) {
                list_source();
                emitter.pending_list=false;
            }
            continue;
        }
        const auto in_range=[&](const VehicleVec3& at) {
            const double x=emitter.origin.x-at.x,y=emitter.origin.y-at.y,z=emitter.origin.z-at.z;
            return x*x+y*y+z*z<double(params.radius)*params.radius;
        };
        if(emitter.active && emitter.phase_time>=0 && (in_range(eye)||(other_eye&&in_range(*other_eye)))) {
            // PC402E3B/4030EF store the interval and budget as binary32.
            const float phase=emitter.phase_time;
            float budget=phase>0?std::min(visual_dt,phase):visual_dt;
            float interval=emitter.remaining;
            // The first comparison at402E85 excludes equality.
            if(interval<budget)do {
                budget=float(budget-interval);
                const auto particle=spawn_environment(emitter,params);
                if(live_count()<kRaceWaterPool) {
                    if(flames)emitter.pending_list=!emitter.listed;
                    else list_source();
                    if(params.additive)environment_additive_[environment_additive_count_++]=particle;
                    else environment_alpha_[environment_alpha_count_++]=particle;
                }
                const float range=params.rate*params.rate_spread;
                const float base_rate=params.rate-range;
                const float unit=float(next_particle_random(emitter.random));
                const float rate=base_rate+unit*range;
                interval=rate>0?std::min(240.0F,1.0F/rate):.1F;
            } while(interval<=budget); //40396A includes equality on repeats.
            emitter.remaining=float(interval-budget);
        }
        if(emitter.phase_time==0)continue;
        emitter.phase_time-=visual_dt;
        if(emitter.phase_time>0)continue;
        emitter.active=!emitter.active;
        const float duration=emitter.active?params.on_time:params.off_time;
        const float spread=emitter.active?params.on_spread:params.off_spread;
        emitter.phase_time=duration?environment_phase(duration,spread,emitter.random)+emitter.phase_time:0;
        emitter.remaining=0;
    }
    if(flames)return;
    // 403AB0 emits before it ages the particle list, leaving this frame's
    // released slots available for vehicle and track sources on the next.
    update(environment_alpha_,environment_alpha_count_);
    update(environment_additive_,environment_additive_count_);
    index_environment_children();
}

void RaceParticles::reset() noexcept {
    exhaust_started_=false;exhaust_count_=0;exhaust_random_={};exhaust_resets_={};
    vehicle_count_=vehicle_alpha_count_=vehicle_spark_count_=0;
    have_view_=have_other_view_=false;fx_distance_=0;
    vehicle_frame_=0;vehicle_frame_valid_=false;vehicle_sample_seconds_=0;tyre_timers_={};
    purge_frame_ = {};owner_resets_={};contact_steps_={};previous_damage_={};
    smoke_count_ = spark_count_ = water_count_ = 0;
    step_ = 0;seconds_=last_solver_dt_=0;variable_time_=false;
    cached_water_node_={};water_frame_=0;water_sample_seconds_=0;
    smoke_timers_ = {};
    rival_smoke_ = {};
    player_spray_ = {};
    environment_alpha_count_=environment_additive_count_=0;
    active_environment_count_=0;
    environment_frame_=0;
    for (auto& emitter : emitters_) {
        const auto& preset=environment_presets_[emitter.preset];
        emitter.listed=false;emitter.pending_list=false;
        emitter.random=emitter.seed;
        emitter.active=true;
        emitter.remaining=0;
        emitter.phase_time=environment_phase(preset.on_time,preset.on_spread,emitter.random);
    }
}

bool RaceParticles::emit_vehicle(const RaceParticle& particle) noexcept {
    //40272B: one global native ceiling, not independent16/8 rendering quotas.
    if(live_count()>=kRaceWaterPool ||
       vehicle_count_>=vehicle_.size())return false;
    const auto index=vehicle_count_++;
    vehicle_[index]=particle;
    const auto kind=particle.kind==RaceParticleKind::spark;
    auto& count=kind?vehicle_spark_count_:vehicle_alpha_count_;
    vehicle_order_[kind][count++]=static_cast<std::uint16_t>(index);
    return true;
}
void RaceParticles::index_vehicle() noexcept {
    vehicle_alpha_count_=vehicle_spark_count_=0;
    for(std::size_t i=0;i<vehicle_count_;++i) {
        const auto kind=vehicle_[i].kind==RaceParticleKind::spark;
        auto& count=kind?vehicle_spark_count_:vehicle_alpha_count_;
        vehicle_order_[kind][count++]=static_cast<std::uint16_t>(i);
    }
}
void RaceParticles::reset_driver(unsigned actor) noexcept {
    // A driver reset must not discard the other cars or world placements.
    const auto remove_owner_particles=[actor](auto& pool,std::size_t& count) {
        std::size_t keep=0;
        for(std::size_t i=0;i<count;++i)if(pool[i].water_owner!=actor)pool[keep++]=pool[i];
        count=keep;
    };
    remove_owner_particles(vehicle_,vehicle_count_);remove_owner_particles(water_,water_count_);
    remove_owner_particles(exhaust_,exhaust_count_);index_vehicle();
    if(actor==0){tyre_timers_={};player_spray_={};}
    else if(actor<=rival_smoke_.size())rival_smoke_[actor-1]={};
    if(actor<purge_frame_.size()){purge_frame_[actor]=vehicle_frame_;contact_steps_[actor]=0;}
    // Water node IDs are shared monotonic counters, not per-car caches.
    // Keep them and the surviving nodes when another car is reset.
}
void RaceParticles::finish_vehicle_frame(double dt) noexcept {
    const auto elapsed=particle_clock_delta(dt);
    for(std::size_t i=0;i<vehicle_count_;++i)vehicle_[i].elapsed_seconds+=elapsed;
    const auto preset=[this](const RaceParticle& p)->const RaceParticlePreset&{return preset_for(p);};
    update_particles(vehicle_,vehicle_count_,preset,step_,dt);
    index_vehicle();
}
void RaceParticles::advance_authored_driver(const VehicleTrackTelemetry& t,const VehicleSpec& spec,
    double dt,float distance,unsigned surface,const TrackContactWorld* world,float human_distance,
    std::array<float,4>& timers,unsigned actor,const VehicleState* current) noexcept {
    if(t.reset!=VehicleTrackReset::none){timers={};return;}
    emit_wheel_smoke(t,spec,distance,timers,vehicle_frame_,true,actor,dt);
    emit_wheel_debris(t,spec,human_distance,actor);
    auto& source=actor?rival_smoke_[actor-1].spray:player_spray_;
    emit_driving_spray(t,spec,human_distance,surface,world,source,actor);
    emit_bottom_out(t,spec,human_distance,surface,world,source,actor,current);
}

void RaceParticles::advance_purge(const RaceSession& session,unsigned actor) noexcept {
    // Countdown frames advance the world clock while physics steps remain zero.
    const auto frame = vehicle_frame_;
    if (!authored_ || actor>=purge_frame_.size() || frame<=purge_frame_[actor]) return;
    purge_frame_[actor] = frame;
    if (!session.nitrous_purging()) return;

    constexpr auto first = static_cast<unsigned>(RaceParticleEffect::purge_first);
    const auto& car = session.car();
    const auto& com = session.spec().handling.centre_of_mass;
    const auto body_origin = add(car.position,rotate(car.orientation,{-com[0],-com[1],-com[2]}));
    const auto up = rotate(car.orientation,{0,0,1});
    // 428FAF supplies strength 1 to 569A00. 402E6D and 40396A consume
    // that as a burst budget, including the first emission at interval 0.
    // The native pool keeps live puffs; new bursts cannot evict them.
    const auto rounds=burst_size(1.F,presets_[first]);
    // The two descriptors select marker bucket 1. 56BA1B..56BA66 fills
    // that bucket with the midpoint of the front wheel attachment points.
    const auto& wheels = session.spec().handling.wheels;
    const VehicleVec3 anchor{
        .5*(wheels[0].longitudinal+wheels[1].longitudinal),
        .5*(wheels[0].lateral+wheels[1].lateral),
        .5*(wheels[0].vertical+wheels[1].vertical)};
    std::array<VehicleVec3,2> origins;
    for (unsigned i=0; i<origins.size(); ++i)
        origins[i]=add(body_origin,rotate(car.orientation,add(anchor,purge_offsets_[i])));
    for (unsigned j=0; j<rounds; ++j) {
        for (unsigned i=0; i<origins.size(); ++i) {
            RaceParticle particle;
            particle.kind = RaceParticleKind::smoke;
            particle.water_owner=static_cast<std::uint8_t>(actor);
            particle.born_step = step_;
            particle.elapsed_seconds = 0;
            particle.origin = origins[i];
            spawn_particle(particle,presets_[first+i],static_cast<RaceParticleEffect>(first+i),
                           car.velocity,up,seed(frame,i+actor*2,first+j));
            if(!emit_vehicle(particle))return;
        }
    }
}

void RaceParticles::advance(const RaceSession& session,const RaceSession* second_driver,bool vehicle_only) noexcept {
    if(authored_) {
        const auto frame=session.timing().step;
        if(vehicle_frame_valid_ && frame<=vehicle_frame_)return;
        vehicle_frame_valid_=true;vehicle_frame_=frame;
        const auto dt=session.world_frame_seconds();
        const auto& eye=session.camera().eye;
        const auto* other=second_driver?&second_driver->camera().eye:nullptr;
        have_view_=true;fx_eye_=eye;have_other_view_=other!=nullptr;
        if(other)fx_other_=*other;
        const auto did_reset=[](const RaceSession& driver) {
            const auto& samples=driver.physics_telemetry();
            return std::any_of(samples.begin(),samples.end(),[](const auto& t){return t.reset!=VehicleTrackReset::none;});
        };
        const auto& t=session.telemetry();
        step_=t.step;last_solver_dt_=t.model.solver_dt;
        // Native421012/403A60 runs before car terrain and402D30 births.
        // Expire old water first; newborns remain at their birth state for draw.
        advance_water(dt);
        if(!vehicle_only)advance_environment_phase(session.world_visual_frame(),eye,other,true);
        const bool player_reset=did_reset(session) || t.resets!=owner_resets_[0];
        owner_resets_[0]=t.resets;
        if(player_reset){reset_driver(0);previous_damage_[0]=session.window_damage_parts();}
        else {
            advance_track_events(session,distance_to_views(t.position,eye,other),&session.course().world,&eye,other,0);
            advance_purge(session);
            emit_damage(session,0);
            if(t.step)advance_authored_driver(t,session.spec(),dt,distance_to_views(t.position,eye,other),0,
                &session.course().world,session.terrain_effect_distance(session.car().position,second_driver),tyre_timers_,0,&session.car());
        }
        if(!vehicle_only) {
            for(std::size_t i=0;i<std::min(session.rival_count(),rival_smoke_.size());++i) {
                const auto& rival=session.rival(i);
                const auto& r=rival.telemetry();
                const auto actor=unsigned(i+1);
                const bool reset=did_reset(rival) || r.resets!=owner_resets_[actor];
                owner_resets_[actor]=r.resets;
                if(reset){reset_driver(actor);previous_damage_[actor]=rival.window_damage_parts();}
                // Retired AI can retain valid solver telemetry. Let old particles
                // decay normally. During blink even frames still show the car.
                else if(const auto& timing=session.timing();
                        timing.racers[actor].status!=RacerStatus::knocked_out ||
                        !race_racer_hidden(timing.racers[actor],timing.now_ticks,1.F,0)) {
                    advance_track_events(rival,distance_to_views(r.position,eye,other),&session.course().world,&eye,other,actor);
                    if(&rival==second_driver)advance_purge(rival,actor);
                    emit_damage(rival,actor);
                    if(r.step)advance_authored_driver(r,rival.spec(),dt,distance_to_views(r.position,eye,other),0,
                        &session.course().world,session.terrain_effect_distance(rival.car().position,second_driver),rival_smoke_[i].timers,actor,&rival.car());
                }
            }
            emit_car_impact_sparks(session.pair_contacts(),eye,other);
            advance_environment_phase(session.world_visual_frame(),eye,other,false);
        }
        finish_vehicle_frame(dt);
        return;
    }
    advance_purge(session);
    const auto& spec = session.spec();
    const auto& eye = session.camera().eye;
    const auto* second_eye=second_driver?&second_driver->camera().eye:nullptr;
    const auto prior_step=step_;
    const auto& samples=session.physics_telemetry();
    for (std::size_t i=0;i<samples.size();++i) {
        const auto& t=samples[i];
        // Shared contacts are appended to the final copy of a shortened frame.
        if(i+1<samples.size() && t.step==samples[i+1].step)continue;
        if (t.step <= step_) continue;
        const auto distance=distance_to_views(t.position,eye,second_eye);
        advance_vehicle(t,spec,distance,0,&session.course().world,&eye,second_eye);
    }
    if (step_!=prior_step && !vehicle_only) {
        if (authored_) {
            for (std::size_t i=0; i<std::min(session.rival_count(),rival_smoke_.size()); ++i) {
                const auto& rival=session.rival(i);
                if (&rival==second_driver) continue;
                auto& source=rival_smoke_[i];
                const auto& rival_samples=rival.physics_telemetry();
                for(std::size_t j=0;j<rival_samples.size();++j) {
                    const auto& t=rival_samples[j];
                    if(j+1<rival_samples.size() && t.step==rival_samples[j+1].step)continue;
                    if (t.step<=source.step) continue;
                    source.step=t.step;
                    if (t.reset!=VehicleTrackReset::none) {
                        source.timers={};source.spray={};
                        continue;
                    }
                    const auto distance=distance_to_views(t.position,eye,second_eye);
                    const auto cadence=static_cast<std::uint64_t>(
                        t.model.simulation_seconds/kVehicleStepSeconds+1e-9);
                    const auto previous=static_cast<std::uint64_t>(
                        std::max(0.0,t.model.simulation_seconds-t.model.solver_dt)/kVehicleStepSeconds+1e-9);
                    const unsigned actor=static_cast<unsigned>(i+1);
                    emit_wheel_smoke(t,rival.spec(),distance,source.timers,cadence,
                                     cadence!=previous,actor);
                    if(cadence/2!=previous/2)
                        emit_driving_spray(t,rival.spec(),distance,0,&session.course().world,source.spray,actor);
                    emit_track_sparks(t,distance,&session.course().world,&eye,second_eye,cadence,actor);
                }
            }
        }
        emit_car_impact_sparks(session.pair_contacts(),eye,second_eye);
    }
    if(!vehicle_only)advance_environment(session.world_visual_frame(),eye,second_eye);
    if(session.timing().step>water_frame_) {
        water_frame_=session.timing().step;
        advance_water(session.world_frame_seconds());
    }
}

void RaceParticles::emit_car_impact_sparks(const RacePairFrame& frame,const VehicleVec3& eye,const VehicleVec3* other_eye) noexcept {
    if(!authored_||!step_||last_solver_dt_<=0)return;
    constexpr auto effect=RaceParticleEffect::car_impact;
    constexpr auto smoke_effect=RaceParticleEffect::car_impact_smoke;
    const auto& preset=presets_[static_cast<unsigned>(effect)];
    const auto& smoke=presets_[static_cast<unsigned>(smoke_effect)];
    for(std::size_t i=0;i<frame.count;++i) {
        const auto& pair=frame.pairs[i];
        const auto& hit=pair.contact;
        if(!hit.applied||pair.other_kind!=0)continue;
        const auto& point=hit.point;
        if (distance_to_views(point,eye,other_eye)>=50) continue;
        // 465A0E, CAR material +80/+84: the impact band starts above 10.
        // 465A8A selects impact group 5 and supplies a zero carrier velocity.
        const auto& j=hit.impulse;
        const auto magnitude=std::hypot(j[0],j[1],j[2]);
        if(!(magnitude>10))continue;
        const float strength=std::min((magnitude-10.F)/5.F,1.F);
        for (unsigned lane=0; lane<burst_size(strength,smoke); ++lane) {
            RaceParticle puff;
            puff.origin=point;
            puff.born_step=step_;
            puff.solver_dt=last_solver_dt_;
            puff.elapsed_seconds=0;
            spawn_particle(puff,smoke,smoke_effect,{}, {},seed(step_,unsigned(i),lane+16));
            emit_vehicle(puff);
        }
        const auto count=burst_size(strength,preset);
        for(unsigned lane=0;lane<count;++lane) {
            RaceParticle spark;
            spark.kind=RaceParticleKind::spark;
            spark.origin=point;
            spark.born_step=step_;
            spark.solver_dt=last_solver_dt_;
            spark.elapsed_seconds=0;
            spawn_particle(spark,preset,effect,{}, {},seed(step_,unsigned(i),lane));
            emit_vehicle(spark);
        }
    }
}

void RaceParticles::emit_wheel_smoke(const VehicleTrackTelemetry& t,const VehicleSpec& spec,
                                    float camera_distance,std::array<float,kVehicleWheelCount>& timers,
                                    std::uint64_t emission_step,bool new_emission_step,unsigned actor,double emission_dt) noexcept {
    const double solver_dt=emission_dt>0?emission_dt:t.model.solver_dt;
    if (!(solver_dt>0) || !std::isfinite(solver_dt)) return;
    const auto& q=t.orientation;
    const auto& com=spec.handling.centre_of_mass;
    const auto body_origin=add(t.position,rotate(q,{-com[0],-com[1],-com[2]}));
    for (std::uint32_t wheel=0; wheel<kVehicleWheelCount; ++wheel) {
        const auto& w = t.model.wheels[wheel];
        const float strength = wheel_smoke_strength(w, static_cast<float>(solver_dt),
            camera_distance, timers[wheel]);
        const auto previous_tick=static_cast<std::uint64_t>(
            std::max(0.0,t.model.simulation_seconds-solver_dt)/kVehicleStepSeconds+1e-9);
        const auto lag=(emission_step+4-wheel)%4;
        if (strength<=0 || !new_emission_step || (!authored_ &&
            (actor ? (lag>emission_step || emission_step-lag<=previous_tick) : lag!=0))) continue;
        const auto& geometry = spec.handling.wheels[wheel];
        const VehicleVec3 local{geometry.longitudinal,geometry.lateral,
                                geometry.vertical-geometry.radius};
        const auto& normal=w.ground_normal;
        const bool have_ground=authored_ && normal.z>0;
        const auto origin=have_ground?w.ground_point:add(body_origin,rotate(q,local));
        RaceParticle p;
        p.kind = RaceParticleKind::smoke;
        p.water_owner=static_cast<std::uint8_t>(actor);
        p.born_step = step_;
        p.solver_dt = last_solver_dt_;p.elapsed_seconds=authored_?0:(variable_time_?0:-1);
        p.origin = origin;
        p.velocity = {t.velocity.x*0.20+jitter(emission_step,wheel,0)*0.28,
                      t.velocity.y*0.20+jitter(emission_step,wheel,1)*0.28,
                      0.35+jitter(emission_step,wheel,2)*0.08};
        p.size = 0.42+jitter(emission_step,wheel,3)*0.03;
        const auto effect = authored_ ? smoke_effect(w.surface) : RaceParticleEffect::fixture;
        if (authored_ && effect == RaceParticleEffect::fixture) continue;
        if (authored_) {
            const auto& preset = presets_[static_cast<unsigned>(effect)];
            const auto axis = have_ground?normal:rotate(q,{0,0,1});
            //569B5C negates the per-wheel budget once per visual frame.
            const unsigned burst = burst_size(strength,preset);
            for (unsigned lane=0; lane<burst; ++lane) {
                spawn_particle(p,preset,effect,t.velocity,axis,seed(emission_step,wheel+actor*kVehicleWheelCount,7+lane));
                if(!emit_vehicle(p))return;
            }
        } else {
            p.initial_cell = seed(emission_step,wheel,7) % 16;
            emit(smoke_,smoke_count_,p);
            if (strength >= 1.0F) {
                p.initial_cell = seed(emission_step,wheel,8) % 16;
                emit(smoke_,smoke_count_,p);
            }
        }
    }

}

void RaceParticles::advance_water(double dt) noexcept {
    const double elapsed=particle_clock_delta(dt);
    for(std::size_t i=0;i<water_count_;++i)water_[i].elapsed_seconds+=elapsed;
    const auto preset=[this](const RaceParticle& p) -> const RaceParticlePreset& { return preset_for(p); };
    update_particles(water_,water_count_,preset,step_,dt);
}

void RaceParticles::advance(const VehicleTrackTelemetry& t,const VehicleSpec& spec,float distance,
                            unsigned surface,const TrackContactWorld* world,const VehicleVec3* eye,
                            const VehicleVec3* second_eye) noexcept {
    if(authored_) {
        if(!t.step || t.step<=step_ || !(t.model.solver_dt>0) || !std::isfinite(t.model.solver_dt))return;
        step_=t.step;last_solver_dt_=t.model.solver_dt;
        if(t.reset!=VehicleTrackReset::none) {
            reset_driver(0);owner_resets_[0]=t.resets;
            vehicle_sample_seconds_=0;return;
        }
        have_view_=eye!=nullptr;have_other_view_=second_eye!=nullptr;fx_distance_=distance;
        if(eye)fx_eye_=*eye;
        if(second_eye)fx_other_=*second_eye;
        emit_track_sparks(t,distance,world,eye,second_eye,t.step,0);
        vehicle_sample_seconds_+=t.model.solver_dt;
        if(vehicle_sample_seconds_+1e-9>=kDriveFrameSeconds) {
            ++vehicle_frame_;
            advance_water(vehicle_sample_seconds_);
            advance_authored_driver(t,spec,vehicle_sample_seconds_,distance,surface,world,distance,tyre_timers_,0);
            finish_vehicle_frame(vehicle_sample_seconds_);
            vehicle_sample_seconds_=0;
        }
        return;
    }
    if(t.step<=step_ || !(t.model.solver_dt>0) || !std::isfinite(t.model.solver_dt))return;
    if(step_ && t.step!=step_+1)water_sample_seconds_=0;
    water_sample_seconds_+=t.model.solver_dt;
    if(water_sample_seconds_+1e-9>=kDriveFrameSeconds) {
        advance_water(water_sample_seconds_);
        water_sample_seconds_=0;
    }
    advance_vehicle(t,spec,distance,surface,world,eye,second_eye);
}

void RaceParticles::advance_vehicle(const VehicleTrackTelemetry& t,
                            const VehicleSpec& spec, float camera_distance, unsigned driving_surface,
                            const TrackContactWorld* contact_world, const VehicleVec3* camera_eye,
                            const VehicleVec3* second_eye) noexcept {
        if (!t.step || t.step <= step_) return;
        if (step_ && t.step != step_+1) {
            smoke_count_ = spark_count_ = water_count_ = 0;
            smoke_timers_ = {};
            player_spray_ = {};
        }
        const auto previous_step=step_;
        step_ = t.step;
        const double solver_dt=t.model.solver_dt;
        if(!(solver_dt>0.0)||!std::isfinite(solver_dt))return;
        const double previous_seconds=seconds_;
        variable_time_=variable_time_||(last_solver_dt_>0&&last_solver_dt_!=solver_dt);
        seconds_=variable_time_?seconds_+solver_dt:double(step_)*solver_dt;
        last_solver_dt_=solver_dt;
        if(variable_time_) {
            const auto age=[&](auto& particles,std::size_t count){for(std::size_t i=0;i<count;++i){auto& p=particles[i];
                if(p.elapsed_seconds<0)p.elapsed_seconds=double(previous_step-p.born_step)*p.solver_dt;
                p.elapsed_seconds+=solver_dt;}};
            age(smoke_,smoke_count_);age(sparks_,spark_count_);
        }
        const auto preset=[this](const RaceParticle& p) -> const RaceParticlePreset& { return preset_for(p); };
        update_particles(smoke_,smoke_count_,preset,step_,solver_dt);
        update_particles(sparks_,spark_count_,preset,step_,solver_dt);
        if (t.reset != VehicleTrackReset::none) {
            smoke_count_ = spark_count_ = water_count_ = 0;
            smoke_timers_ = {};
            player_spray_ = {};
            return;
        }
        const auto emission_step=static_cast<std::uint64_t>(
            (variable_time_?seconds_:static_cast<double>(step_)*solver_dt)/kVehicleStepSeconds+1e-9);
        const auto previous_emission_step=static_cast<std::uint64_t>(
            (variable_time_?previous_seconds:static_cast<double>(step_-1)*solver_dt)/kVehicleStepSeconds+1e-9);
        emit_wheel_smoke(t,spec,camera_distance,smoke_timers_,emission_step,
                         emission_step!=previous_emission_step,0);
        if(authored_ && emission_step/2!=previous_emission_step/2) {
            emit_driving_spray(t,spec,camera_distance,driving_surface,contact_world,player_spray_,0);
            emit_bottom_out(t,spec,camera_distance,driving_surface,contact_world,player_spray_,0);
        }
        emit_track_sparks(t,camera_distance,contact_world,camera_eye,second_eye,emission_step,0);
}

// 402D54 tests the transformed marker against each active camera before
// allocating a node or sampling the spawn box. The actor gate is separate.
bool RaceParticles::within_radius(const CarEmitter& emitter,const VehicleVec3& marker) const noexcept {
    return (have_view_?distance_to_views(marker,fx_eye_,have_other_view_?&fx_other_:nullptr):fx_distance_)
        <emitter.radius;
}

void RaceParticles::emit_surface(RaceParticleEffect fx,float strength,unsigned actor,
    const VehicleVec3& body,const VehicleQuat& q,const VehicleVec3& anchor,
    const VehicleVec3& carrier,unsigned salt) noexcept {
    if(!(strength>0))return;
    const auto index=unsigned(fx);
    const auto& emitter=surface_emitters_[index-kFirstSurfaceFx];
    if(!within_radius(emitter,add(body,rotate(q,anchor))))return;
    const auto count=burst_size(strength,presets_[index]);
    for(unsigned i=0;i<count;++i) {
        auto random=seed(vehicle_frame_,index,actor+4*i+512*salt);
        auto p=spawn_car_particle(emitter,fx,body,q,anchor,carrier,random);
        p.kind=RaceParticleKind::smoke; // source-over pass for debris and dust
        p.water_owner=static_cast<std::uint8_t>(actor);
        p.born_step=step_;p.solver_dt=last_solver_dt_;
        if(!emit_vehicle(p))break;
    }
}

void RaceParticles::emit_damage(const RaceSession& driver,unsigned actor) noexcept {
    // 58DB39..58DB99 compares two-bit states once per actor, not once per
    // pane draw or camera. Clearing the mask only rearms the next break.
    const auto parts=driver.window_damage_parts();
    const auto old=previous_damage_[actor];previous_damage_[actor]=parts;
    if(parts==old)return;
    const auto& spec=driver.spec();const auto& car=driver.car();
    const auto& com=spec.handling.centre_of_mass;
    const auto body=add(car.position,rotate(car.orientation,{-com[0],-com[1],-com[2]}));
    constexpr float strengths[]{0.F,.1F,.4F,1.F};
    for(unsigned panel=4;panel<=13;++panel) {
        const unsigned level=(parts>>(panel*2))&3u;
        if(!level || level==((old>>(panel*2))&3u) || spec.damage_layout.sectors[panel]<0)continue;
        const auto& a=spec.damage_layout.anchors[panel];
        const auto fx=static_cast<RaceParticleEffect>(unsigned(RaceParticleEffect::head_left)+panel-4);
        emit_surface(fx,strengths[level],actor,body,car.orientation,{a[0],a[1],a[2]},car.velocity);
    }
}

void RaceParticles::emit_wheel_debris(const VehicleTrackTelemetry& t,const VehicleSpec& spec,
    float distance,unsigned actor) noexcept {
    // PC 4288DF: skip wheel markers 5/6. The first component of the
    // published slip pair is signed. It is not the skid smoke magnitude.
    if(distance>=40)return;
    const auto& com=spec.handling.centre_of_mass;
    const auto body=add(t.position,rotate(t.orientation,{-com[0],-com[1],-com[2]}));
    for(unsigned i=2;i<4;++i) {
        const auto& w=t.model.wheels[i];
        if(!w.contact)continue;
        const unsigned s=w.surface;
        RaceParticleEffect fx;float low,high;
        if(s==8||s==9){fx=RaceParticleEffect::dirt_wheel;low=1.5F;high=10.F;}
        else if((s>=10&&s<=12)||s==16){fx=RaceParticleEffect::rough_wheel;low=2;high=100;}
        else if(s==15){fx=RaceParticleEffect::grass_wheel;low=2;high=200;}
        else continue;
        const auto& slip=w.effect_slip_velocity;
        if(!(slip[0]>low))continue;
        const auto strength=std::min(1.F,(slip[0]-low)/(high-low));
        const auto& a=spec.handling.wheels[i];
        const auto carrier=add(t.velocity,rotate(t.orientation,{slip[0],slip[1],0}));
        emit_surface(fx,strength,actor,body,t.orientation,{a.longitudinal,a.lateral,a.vertical},carrier,i);
    }
}

void RaceParticles::emit_driving_spray(const VehicleTrackTelemetry& t,const VehicleSpec& spec,
    float human_distance,unsigned driving_surface,const TrackContactWorld* contact_world,
    SpraySource& source,unsigned actor) noexcept {
    const auto& q=t.orientation;
    const auto& com=spec.handling.centre_of_mass;
    const auto body_origin=add(t.position,rotate(q,{-com[0],-com[1],-com[2]}));
    // 428A31..428BD8 uses the chassis ground material and the
    // published body speed, independently of the skid emitters.
    const float mph=t.model.owner_speeds.magnitude*2.237F;
    const auto grounded=std::count_if(t.model.wheels.begin(),t.model.wheels.end(),
        [](const auto& w) { return w.contact; });
    if (human_distance>=150 || mph<=3 || grounded<=2) {
        driving_surface=0;
    } else if (driving_surface==0 && contact_world) {
        TrackContact ground;
        if (query_track_ground(*contact_world,t.position,source.ground,ground))
            driving_surface=contact_world->collision.polygons[ground.polygon].unknown0[2];
    }
    const unsigned group_surface=road_spray_surface(driving_surface)?1:
        water_surface(driving_surface)?driving_surface:0;
    source.surface=group_surface;
    // 6EF2D0 + surface*0x94, drive rows +40 and +4C. The grass
    // drive name in PC 1.4 does not resolve. Tire spew is independent.
    using Fx=RaceParticleEffect;
    if(driving_surface==8 || driving_surface==9) {
        const auto& a=spec.handling.wheels[2];const auto& b=spec.handling.wheels[3];
        const VehicleVec3 rear{(a.longitudinal+b.longitudinal)*.5,(a.lateral+b.lateral)*.5,
                               (a.vertical+b.vertical)*.5};
        const auto strength=std::clamp((mph-35.F)/65.F,0.F,1.F);
        for(auto fx:{Fx::dirt_gravel,Fx::dirt_dust})
            emit_surface(fx,strength,actor,body_origin,q,rear,t.velocity);
        return;
    }
    if((driving_surface>=10 && driving_surface<=12)||driving_surface==16) {
        const auto strength=std::clamp((mph-15.F)/85.F,0.F,1.F);
        for(auto fx:{Fx::rough_a,Fx::rough_b})
            emit_surface(fx,strength,actor,body_origin,q,{},t.velocity);
        return;
    }
    const auto make_particle=[&](unsigned effect,VehicleVec3 origin,VehicleVec3 axis,std::uint32_t random) {
        RaceParticle particle;
        particle.water_owner=static_cast<std::uint8_t>(actor);
        particle.born_step=step_;
        particle.solver_dt=last_solver_dt_;
        particle.elapsed_seconds=0;
        particle.origin=add(body_origin,rotate(q,origin));
        spawn_particle(particle,presets_[effect],static_cast<RaceParticleEffect>(effect),
                       t.velocity,rotate(q,axis),random);
        return particle;
    };
    if (group_surface==1) {
        if(!within_radius(road_emitter_,body_origin))return;
        const auto effect=static_cast<unsigned>(RaceParticleEffect::road_spray);
        //428A79..428ABE, surface rows1/2/3/7:20..100mph, then569B5C burst.
        const float strength=std::clamp((mph-20.F)/(100.F-20.F),0.F,1.F);
        for(unsigned lane=0;lane<burst_size(strength,presets_[effect]);++lane) {
            auto random=seed(vehicle_frame_,effect,actor+4*lane);
            const auto& emitter=road_emitter_;
            const auto origin=sample_spawn_box({},emitter.offset,emitter.extent,emitter.basis,random);
            if(!emit_vehicle(make_particle(effect,origin,emitter.basis[2],random)))break;
        }
        return;
    }
    if (!group_surface) return;
    const double drive=std::clamp((mph-35.F)/65.F,0.F,1.F);
    const double slide=std::clamp((mph-3.F)/27.F,0.F,1.F);
    const double strengths[]{std::max(0.0,slide-2*std::max(0.0,slide+drive-1)),drive};
    // 56BA1B..56BC9B constructs the front, rear, left and right
    // attachment midpoints from the static FL, FR, RR, RL wheel records.
    constexpr unsigned pairs[][2]={{0,1},{2,3},{0,3},{1,2}};
    const unsigned group=driving_surface==14?2:0;
    const unsigned first=group?kWaterGroups[0].count+kWaterGroups[1].count:0;
    const unsigned split=first+kWaterGroups[group].count;
    const unsigned end=split+kWaterGroups[group+1].count;
    // PC 428B95 and Xbox 371BD issue DRSL before DR. Each created source/owner
    // node goes to the tail; its new particles follow the older surviving ones.
    // Stable removal in update_particles drops an empty node automatically.
    for(unsigned slot=first;slot<end;++slot) {
        const unsigned i=water_placement_order_[slot];
        const auto effect=kWaterFirst+i;
        const std::size_t live=live_count();
        if(live>=water_.size())return;
        const auto count=std::min<std::size_t>(water_.size()-live,
            burst_size(strengths[slot>=split],presets_[effect]));
        if(!count)continue;
        const auto& emitter=water_emitters_[i];
        const auto& a=spec.handling.wheels[pairs[emitter.marker][0]];
        const auto& b=spec.handling.wheels[pairs[emitter.marker][1]];
        const VehicleVec3 midpoint{(a.longitudinal+b.longitudinal)*.5,(a.lateral+b.lateral)*.5,
                                   (a.vertical+b.vertical)*.5};
        if(!within_radius(emitter,add(body_origin,rotate(q,midpoint))))continue;
        const auto tail=water_.begin()+water_count_;
        auto& node=cached_water_node_[i];
        const auto cached=std::find_if(std::make_reverse_iterator(tail),water_.rend(),
            [&](const RaceParticle& p){return p.water_node==node && unsigned(p.effect)==effect;});
        const bool reuse=cached!=water_.rend() && cached->water_owner==actor;
        const auto insert=reuse?cached.base():tail;
        if(!reuse)++node;
        std::move_backward(insert,tail,tail+count);
        for(unsigned j=0;j<count;++j) {
            auto random=seed(step_,effect,actor+4*j);
            insert[j]=spawn_bottom_particle(3+i,body_origin,q,midpoint,t.velocity,random);
            insert[j].born_step=step_;insert[j].solver_dt=last_solver_dt_;
            insert[j].water_owner=static_cast<std::uint8_t>(actor);
            insert[j].water_node=node;
            insert[j].elapsed_seconds=0;
        }
        water_count_+=count;
    }
}

void RaceParticles::emit_bottom_out(const VehicleTrackTelemetry& t,const VehicleSpec& spec,
    float human_distance,unsigned surface,const TrackContactWorld* world,SpraySource& source,unsigned actor,
    const VehicleState* current) noexcept {
    //4210B0/428A31:150m and more than two contacts. Unlike driving spray,
    //bottom-out has no minimum road speed and no tyre-slip requirement.
    const auto contacts=[](const auto& wheels){return std::count_if(wheels.begin(),wheels.end(),
        [](const auto& w){return w.contact;});};
    if(human_distance>=150 || (current?contacts(current->wheels):contacts(t.model.wheels))<=2)return;
    //The shared contact queue may complete components after the last sampled
    //solver slice. Read the final actor, as428BE1/569A00 do in the real world.
    const auto& v=current?current->bottom_out_impulse:t.model.bottom_out_impulse;
    const auto& position=current?current->position:t.position;
    const auto& orientation=current?current->orientation:t.orientation;
    const auto& velocity=current?current->velocity:t.velocity;
    const float impulse=((v[0]+v[1])+v[2])+v[3];
    const float strength=track_bottom_out(world,position,source.ground,surface,impulse);
    if(strength<=0)return;
    //Original6EF2D0+94*surface+70. Dirt8/9/15 names a different group
    //without sparks; water and wall surfaces do not name XEBO_ROAD.
    const bool loose=surface==8 || surface==9 || surface==15;
    if(!loose && !((surface>=1 && surface<=7)||(surface>=10 && surface<=12)||surface==16))return;
    const auto& com=spec.handling.centre_of_mass;
    const auto body=add(position,rotate(orientation,{-com[0],-com[1],-com[2]}));
    constexpr unsigned pairs[][2]={{0,1},{2,3},{0,3},{1,2}};
    constexpr auto first=static_cast<unsigned>(RaceParticleEffect::bottom_flash);
    for(unsigned part=0;part<(loose?2:bottom_emitters_.size());++part) {
        const auto& emitter=loose?surface_emitters_[part]:bottom_emitters_[part];VehicleVec3 anchor{};
        if(emitter.marker) {
            const auto& a=spec.handling.wheels[pairs[emitter.marker-1][0]];
            const auto& b=spec.handling.wheels[pairs[emitter.marker-1][1]];
            anchor={(a.longitudinal+b.longitudinal)*.5,(a.lateral+b.lateral)*.5,(a.vertical+b.vertical)*.5};
        }
        if(loose) {
            emit_surface(static_cast<RaceParticleEffect>(kFirstSurfaceFx+part),strength,actor,
                         body,orientation,anchor,velocity);
            continue;
        }
        if(!within_radius(emitter,add(body,rotate(orientation,anchor))))continue;
        const auto& preset=presets_[first+part];
        for(unsigned lane=0;lane<burst_size(strength,preset);++lane) {
            auto p=spawn_bottom_particle(part,body,orientation,anchor,velocity,
                seed(vehicle_frame_,first+part,actor+4*lane));
            p.water_owner=static_cast<std::uint8_t>(actor);p.born_step=step_;
            p.solver_dt=last_solver_dt_;p.elapsed_seconds=0;
            if(!emit_vehicle(p))return;
        }
    }
}

RaceParticle RaceParticles::spawn_bottom_particle(unsigned part,const VehicleVec3& body,
    const VehicleQuat& orientation,const VehicleVec3& anchor,const VehicleVec3& carrier,
    std::uint32_t random) const noexcept {
    // Bottom-out and driving water dispatch the same original402D30 birth.
    const auto effect=static_cast<RaceParticleEffect>(part<3?
        unsigned(RaceParticleEffect::bottom_flash)+part:kWaterFirst+part-3);
    const auto& emitter=part<3?bottom_emitters_[part]:water_emitters_[part-3];
    return spawn_car_particle(emitter,effect,body,orientation,anchor,carrier,random);
}

RaceParticle RaceParticles::spawn_car_particle(const CarEmitter& emitter,RaceParticleEffect effect,
    const VehicleVec3& body,const VehicleQuat& orientation,const VehicleVec3& anchor,
    const VehicleVec3& carrier,std::uint32_t& random) const noexcept {
    const auto& preset=presets_[unsigned(effect)];
    const bool nitrous=effect==RaceParticleEffect::nitrous;
    std::array<VehicleVec3,3> basis;
    for(unsigned k=0;k<3;++k)basis[k]=rotate(orientation,emitter.basis[k]);
    //4030E0 selects the direction BEFORE the box, cell, life and speed draws.
    //Planar sources start in their local XY plane; the other branch rotates
    //the placement's Z axis about each world axis. Arc is not a cone angle.
    const auto angle=[&](float span) {
        const auto degrees=(next_particle_random(random)-.5)*span;
        return static_cast<std::uint16_t>(static_cast<int>(degrees*65536.0)/360);
    };
    const auto sn=[](std::uint16_t a){return player_angle_sin(a);};
    const auto cs=[&](std::uint16_t a){return sn(static_cast<std::uint16_t>(a+0x4000));};
    const auto x=angle(preset.tilt);VehicleVec3 direction;
    if(preset.planar) {
        const auto turn=angle(360);const double horizontal=cs(turn);
        const double local[]{horizontal*cs(x),sn(turn),-horizontal*sn(x)};
        for(unsigned k=0;k<3;++k)direction=add(direction,
            {local[k]*basis[k].x,local[k]*basis[k].y,local[k]*basis[k].z});
    } else {
        const auto y=angle(preset.tilt),z=angle(preset.tilt);const auto& up=basis[2];
        const double rx=cs(x)*up.y-sn(x)*up.z,rz=sn(x)*up.y+cs(x)*up.z;
        const double horizontal=cs(y)*up.x+sn(y)*rz;
        direction={cs(z)*horizontal-sn(z)*rx,sn(z)*horizontal+cs(z)*rx,-sn(y)*up.x+cs(y)*rz};
    }
    RaceParticle p;
    p.kind=effect==RaceParticleEffect::bottom_smoke || is_driving_water_effect(effect)
        ? RaceParticleKind::smoke : RaceParticleKind::spark;
    p.effect=effect;p.atlas=preset.atlas;p.frame_period=preset.frame_period;p.elapsed_seconds=0;
    p.origin=sample_spawn_box(add(body,rotate(orientation,anchor)),emitter.offset,emitter.extent,basis,random);
    const auto& atlas=particle_layout(p.atlas,effect);
    const auto cell=next_particle_random(random);
    p.initial_cell=preset.random_start_cell?unsigned(cell*(nitrous?4:atlas.columns*atlas.rows)):0;
    const auto sample=[&](float base,float spread) {
        const float range=base*spread,unit=float(next_particle_random(random));
        return float((base-range)+unit*range);
    };
    p.life_ticks=std::max(1U,unsigned(sample(preset.life,preset.life_spread)*kParticleTicksPerSecond));
    next_particle_random(random); //4035EE, billboard rotation precedes speed.
    float speed=sample(preset.speed,preset.speed_spread);
    const float inherit_range=preset.inherit*preset.inherit_spread;
    if(preset.inherit-inherit_range!=0) {
        const float inherit=sample(preset.inherit,preset.inherit_spread);
        // XES_NOS_FlameA has flag +1E. Its carrier moves the particle
        // during integration (403DC7), outside packed speed and drag.
        if(inherit>0 && !nitrous) {
            const float vx=float(direction.x)*speed+float(carrier.x)*inherit;
            const float vy=float(direction.y)*speed+float(carrier.y)*inherit;
            const float vz=float(direction.z)*speed+float(carrier.z)*inherit;
            speed=std::sqrt((vz*vz+vy*vy)+vx*vx);
            const float length=std::sqrt((vx*vx+vy*vy)+vz*vz);
            if(length>0){const float inverse=1.F/length;direction={vx*inverse,vy*inverse,vz*inverse};}
            else direction={1,0,0};
        }
    }
    //403839..4038C4 stores speed at1/128 and signed direction bytes at1/127.
    const double packed=std::min(65535,int(speed*128.F))/128.0;
    const auto component=[&](double d){return std::trunc(std::clamp(d,-1.0,1.0)*127)*packed/127;};
    p.velocity={component(direction.x),component(direction.y),component(direction.z)};
    return p;
}

void RaceParticles::advance_track_events(const RaceSession& driver,float distance,const TrackContactWorld* world,
    const VehicleVec3* eye,const VehicleVec3* second_eye,unsigned actor) noexcept {
    const auto& samples=driver.physics_telemetry();
    const auto previous=contact_steps_[actor];
    // The queue stamps each report at its producer. Aliased solver samples
    // and repeated views do not create another collision event.
    constexpr auto contacts=std::tuple_size<decltype(VehicleTrackTelemetry::audio_contacts)>::value;
    std::array<std::uint32_t,kDriveStepsPerFrame*contacts> seen{};std::size_t count=0;
    for(std::size_t j=0;j<samples.size();++j) {
        const auto& t=samples[j];
        if(j+1<samples.size() && t.step==samples[j+1].step)continue;
        if(t.step && t.step<=previous)continue;
        for(std::size_t i=0;i<std::min(t.audio_contact_count,t.audio_contacts.size());++i) {
            const auto& event=t.audio_contacts[i];
            if(event.audio_order) {
                if(event.event_step && event.event_step!=std::uint32_t(driver.timing().step))continue;
                if(std::find(seen.begin(),seen.begin()+count,event.audio_order)!=seen.begin()+count)continue;
                seen[count++]=event.audio_order;
            } else if(event.event_step && event.event_step!=std::uint32_t(t.step))continue;
            emit_track_sparks(t,distance,world,eye,second_eye,t.step,actor,&event,unsigned(i));
        }
    }
    contact_steps_[actor]=driver.telemetry().step;
}

void RaceParticles::emit_track_sparks(const VehicleTrackTelemetry& t,float camera_distance,
    const TrackContactWorld* contact_world,const VehicleVec3* camera_eye,const VehicleVec3* second_eye,
    std::uint64_t emission_step,unsigned actor,const VehicleContactObservation* event,unsigned event_index) noexcept {
    const double speed=std::hypot(t.velocity.x,t.velocity.y);
    if(!t.audio_contact_count || (!authored_ && speed<=1.0))return;
    if(authored_) {
        // 465830 / 598260. Each distinct collision carries one selected
        // material, a world-space point and an identity emitter basis.
        if(!contact_world)return;
        using Fx=RaceParticleEffect;
        for(std::size_t i=0;i<(event?1:std::min(t.audio_contact_count,t.audio_contacts.size()));++i) {
            const auto& hit=event?*event:t.audio_contacts[i];
            if(!finite_vector(hit.point)||hit.polygon>=contact_world->collision.polygons.size())continue;
            const unsigned mat=contact_world->collision.polygons[hit.polygon].unknown0[2];
            if(mat!=20 && mat!=17 && mat!=15)continue;
            if((camera_eye?distance_to_views(hit.point,*camera_eye,second_eye):camera_distance)>=50)continue;
            const double impulse=std::hypot(hit.impulse.x,hit.impulse.y,hit.impulse.z);
            if(!std::isfinite(impulse)||!std::isfinite(hit.slide_mps))continue;
            const double low=mat==15?15.:mat==17?4.:10.;
            const double high=mat==15?100.:15.;
            const auto impact=std::clamp((impulse-low)/(high-low),0.,1.);
            const auto scrape=std::clamp((hit.slide_mps-15.)/35.,0.,1.);
            const unsigned ordinal=event?event_index:unsigned(i);
            const auto contact=[&](Fx effect,double value,bool sliding) {
                const auto velocity=sliding?t.velocity:VehicleVec3{};
                CarEmitter source{};
                source.basis={{{1,0,0},{0,1,0},{0,0,1}}};
                if(effect!=Fx::wall) {
                    const auto& box=surface_emitters_[unsigned(effect)-kFirstSurfaceFx];
                    source.offset=box.offset;source.extent=box.extent;
                } else source.extent=wall_extent_;
                const unsigned count=burst_size(value,presets_[unsigned(effect)]);
                for(unsigned lane=0;lane<count;++lane) {
                    auto random=seed(emission_step,unsigned(effect)+lane*64,actor+4*ordinal+1024*unsigned(sliding));
                    auto p=spawn_car_particle(source,effect,hit.point,{}, {},velocity,random);
                    p.kind=mat==20?RaceParticleKind::spark:RaceParticleKind::smoke;
                    p.water_owner=static_cast<std::uint8_t>(actor);
                    p.born_step=step_;p.solver_dt=last_solver_dt_;
                    if(!emit_vehicle(p))return;
                }
            };
            // 465A05 emits sliding debris with velocity, 465AA7 independently
            // emits impact debris at the same point without a carrier.
            const auto dispatch=[&](double value,bool sliding) {
                if(mat==20){contact(Fx::wall_glow,value,sliding);contact(Fx::wall,value,sliding);}
                else contact(mat==17?Fx::wood_contact:Fx::grass_contact,value,sliding);
            };
            if(scrape>0)dispatch(scrape,true);
            if(impact>0)dispatch(impact,false);
        }
        return;
    }
    if(!t.impulses)return;
    const VehicleContactObservation* hit=nullptr;double strongest=0;
    for(std::size_t i=0;i<std::min(t.audio_contact_count,t.audio_contacts.size());++i) {
        const auto& c=t.audio_contacts[i];
        const auto value=std::hypot(c.impulse.x,c.impulse.y,c.impulse.z);
        if(finite_vector(c.point)&&std::isfinite(value)&&value>strongest){hit=&c;strongest=value;}
    }
    if(!hit)return;
    for(unsigned lane=0;lane<2;++lane) {
        RaceParticle p;p.kind=RaceParticleKind::spark;p.water_owner=static_cast<std::uint8_t>(actor);
        p.born_step=step_;p.solver_dt=last_solver_dt_;p.elapsed_seconds=variable_time_?0:-1;
        p.origin=hit->point;
        p.velocity={t.velocity.x*.10+jitter(step_,lane,4)*2.0,
                    t.velocity.y*.10+jitter(step_,lane,5)*2.0,.8+jitter(step_,lane,6)*.6};
        p.size=.055;p.atlas=RaceParticleAtlas::sparks;
        p.initial_cell=seed(emission_step,lane,7+actor*kRaceSparkLimit)%8;
        emit(sparks_,spark_count_,p);
    }
}

bool race_particle_visual(const RaceParticle& particle, std::uint64_t step,
                          VehicleVec3& position, double& diameter,
                          double& opacity) noexcept {
    const auto life = particle.kind == RaceParticleKind::smoke ? kSmokeLife : kSparkLife;
    if (step < particle.born_step) return false;
    const double elapsed_steps=static_cast<double>(step-particle.born_step);
    const double life_steps=static_cast<double>(life)*kVehicleStepSeconds/particle.solver_dt;
    const bool managed=particle.elapsed_seconds>=0;
    if(managed?particle.elapsed_seconds>=double(life)*kVehicleStepSeconds:elapsed_steps>=life_steps)return false;
    const double age=managed?particle.elapsed_seconds:(particle.solver_dt==kVehicleStepSeconds?elapsed_steps/120.0:
        elapsed_steps*particle.solver_dt);
    const double fraction=managed?age/(double(life)*kVehicleStepSeconds):elapsed_steps/life_steps;
    position = {particle.origin.x+particle.velocity.x*age,
                particle.origin.y+particle.velocity.y*age,
                particle.origin.z+particle.velocity.z*age};
    if (particle.kind == RaceParticleKind::smoke) {
        diameter = particle.size*(1.0+2.2*fraction);
        opacity = 0.70*(1.0-fraction);
    } else {
        diameter = particle.size*(1.0-0.55*fraction);
        opacity = 0.95*(1.0-fraction);
    }
    return true;
}

bool RaceParticles::visual(const RaceParticle& p, VehicleVec3& position, double& diameter,
                           double& opacity, std::array<unsigned,3>& rgb) const noexcept {
    if (!p.life_ticks) {
        rgb = {255,255,255};
        return race_particle_visual(p,step_,position,diameter,opacity);
    }
    if (step_ < p.born_step || particle_age(p,step_) >= particle_life(p)) return false;
    const auto& preset = preset_for(p);
    if (!preset.generic_draw) return false;
    const auto remaining = p.life_ticks-static_cast<unsigned>(
        particle_age(p,step_)*kParticleTicksPerSecond);
    const double phase = 1.0-double(remaining)/(kParticleTicksPerSecond*preset.life);
    const auto cubic = [phase](double a,double b,double c,double d) {
        return ((a*phase+b)*phase+c)*phase+d;
    };
    position = add(p.origin,p.displacement);
    diameter = cubic(preset.size[0],preset.size[1],preset.size[2],preset.size[3]);
    for (unsigned c=0; c<4; ++c) {
        const double value = std::clamp(cubic(preset.rgba[0][c],preset.rgba[1][c],
            preset.rgba[2][c],preset.rgba[3][c]),0.0,255.0);
        if (c < 3) rgb[c] = static_cast<unsigned>(value);
        else opacity = static_cast<unsigned>(value*.5)/255.0;
    }
    return diameter > 0;
}

WaterParticleView RaceParticles::visible_water(const CameraFrame& camera) const noexcept {
    WaterParticleView result;
    for (std::size_t i=0;i<water_count_;++i) {
        VehicleVec3 at;
        double size=0,opacity=0;
        std::array<unsigned,3> tint;
        if (!visual(water_[i],at,size,opacity,tint) || opacity<=0) continue;
        const auto clip=project_point(camera,{at.x,at.z,-at.y});
        if (clip.w<=camera.near_plane || clip.w>camera.far_plane ||
            std::abs(clip.x)>clip.w+.5*size*camera.focal_x ||
            std::abs(clip.y)>clip.w+.5*size*camera.focal_y) continue;
        result.indices[result.count++]=static_cast<std::uint16_t>(i);
    }
    return result;
}

bool decode_race_particle_textures(const std::vector<unsigned char>& bytes,
                                   const TexturePackSet& packs, RaceParticleTextures& textures,
                                   std::string& error, bool environment,
                                   const std::vector<unsigned char>* global,const TexturePackSet* global_packs) {
    std::vector<std::uint32_t> wanted;
    const auto count=environment?kRaceParticleAtlases.size():kRaceVehicleAtlasCount;
    for (std::size_t i=0;i<count;++i) wanted.push_back(kRaceParticleAtlases[i].hash);
    std::sort(wanted.begin(),wanted.end());
    RenderTextureSource source;
    source.bytes = &bytes;
    source.wanted = &wanted;
    source.complete = packs.complete;
    for (const auto& pack : packs.packs) source.packs.push_back(&pack);
    RenderTextureSet decoded;
    RenderTextureLimits limits;
    limits.max_total_bytes = 0;
    for (std::size_t i=0;i<count;++i) {
        const auto& atlas=kRaceParticleAtlases[i];
        limits.max_total_bytes += atlas.width*atlas.height*4;
    }
    std::vector<RenderTextureSource> sources{source};
    if(global && global_packs) {
        RenderTextureSource extra;extra.bytes=global;extra.wanted=&wanted;extra.complete=global_packs->complete;
        for(const auto& pack:global_packs->packs)extra.packs.push_back(&pack);
        sources.push_back(std::move(extra));
    }
    if (!decode_render_texture_sources(sources, limits, decoded, error)) return false;
    const auto layout = global && global_packs ? effect_layout::identify(*global_packs)
                                                : effect_layout::Layout::regular;
    RaceParticleTextures result;
    for (std::size_t i=0;i<count;++i) {
        const auto& expected = kRaceParticleAtlases[i];
        const auto texture = std::find_if(decoded.textures.begin(),decoded.textures.end(),
            [&](const auto& t) { return t.hash == expected.hash; });
        if (texture == decoded.textures.end() ||
            !effect_layout::fit(*texture,layout,static_cast<RaceParticleAtlas>(i))) {
            error = std::string("missing particle atlas ") + expected.name;
            return false;
        }
        result[i] = std::move(*texture);
    }
    textures = std::move(result);
    return true;
}

unsigned race_particle_atlas_cell(const RaceParticle& particle, std::uint64_t step) noexcept {
    const auto& atlas = particle_layout(particle.atlas,particle.effect);
    const auto period = particle.life_ticks ? particle.frame_period :
        particle.kind == RaceParticleKind::spark ? kParticleTicksPerSecond/22 : 0;
    unsigned frames = 0;
    if (period && step >= particle.born_step) {
        const double life = particle_life(particle);
        const auto initial = static_cast<unsigned>(life*kParticleTicksPerSecond);
        const auto elapsed = static_cast<unsigned>(std::clamp(particle_age(particle,step),0.0,life)*
            kParticleTicksPerSecond);
        frames = initial/period-(initial-elapsed)/period;
    }
    return atlas.first_cell+(particle.initial_cell+frames)%(atlas.columns*atlas.rows);
}

std::array<std::uint8_t,4> race_particle_texel(RaceParticleKind kind,
                                                unsigned x, unsigned y) noexcept {
    const int dx = static_cast<int>(x)*2-15;
    const int dy = static_cast<int>(y)*2-15;
    const int radius = dx*dx+dy*dy;
    if (kind == RaceParticleKind::smoke) {
        const int alpha = std::max(0, 210-radius);
        return {210,208,205,static_cast<std::uint8_t>(alpha*175/210)};
    }
    const int alpha = std::max(0, 110-radius);
    return {255,214,112,static_cast<std::uint8_t>(alpha*255/110)};
}

static std::array<std::uint8_t,4> sample_particle_cell(const RenderTexture& atlas,
    unsigned left,unsigned top,int width,int height,double u,double v) noexcept {
    // The GPU quad spans the centers of the first and last texels in its cell.
    const double x=u*(width-1),y=v*(height-1);
    const auto x0=static_cast<unsigned>(x),y0=static_cast<unsigned>(y);
    const unsigned x1=std::min(x0+1,unsigned(width-1)),y1=std::min(y0+1,unsigned(height-1));
    const auto pixel=[&](unsigned col,unsigned row){return &atlas.rgba[((top+row)*atlas.width+left+col)*4];};
    const auto a=pixel(x0,y0),b=pixel(x1,y0),c=pixel(x0,y1),d=pixel(x1,y1);
    const double fx=x-x0,fy=y-y0;
    std::array<std::uint8_t,4> color{};
    for(unsigned i=0;i<4;++i)
        color[i]=static_cast<std::uint8_t>(std::lround((a[i]+fx*(b[i]-a[i]))*(1-fy)+(c[i]+fx*(d[i]-c[i]))*fy));
    return color;
}

bool draw_race_particles(std::vector<unsigned char>& rgba,
                         const RenderOptions& options,
                         const RaceParticles& particles,
                         std::string& error,
                         const Frame* track,
                         const Frame* car,
                         const RaceParticleTextures* textures) {
    if (rgba.size() != static_cast<std::uint64_t>(options.width)*options.height*4) {
        error="particle frame size differs from the render options";
        return false;
    }
    if ((track || car) && (!track || !car ||
        track->width()!=options.width || track->height()!=options.height ||
        car->width()!=options.width || car->height()!=options.height)) {
        error="particle depth frames differ from the render options";
        return false;
    }
    const auto atlas_count=particles.environment_emitter_count()?kRaceParticleAtlases.size():kRaceVehicleAtlasCount;
    if (textures && std::any_of(textures->begin(),textures->begin()+atlas_count,
                               [](const auto& atlas) { return !atlas.usable(); })) {
        error = "particle atlas payload is invalid";
        return false;
    }
    CameraFrame camera;
    if (!make_camera_frame(options.camera,options.width,options.height,camera,error)) return false;
    const auto draw = [&](const RaceParticle& particle) {
        VehicleVec3 at;
        double diameter=0, opacity=0;
        std::array<unsigned,3> tint;
        if (!particles.visual(particle,at,diameter,opacity,tint) || opacity <= 0) return;
        const ClipVertex clip=project_point(camera,{at.x,at.z,-at.y});
        if (clip.w <= camera.near_plane || clip.w > camera.far_plane) return;
        const double cx=(clip.x/clip.w+1.0)*options.width*0.5;
        const double cy=(1.0-clip.y/clip.w)*options.height*0.5;
        double pixels=diameter*camera.focal_y*options.height/(2.0*clip.w);
        if (!particle.life_ticks)
            pixels=std::min(pixels,48.0*options.height/720.0);
        if (pixels < 0.5) return;
        const double half=pixels*0.5;
        const int left=std::max(0,static_cast<int>(std::floor(cx-half)));
        const int right=std::min(static_cast<int>(options.width),
                                 static_cast<int>(std::ceil(cx+half)));
        const int top=std::max(0,static_cast<int>(std::floor(cy-half)));
        const int bottom=std::min(static_cast<int>(options.height),
                                  static_cast<int>(std::ceil(cy+half)));
        const bool smoke = particle.kind == RaceParticleKind::smoke;
        const auto atlas_index = static_cast<unsigned>(particle.atlas);
        const auto& layout = particle_layout(particle.atlas,particle.effect);
        const RenderTexture* atlas = textures ? &(*textures)[atlas_index] : nullptr;
        const unsigned cell = race_particle_atlas_cell(particle,particles.step())-layout.first_cell;
        const int width = atlas ? int(atlas->width / layout.columns) : 16;
        const int height = atlas ? int(atlas->height / layout.rows) : 16;
        const auto cell_x = (cell % layout.columns) * width;
        const auto cell_y = (cell / layout.columns) * height;
        for (int y=top; y<bottom; ++y) for (int x=left; x<right; ++x) {
            const double u=(x+0.5-cx)/pixels+0.5,v=(y+0.5-cy)/pixels+0.5;
            std::array<std::uint8_t,4> texel;
            if (atlas) {
                if(u<0 || u>=1 || v<0 || v>=1)continue;
                texel=sample_particle_cell(*atlas,cell_x,cell_y,width,height,u,v);
            } else {
                const auto tx=static_cast<unsigned>(std::clamp(static_cast<int>(width*u),0,width-1));
                const auto ty=static_cast<unsigned>(std::clamp(static_cast<int>(height*v),0,height-1));
                texel = race_particle_texel(particle.kind, tx, ty);
            }
            // 404316 binds effect zero (world.efx). Both techniques modulate
            // the texture and packed diffuse color by two, including alpha.
            const int scale=particle.life_ticks?2:1;
            const int alpha=std::min(255,static_cast<int>(texel[3]*opacity*scale+0.5));
            if (!alpha) continue;
            const auto index=static_cast<std::size_t>(y)*options.width+x;
            if (track) {
                double scene_depth=track->depth()[index];
                if (car->ids()[index]!=kNoTriangle && car->depth()[index]<=scene_depth)
                    scene_depth=car->depth()[index];
                if (clip.z/clip.w > scene_depth) continue;
            }
            const auto pixel=index*4;
            for (unsigned channel=0; channel<3; ++channel) {
                const int source=std::min(255,int((scale*texel[channel]*tint[channel]+127)/255));
                const int value=smoke
                    ? (source*alpha+rgba[pixel+channel]*(255-alpha)+127)/255
                    : std::min(255,static_cast<int>(rgba[pixel+channel])+
                                   (source*alpha+127)/255);
                rgba[pixel+channel]=static_cast<unsigned char>(value);
            }
        }
    };
    for (std::size_t i=0; i<particles.smoke_count(); ++i) draw(particles.smoke(i));
    for (std::size_t i=0; i<particles.spark_count(); ++i) draw(particles.spark(i));
    particles.visit_environment(draw);
    const auto water=particles.visible_water(camera);
    for (std::size_t i=0; i<water.count; ++i) draw(particles.water(water.indices[i]));
    error.clear();
    return true;
}
} // namespace nfsu
