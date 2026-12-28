#pragma once
#include "nfsu/race_session.h"
#include "nfsu/car_assets.h"
#include "nfsu/draw_commands.h"
#include <array>
#include <filesystem>
#include <vector>

namespace nfsu {
struct WheelSkidInput {
    VehicleVec3 point,normal{0,0,1},velocity,side{0,1,0};
    float width=0,friction_usage=0,load_kn=0;
    std::uint32_t surface=0;
    bool contact=false,sliding=false,inhibited=false;
};
struct WheelSkidSample {
    VehicleVec3 point,cross_section;
    float opacity=0;
    unsigned texture=0;
};
// Native587E90 gates/width/opacity, with the supplied local ground plane in
// place of its two world queries. False breaks the current ribbon.
bool original_wheel_skid(const WheelSkidInput&,WheelSkidSample&) noexcept;

// Original textures and emission rules, bounded output-only ribbon adapter.
// Player-wheel output, three material batches, no per-mark draw calls or
// physics queries. Remote selector3 wheel-effect telemetry is not inferred.
class RaceSkidMarks {
public:
    // 41F8DE -> 589BA0 counts sets. 5894E0 appends eight points per set.
    static constexpr unsigned kPoints=8,kRoadSets=128,kDriftSets=512;
    explicit RaceSkidMarks(bool drift=false);
    bool load(const std::filesystem::path&,const CarAssets&,std::string&);
    void reset() noexcept;
    void advance(const RaceSession&) noexcept;
    bool append(RecordedCommands&,std::string&,bool second_player=false);
    bool set_wheel_widths(const std::filesystem::path&,const CarAssets&,std::string&);
    void place(RecordedCommands&,std::size_t first,const CameraFrame* view=nullptr);
    std::size_t segment_count() const noexcept {return count_;}
    std::size_t resident_bytes() const noexcept;
    // Explicit adapter seam also used by the native-emission regression.
    void observe(unsigned wheel,const WheelSkidSample* sample) noexcept;
private:
    struct Set {
        std::array<WheelSkidSample,kPoints> points;
        Vec3 center{},extent{};
        std::uint64_t used=0,created=0;
        unsigned size=0;
    };
    struct Link {
        WheelSkidSample last;
        VehicleVec3 direction;
        double distance=0;
        std::size_t slot=0;
        bool active=false,has_slot=false;
    };
    std::vector<Set> sets_;
    std::array<Link,4> links_{};
    std::array<float,4> widths_{};
    std::array<RenderTexture,3> textures_;
    // One packed stream for all materials. The last quad is a degenerate
    // placeholder for empty draws, even when the history is completely full.
    std::vector<MeshVertex> vertices_;
    std::vector<std::uint16_t> indices_;
    std::array<std::size_t,3> visible_{};
    std::uint64_t tick_=0,access_=0;
    std::size_t allocated_=0,count_=0,streamed_=0;
    bool have_tick_=false,dirty_=true;
    void rebuild() noexcept;
};
}
