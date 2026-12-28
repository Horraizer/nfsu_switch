#pragma once
#include <functional>

#include "nfsu/draw_commands.h"
#include "nfsu/gpu_scene_profile.h"
#include "nfsu/deko_gpfifo_budget.h"
#include "nfsu/race_hud.h"
#include "nfsu/deko_scene_target.h"
#include "nfsu/speed_blur.h"
#include "nfsu/split_layout.h"
#include <memory>

namespace nfsu {
struct FrontendUiAtlas;
struct FrontendUiFrame;
class StartupJournal;
struct DekoPresentTiming {
    double acquire_ms = 0;
    double fence_wait_ms = 0;
    double uniform_write_ms = 0;
    double record_ms = 0;
    double finish_ms = 0;
    double submit_ms = 0;
};
struct DekoUpdateTiming {
    double validation_ms = 0;
    double uniform_write_ms = 0;
};
struct DekoSplitTiming {
    struct View {
        double source_ms=0,validate_ms=0,uniforms_ms=0,record_ms=0,submit_ms=0;
        // Completed GPU timestamps are from the previous presentation.
        double gpu_ms=-1,reflections_gpu_ms=-1,world_gpu_ms=-1,dynamic_gpu_ms=-1,
               upscale_gpu_ms=-1,hud_gpu_ms=-1;
    };
    std::array<View,2> views{};
    double fence_ms=0,acquire_ms=0,queue_ms=0;
};
struct DekoMemoryUsage {
    std::uint64_t frame_uniform_bytes = 0;
    std::uint64_t static_uniform_bytes = 0;
    std::uint64_t prepared_command_bytes = 0;
};
struct DekoGpfifoUsage {
    std::uint32_t last_entries = 0, max_entries = 0;
    std::uint32_t last_lists = 0;
};

// Switch-only owner of the device, queue, resident uploads and swapchain.
// The borrowed commands and their scene must stay alive through close().
// All work uses one queue. Presentation keeps two command and uniform slots;
// each slot's fence completes before its storage is reused. Updates replace
// only draw selection; the uploaded scene remains resident.
class DekoRenderer {
public:
    DekoRenderer();
    ~DekoRenderer();
    DekoRenderer(const DekoRenderer&) = delete;
    DekoRenderer& operator=(const DekoRenderer&) = delete;
    // Offscreen mode owns no native window, so a diagnostic framebuffer may
    // stay open. Both modes record exactly the same draw path.
    // opaque_first submits depth-writing opaque track draws first, so the
    // sky that follows them is depth-rejected wherever the world covers it.
    // sky_with_opaque is a diagnostic only: it moves the sky into the opaque
    // pass at its list position, as before issue 227, for console A/B runs.
    // scene_height is zero/native, or a presentation-only A/B target from
    // plan_deko_scene_target. The GPU scene timer includes the linear upscale.
    bool open(const RecordedCommands& commands, std::string& error, bool presentation = true,
              std::size_t draw_capacity = 0, bool profile_frame = false,
              bool opaque_first = false, bool sky_with_opaque = false,
              std::uint32_t scene_height = 0,
              const RaceHudAtlas* hud_atlas = nullptr);
    bool open_race_target(const RecordedCommands&, std::string&, std::size_t draw_capacity,
                          bool profile_frame, bool sky_with_opaque, std::uint32_t& scene_height,
                          const RaceHudAtlas*, bool split_screen = false, const FrontendUiAtlas* pause_atlas = nullptr,
                          bool request_blur = true);
    using SplitViewSource=std::function<bool(unsigned,const RecordedCommands*&,const RaceHudFrame*&,std::string&)>;
    // Consume each borrowed view before requesting the next one.
    bool present_split(const SplitViewSource&,std::string&,SplitLayout=SplitLayout::stacked,
                       DekoSplitTiming* timing=nullptr,const FrontendUiFrame* shared_ui=nullptr);
    // Replace drained scene uploads without detaching the native window or
    // changing the displayed image. Both source owners survive this call.
    bool replace_frontend(const RecordedCommands&,std::size_t capacity,std::string& error);
    bool open_frontend(const RecordedCommands& commands,const FrontendUiAtlas& atlas,std::string& error,
                       std::uint32_t scene_height=0,bool profile_passes=false,StartupJournal* startup_journal=nullptr,
                       std::size_t draw_capacity=0);
    // Finish-screen transition after all race submissions have completed.
    bool set_frontend_overlay(const FrontendUiAtlas& atlas,std::string& error,bool final=true);
    // Shared two-human results use the existing full-size targets/resources.
    bool finish_split_presentation(std::string& error);
    bool restore_race_overlay(const RaceHudAtlas& atlas,std::string& error);
    // Opaque finish loading has exclusive UI ownership while the worker
    // mutates the race scene. Never traverse a borrowed draw in this mode.
    bool present_loading(const FrontendUiFrame& frame,std::string& error);
    bool present_frontend(const FrontendUiFrame& frame,std::string& error,DekoPresentTiming* timing=nullptr);
    // Mode changes replace the swapchain and its scene/depth images after
    // waiting for GPU work. Resident assets are uploaded again on this rare path.
    bool reconfigure_target(const RecordedCommands& commands, std::string& error,
                            std::size_t draw_capacity, bool profile_frame,
                            bool sky_with_opaque, std::uint32_t& scene_height,
                            const RaceHudAtlas* hud_atlas, bool split_screen = false,
                            const FrontendUiAtlas* pause_atlas = nullptr,
                            bool request_blur = true);
    // Reuses resident GPU resources. Presentation may have a frame in flight.
    bool update(const RecordedCommands& commands, std::string& error,
                DekoUpdateTiming* timing = nullptr);
    std::uint64_t gpu_bytes() const noexcept;
    DekoMemoryUsage memory_usage() const noexcept;
    DekoGpfifoUsage gpfifo_usage() const noexcept;
    // Offscreen only. Tight top-first RGBA8 after a completed GPU copy and
    // fence. Times include command recording/submission/wait; upload and
    // allocation are excluded. No CPU rasterizer is invoked here.
    bool capture(std::vector<unsigned char>& rgba, double& render_ms,
                 double& readback_ms, std::string& error,
                 const RaceHudFrame* hud_frame = nullptr);
    bool present(std::string& error, DekoPresentTiming* timing = nullptr,
                 const DekoSceneFrame* scene_frame = nullptr,
                 const RaceHudFrame* hud_frame = nullptr,
                 const FrontendUiFrame* song_card = nullptr);
    void set_speed_blur(const SpeedBlurFrame& frame);
    void enable_speed_blur_probe(bool enabled) noexcept;
    bool speed_blur_probe_complete() const noexcept;
    void prepare_ab_trace(bool passes = true);
    void dump_ab_trace() const;
    void reset_gpu_profile();
    const DekoGpuProfile& gpu_profile() const noexcept;
    std::uint64_t profile_storage_bytes() const noexcept;
    bool close(std::string& error);
private:
    bool reset_target(std::string& error);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace nfsu
