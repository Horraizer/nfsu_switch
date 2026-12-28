#pragma once

#include "nfsu/assets.h"
#include "nfsu/draw_commands.h"
#include "nfsu/track_contact.h"
#include "nfsu/track_residency.h"

namespace nfsu {

// Default diagnostic backing is the recovered permanent set, including the
// original1003 hand-path pins. An optional all-zone GPU backing also supports
// live zone transitions beyond a point-to-point finish or in free driving.
// Backing coverage does not change the native live request or visibility set.
constexpr std::size_t kTrackSliceDrawLimit = 2047;
constexpr std::size_t kTrackSliceResourceLimit = 8192;
constexpr std::size_t kTrackZoneBackingResourceLimit = kDrawResourceCapacity;
struct TrackSlice {
    // GPU backing coverage, independent of the native live request set.
    TrackStreamSet backing_set = TrackStreamSet::permanent;
    // Extra GPU backing only. Not part of the native startup request.
    std::vector<std::size_t> route_records;
    std::uint32_t event_number = 1;
    unsigned race_index = 0;
    std::uint32_t track_number = 1003;
    PreparedTrackScene scene;
    std::vector<std::uint32_t> world_models;
    std::vector<TextureAnimation> animations;
    TrackObjectReport objects;
    TrackContactWorld contacts;
    std::vector<TrackResidencyPathPoint> path;
    AssetCheckReport assets;
    std::size_t sections = 0;
    std::uint64_t input_bytes = 0;
    std::size_t texture_spillover_sections = 0;
    std::uint64_t texture_spillover_bytes = 0;
    std::uint64_t streaming_bytes = 0;
    std::uint64_t texture_bytes = 0;
};

// Synchronous parsing checkpoints. Exceptions propagate for cancellation and
// unwind temporary buffers; callbacks may sample the platform allocator.
class TrackSliceLoadObserver {
public:
    virtual ~TrackSliceLoadObserver() = default;
    virtual void checkpoint(const char* phase) = 0;
};

// Runs the #47 first-lap asset check before parsing. All paths are resolved
// from that manifest, read-only. Failure leaves slice empty.
bool load_track_slice(FileSystemService& files, const std::filesystem::path& root,
                      TrackSlice& slice, std::string& error,
                      AssetCheckObserver* observer = nullptr,
                      TrackSliceLoadObserver* loading = nullptr,
                      std::uint32_t event_number = 1, bool world_mips = false,unsigned race_index=0,
                      TrackStreamSet backing_set=TrackStreamSet::permanent);

struct TrackSliceFrame {
    RecordedCommands commands;
    std::size_t sample = 0;
    std::size_t visible = 0;
    std::uint64_t triangles = 0;
    std::uint64_t unplaced = 0;
    double far_plane = 0;
    TrackContactStatus contact_status = TrackContactStatus::refused;
    TrackContact contact;
};

// Both camera and frustum derive from the same orbit basis. Used by the
// console and the desktop tests, including the raw-slot coordinate map.
bool track_slice_view(const TrackResidencyPathPoint& point, double yaw_offset,
                      double far_plane, RenderOptions& options,
                      TrackFrustum& frustum, std::string& error);

// Try far planes 250, 125, 62.5, 31.25 until the complete culled draw list
// fits 2047 entries. Never truncate a list. Show the selected far plane.
// A refused collision query or unrenderable frame fails with a diagnostic.
bool make_track_slice_frame(const TrackSlice& slice, std::size_t sample,
                            double yaw_offset, TrackSliceFrame& frame,
                            std::string& error);

} // namespace nfsu
