#pragma once
#include "nfsu/track_draw_list.h"
#include "nfsu/render.h"
#include "nfsu/gpu_upload.h"
#include "nfsu/track_contact.h"
#include "nfsu/car_shading.h"

namespace nfsu {
struct WetRoadLamp {
    float position[3]{};
    float direction[3]{};
    float reflected_height = 0;
};
struct CarLightNode {
    float center[3]{},extent[3]{};
    std::int16_t count=0; // Positive child count or negated light count.
    std::uint16_t indices[10]{};
};
struct WetRoadLamps {
    std::vector<WetRoadLamp> lights;
    std::vector<FrontendPointLight> car_lights;
    std::vector<CarLightNode> light_tree;
    RenderTexture texture;
    std::array<TrackVertex, 4> vertices{};
    std::array<std::uint16_t, 6> indices{{0, 1, 2, 0, 2, 3}};
};
std::size_t select_track_car_lights(const WetRoadLamps& lamps,const float (&position)[3],
                                    std::array<FrontendPointLight,10>& selected) noexcept;
bool load_wet_road_lamps(const std::filesystem::path& root, const TrackContactWorld& world,
                         WetRoadLamps& lamps, std::string& error, std::int16_t track_number = 1003);
bool wet_road_lamp_ground_height(WetRoadLamp& lamp, float ground_height);
bool wet_road_lamp_placement(const WetRoadLamp& lamp, const CameraFrame& camera, unsigned width,
                             TrackTransform& out, std::uint8_t& alpha);
bool append_wet_lamp_uploads(const WetRoadLamps& lamps, UploadTable& uploads, std::string& error);
bool render_wet_road_lamps(const WetRoadLamps& lamps, const RenderOptions& options,
                           const CameraFrame& camera, unsigned display_width,
                           const RenderLimits& limits, Frame& frame, RenderStats& stats, std::string& error);

struct TrackReflectionCache {
    std::vector<std::array<float, 6>> bounds;
    std::vector<std::vector<std::uint32_t>> groups;
};
void prepare_track_reflection_cache(const PreparedTrackScene& scene, TrackReflectionCache& cache);
TrackTransform track_reflection_transform(const PreparedTrackInstance& instance);
using TrackReflectionCorners = std::array<Vec3, 8>;
TrackReflectionCorners track_reflection_corners(const PreparedTrackInstance& instance,
                                                const std::array<float, 6>& bounds);
bool track_reflection_visible(const TrackReflectionCorners& corners, const CameraFrame& camera);
bool track_reflection_visible(const PreparedTrackInstance& instance,
                              const std::array<float, 6>& bounds, const CameraFrame& camera);
bool track_reflection_entries(const PreparedTrackScene& scene, const RenderOptions& options,
                              std::vector<TrackDrawListEntry>& entries, std::string& error,
                              const TrackReflectionCache* cache = nullptr, bool cull = true,
                              const TrackResidency* residency = nullptr);
}
