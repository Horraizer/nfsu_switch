#include "nfsu/deko_overlay_upload.h"
#include "nfsu/frontend_glow_fast.h"
#include "nfsu/frontend_room_fast.h"
#include "nfsu/race_effect_fast.h"
#include "nfsu/race_particle_shader.h"
#include "nfsu/race_particle_flat.h"
#include "nfsu/race_particle_tiles.h"
#include "deko_renderer.h"
#include "frontend_startup_trace.h"
#include "nfsu/frontend.h"
#include "nfsu/memory_budget.h"
#include "nfsu/draw_execution.h"
#include "nfsu/deko_gpfifo_budget.h"
#include "nfsu/deko_memory_usage.h"
#include "nfsu/deko_command_memory.h"
#include "nfsu/deko_draw_order.h"
#include "nfsu/deko_draw_bindings.h"
#include "nfsu/deko_texture_layout.h"
#include "nfsu/deko_speed_blur.h"
#if defined(NFSU_SPEED_BLUR_PROBE)
#include "nfsu/speed_blur_reference.h"
#endif

#include <deko3d.hpp>
#include <switch.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <new>
#include <utility>
#include <vector>
#if defined(NFSU_DEKO_DEBUG_DIAGNOSTICS)
#include <unistd.h>
#endif

namespace nfsu {
namespace {
namespace sm = shader_manifest;
constexpr std::uint32_t kDataFlags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
constexpr std::uint32_t kImageFlags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
static_assert(DK_MEMBLOCK_ALIGNMENT == kDekoMemBlockAlignment);
static_assert(DK_IMAGE_LINEAR_STRIDE_ALIGNMENT == kDekoImageLinearStrideAlignment);
static_assert(DK_UNIFORM_BUF_ALIGNMENT == kDekoUniformBufferAlignment);
static_assert(sizeof(DkImageDescriptor) == kDrawDescriptorBytes);
static_assert(sizeof(DkSamplerDescriptor) == kDrawDescriptorBytes);

std::uint64_t align_up(std::uint64_t n, std::uint64_t a) { return (n + a - 1) & ~(a - 1); }
double elapsed_ms(std::uint64_t start) {
    return armTicksToNs(armGetSystemTick() - start) / 1000000.0;
}
constexpr DkCompareOp kCompare[] = {DkCompareOp_Never, DkCompareOp_Less,
    DkCompareOp_Equal, DkCompareOp_Lequal, DkCompareOp_Greater, DkCompareOp_NotEqual,
    DkCompareOp_Gequal, DkCompareOp_Always};
constexpr DkBlendFactor kFactor[] = {DkBlendFactor_Zero, DkBlendFactor_One,
    DkBlendFactor_SrcColor, DkBlendFactor_InvSrcColor, DkBlendFactor_SrcAlpha,
    DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha, DkBlendFactor_InvDstAlpha,
    DkBlendFactor_DstColor, DkBlendFactor_InvDstColor};
constexpr DkBlendOp kBlend[] = {DkBlendOp_Add, DkBlendOp_Sub, DkBlendOp_RevSub,
    DkBlendOp_Min, DkBlendOp_Max};
} // namespace

struct DekoRenderer::Impl {
    // Destroy in reverse order: command buffer and swapchain, memory, queue,
    // then device. shutdown() first waits for every last use of that memory.
    // The debug callback must outlive the device across a paused resize.
    struct Diagnostics {
        char diagnostic[768]{};
        bool allocating_water=false,water_allocation_failed=false;
    };
    std::unique_ptr<Diagnostics> diagnostics=std::make_unique<Diagnostics>();
    dk::UniqueDevice device;
    dk::UniqueQueue queue;
    std::vector<dk::UniqueMemBlock> blocks;
    dk::UniqueSwapchain swapchain;
    dk::UniqueCmdBuf cmd;
    std::array<dk::UniqueCmdBuf, 2> static_cmd;
    dk::MemBlock buffers, images, staging, uniforms, static_uniforms, descriptors, readback;
    dk::MemBlock query_memory,frontend_query_memory;
    dk::MemBlock streamed_memory;
    std::vector<std::pair<std::size_t,std::uint64_t>> streamed_resources;
    std::vector<std::uint64_t> streamed_offsets;
    std::vector<unsigned char> flat_color_watch,flat_color_valid;
    struct FlatParticleMaterial {const RecordedDraw* definition=nullptr;bool unit_alpha=false;};
    std::array<FlatParticleMaterial,128> flat_particle_materials{};
    std::size_t flat_particle_material_count=0;
    std::uint64_t streamed_stride=0;
    std::size_t streamed_slot=0;
    const RecordedDraw* water_draw=nullptr;
    const RecordedDraw* smoke_draw=nullptr;
    std::unique_ptr<RaceParticleTiles> water_tiles;
    std::array<dk::UniqueCmdBuf,2> water_commands;
    DkCmdList water_list=0;
    unsigned compact_water_offset=0,compact_water_bytes=0;
    dk::Shader span_vertex;
    unsigned water_width=0,water_height=0;
    static constexpr unsigned water_command_bytes=16*1024;
    dk::Image water_edge_mask,water_color,water_depth;
    dk::MemBlock water_descriptors,water_recording_memory;
    std::array<dk::UniqueCmdBuf,2> water_recorders;
    dk::Shader water_fullscreen,water_seed,water_resolve,water_accumulate;
    dk::Shader smoke_depth,smoke_resolve;
    bool smoke_layer_ready=false;
    bool water_ready=false,water_accumulating=false,heavy_water=false;
    bool spans_enabled=false,water_span_list=false;
    unsigned span_fixed_bytes=0;
    std::array<unsigned,RaceParticleSpans::viewport_count+1> span_group_bytes{};
    struct AbGpuRow { DekoSceneFrame frame; double total; std::array<double,7> stages; bool valid; };
    std::vector<AbGpuRow> ab_rows;
    bool ab_passes=true;
    dk::Shader room_shader, frontend_body, frontend_sprite;
    bool room_ready=false;
    bool frontend_profile_passes=false;
    StartupJournal* startup_journal=nullptr;
    bool trace(const char* stage,std::string& error,const char* name="none",std::uint64_t bytes=0) {
        return trace_frontend_startup(startup_journal,stage,error,name,bytes,gpu_bytes);
    }
    std::array<bool,2> frontend_query_pending{};
    unsigned frontend_profile_samples=0;
    std::size_t frontend_car_begin=0,frontend_car_end=0;
    dk::MemBlock hud_image_memory, hud_staging, hud_vertices, hud_indices;
    dk::MemBlock hud_uniforms, hud_descriptors;
    dk::Image hud_image;
    bool hud_enabled = false;
    dk::MemBlock reflection_uniforms, frontend_light_uniforms;
    dk::MemBlock reflected_color_memory,reflected_depth_memory,cube_color_memory,cube_depth_memory;
    dk::MemBlock second_cube_memory;
    dk::Image reflection_color, reflection_depth;
    bool reflection_ready = false;
    dk::MemBlock frontend_cube_uniforms;
    dk::MemBlock headlight_uniforms, movable_uniforms;
    dk::MemBlock animated_descriptors;
    std::size_t animation_descriptor_stride=0,animation_aliases=0;
    DkGpuAddr image_descriptors(std::size_t slot) {
        return (animation_aliases || (split_screen && frontend_cube_ready)) ?
            animated_descriptors.getGpuAddr()+slot*animation_descriptor_stride : descriptors.getGpuAddr();
    }

    std::vector<std::size_t> movable_slots;
    std::vector<unsigned char> movable_uploaded;
    std::array<bool,2> cube_initialized{};
    std::array<dk::Image,2> frontend_cube_color;
    dk::Image frontend_cube_depth;
    bool frontend_cube_ready=false;
    bool frontend_first_frame=true;
    std::size_t frontend_cube_capacity=0;
    static constexpr std::size_t reflection_capacity = 4096;
    std::size_t reflection_limit=reflection_capacity;
    std::uint32_t reflection_width = 160, reflection_height = 90;
    std::array<dk::MemBlock, 2> static_command_memory;
    std::array<dk::MemBlock, 2> command_memory;
    MemoryArena buffer_arena, image_arena, staging_arena, uniform_arena;
    UploadLedger ledger;
    std::vector<UploadHandle> handles;
    std::vector<UploadRecord> records;
    std::vector<dk::Image> textures;
    std::size_t first_texture=kNoHandle;
    std::vector<ArenaAllocation> padded_staging;
    ArenaAllocation uniform_allocation;
    bool uniform_live = false;
    std::array<dk::Fence, 2> frame_fences{};
    std::array<bool, 2> frame_in_flight{};
    std::array<bool, 2> query_pending{};
    std::array<DekoSceneFrame, 2> query_frames{};
    std::array<std::uint64_t, 2> query_generations{};
    DekoGpuProfile gpu_profile;
    std::uint64_t profile_generation = 1;
    bool profile_enabled = false;
    bool query_recording = false;
    bool opaque_first = false;
    bool sky_with_opaque = false;
    std::array<dk::Image, 2> colors;
    std::array<dk::Image, 2> scene_colors;
    std::array<dk::Image, 2> depths;
    DekoSceneTarget scene_target;
    bool fxaa_enabled=false;
    static constexpr unsigned query_stride=176;
    bool split_query_pending=false;
    bool split_screen=false;
    SplitLayout split_layout=SplitLayout::stacked;
    bool high_resolution_refused=false;
    bool speed_blur_requested=true, speed_blur_enabled=false;
    SpeedBlurFrame speed_blur_frame;
#if defined(NFSU_SPEED_BLUR_PROBE)
    // One full active NOS frame. Compare actual GPU passes with the RGBA8
    // reference checked against the original ps_1_1 effect. Timing is perturbed.
    dk::MemBlock speed_blur_probe;
    bool speed_blur_probe_recorded=false, speed_blur_probe_enabled=false;
    int speed_blur_probe_slot=-1;
    SpeedBlurFrame speed_blur_probe_frame;
    std::array<std::size_t,5> blur_probe_offsets{},blur_probe_bytes{};
    std::size_t blur_probe_total=0;
    void sample_blur(unsigned stage,const dk::ImageView& view,unsigned width,unsigned height) {
        if(!speed_blur_probe_enabled||speed_blur_probe_recorded||speed_blur_frame.alpha<240)return;
        cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
        cmd.copyImageToBuffer(view,{0,0,0,width,height,1},
            {speed_blur_probe.getGpuAddr()+blur_probe_offsets[stage],width*4,0});
        cmd.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
    }
    void consume_blur_probe(std::size_t slot) {
        if(speed_blur_probe_slot!=int(slot))return;
        const auto* data=static_cast<const unsigned char*>(speed_blur_probe.getCpuAddr());
        const auto& f=speed_blur_probe_frame;
        const auto* input=data+blur_probe_offsets[0];
        std::vector<unsigned char> source(input,input+blur_probe_bytes[0]);
        auto expected=diagnostic::speed_blur_reference(source,scene_target.width,scene_target.height,f);
        std::printf("BLUR_PROBE full_rgba=1 source=%ux%u alpha=%u offsets=%.9g,%.9g,%.9g,%.9g timing_perturbed=1\n",
            scene_target.width,scene_target.height,unsigned(f.alpha),f.offsets[0],f.offsets[1],f.offsets[2],f.offsets[3]);
        for(unsigned index=0;index<4;++index) {
            std::array<std::uint32_t,8> words{};
            std::memcpy(words.data(),static_cast<const unsigned char*>(speed_blur_uniforms.getCpuAddr())+(slot*4+index)*256,sizeof words);
            std::printf("BLUR_CONSTANTS stage=%u words=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
                index+1,words[0],words[1],words[2],words[3],words[4],words[5],words[6],words[7]);
        }
        bool guards=true;
        for(unsigned stage=0;stage<5;++stage) {
            const auto start=blur_probe_offsets[stage]+blur_probe_bytes[stage];
            const auto end=stage==4?blur_probe_total:blur_probe_offsets[stage+1];
            for(auto i=start;i<end;++i)guards=guards&&data[i]==0xCD;
        }
        for(unsigned stage=1;stage<5;++stage) {
            const auto* actual=data+blur_probe_offsets[stage];const auto& reference=expected.image[stage];
            unsigned maximum[4]={},bad[4]={};unsigned long long sum[4]={};
            std::size_t first=reference.size();unsigned long long hash=14695981039346656037ULL;
            for(std::size_t i=0;i<reference.size();++i) {
                const unsigned c=unsigned(i%4),difference=unsigned(std::abs(int(actual[i])-int(reference[i])));
                maximum[c]=std::max(maximum[c],difference);sum[c]+=difference;
                if(difference>3){++bad[c];if(first==reference.size())first=i;}
                hash=(hash^actual[i])*1099511628211ULL;
            }
            const double count=double(reference.size()/4);
            std::printf("BLUR_PASS stage=%u pixels=%zu rgba_max=%u,%u,%u,%u rgba_mae=%.6f,%.6f,%.6f,%.6f over3=%u,%u,%u,%u hash=%016llx\n",
                stage,reference.size()/4,maximum[0],maximum[1],maximum[2],maximum[3],
                sum[0]/count,sum[1]/count,sum[2]/count,sum[3]/count,bad[0],bad[1],bad[2],bad[3],hash);
            if(stage==1 || stage==2) {
                // Preserve the actual radial input/output for offline analysis.
                // This one-shot probe is deliberately excluded from FPS data.
                constexpr char digits[]="0123456789abcdef";
                char line[1025];
                for(std::size_t offset=0;offset<reference.size();offset+=512) {
                    const auto bytes=std::min<std::size_t>(512,reference.size()-offset);
                    for(std::size_t i=0;i<bytes;++i) {
                        const auto value=actual[offset+i];line[i*2]=digits[value>>4];line[i*2+1]=digits[value&15];
                    }
                    line[bytes*2]=0;
                    std::printf("BLUR_DATA stage=%u offset=%zu hex=%s\n",stage,offset,line);
                }
                std::printf("BLUR_DATA_END stage=%u bytes=%zu hash=%016llx\n",stage,reference.size(),hash);
            }
            if(first<reference.size())std::printf("BLUR_DIFF stage=%u x=%zu y=%zu channel=%zu actual=%u expected=%u\n",
                stage,(first/4)%expected.width[stage],(first/4)/expected.width[stage],first%4,
                unsigned(actual[first]),unsigned(reference[first]));
        }
        std::printf("BLUR_PROBE_END guards=%s one_frame=1 reference=d3d9_ps_1_1_checked\n",guards?"PASS":"FAIL");
        std::fflush(stdout);speed_blur_probe_slot=-1;
    }
#endif
    dk::Shader speed_blur_vertex,speed_blur_fragment,speed_blur_reduce,speed_blur_copy;
    std::array<dk::Image,2> speed_blur_colors;
    dk::MemBlock speed_blur_descriptors,speed_blur_uniforms;
    std::array<dk::MemBlock,2> speed_blur_memory;
    bool streaks_requested=true,streaks_enabled=false, streaks_initialized=false;
    dk::MemBlock previous_streak;
    dk::Image previous_color;
    DekoSceneTarget previous_target;
    DekoLightHistory light_history;
    static_assert(kDekoPreparedDrawCapacity<=65536);
    dk::Shader streak_vertex,streak_fade_fragment,streak_copy_fragment;
    dk::Image streak_color;
    dk::MemBlock streak_descriptors,streak_memory;
    bool msaa_enabled=false;
#if defined(NFSU_RACE_MSAA8)
    static constexpr DkMsMode msaa_mode=DkMsMode_8x;
    static constexpr unsigned msaa_samples=8;
#else
    static constexpr DkMsMode msaa_mode=DkMsMode_2x;
    static constexpr unsigned msaa_samples=2;
#endif
    std::uint64_t msaa_budget_extra=0;
    std::uint64_t mip_budget_extra=0;
#if defined(NFSU_DEKO_DEBUG_DIAGNOSTICS)
    bool msaa_first_frame=true;
#else
    bool msaa_first_frame=false;
#endif
    dk::Image msaa_color;
    dk::Shader fxaa_vertex,fxaa_fragment;
    dk::MemBlock fxaa_descriptors;
    std::array<dk::Image,2> fxaa_colors;
    dk::Shader shadow_vertex, shadow_fragment, headlight_vertex;
    dk::Shader foliage;
    bool foliage_ready=false;
    dk::Shader vertex, textured, textured_opaque, race_particle, race_particle_flat_vertex, race_particle_flat_fragment, race_world, fallback, frontend_vertex, frontend_fragment;
    bool race_world_available = false;
    bool race_stages_ready = false;
    dk::Shader race_body, race_glow, race_diffuse, race_receiver, race_hud;
    dk::Shader frontend_car_vertex, frontend_car_fragment;
#if defined(NFSU_FRONTEND_PREFLIGHT)
    dk::Shader probe_vertex,probe_constant,probe_textured;
#endif
    dk::Shader car_vertex, car_fragment, sky_vertex, sky_fragment;
    const RecordedCommands* commands = nullptr;
    const PreparedCommandSource* package = nullptr;
    std::vector<const RecordedDraw*> static_definitions;
    std::vector<const RecordedDraw*> dynamic_definitions;
    std::vector<std::size_t> dynamic_submission_order;
    std::vector<std::size_t> static_group_slots;
    DekoCubeRanges cube_ranges;
    std::array<std::vector<DkCmdList>, 2> static_lists;
    std::array<DekoTrackSelection,2> static_selection;
    DekoGpfifoUsage gpfifo_usage;
    std::size_t static_instances = 0;
    std::size_t dynamic_capacity = 0;
    std::uint32_t package_width = 0, package_height = 0;
    std::array<unsigned char, 4> package_clear{};
    UploadTable uploaded;
    std::size_t draw_capacity = 0;
    std::uint64_t fence_number = 0;
    std::uint64_t gpu_bytes = 0;
    std::uint64_t gpu_peak_bytes = 0;
    std::array<std::uint32_t, 2> command_bytes{};
    std::uint32_t uniform_stride = 0;
    std::uint32_t sampler_offset = 0;
    bool shut_down = false;

    static void debug(void* owner, const char* context, DkResult result, const char* message) {
        if (result == DkResult_Success) return;
        auto& self = *static_cast<Diagnostics*>(owner);
        // An optional allocation can report OOM through the SDK debug callback
        // as well as by returning a null handle. Keep other driver faults fatal.
        if (result==DkResult_OutOfMemory && self.allocating_water) {
            self.water_allocation_failed=true;
            return;
        }
        // Preserve the initiating fault instead of a later cascade.
        if(self.diagnostic[0])return;
        // No allocation, exception or UI operation from a driver callback.
        std::snprintf(self.diagnostic, sizeof self.diagnostic, "deko3d %s (%u): %s",
            context ? context : "unknown", static_cast<unsigned>(result), message ? message : "failure");
#if defined(NFSU_DEKO_DEBUG_DIAGNOSTICS)
        // The validating SDK can report before the outer healthy() check.
        // Write immediately without allocating or touching presentation UI.
        ::write(STDERR_FILENO,self.diagnostic,std::strlen(self.diagnostic));
        ::write(STDERR_FILENO,"\n",1);
#endif
    }

    bool healthy(std::string& error) {
        if (diagnostics->diagnostic[0]) { error = diagnostics->diagnostic; return false; }
        if (queue && queue.isInErrorState()) { error = "deko3d queue entered error state"; return false; }
        return true;
    }

    std::uint64_t gpu_limit() const { return kGpuBudgetPlaceholder + msaa_budget_extra + mip_budget_extra; }
    dk::ImageLayout render_layout(DkImageFormat format, unsigned width, unsigned height,
                                  std::uint32_t flags=DkImageFlags_UsageRender,
                                  DkMsMode samples=DkMsMode_1x) {
        dk::ImageLayoutMaker maker{device};
        maker.setFormat(format).setDimensions(width,height).setFlags(flags)
            .setType(samples==DkMsMode_1x?DkImageType_2D:DkImageType_2DMS).setMsMode(samples);
        dk::ImageLayout layout;
        maker.initialize(layout);
        return layout;
    }

    dk::ImageLayout compress_layout(const char* name, const dk::ImageLayout& ordinary,
                                    DkImageFormat format, unsigned width, unsigned height,
                                    std::uint32_t flags=DkImageFlags_UsageRender,
                                    DkMsMode samples=DkMsMode_1x, unsigned slots=1) {
        const auto ordinary_bytes=align_up(ordinary.getSize(),DK_MEMBLOCK_ALIGNMENT);
        auto layout=render_layout(format,width,height,flags|DkImageFlags_HwCompression,samples);
        if (align_up(layout.getSize(),DK_MEMBLOCK_ALIGNMENT)>ordinary_bytes) {
            // A shorter tile can reclaim edge padding before the SDK's
            // 64 KiB rounding. Never take space from a later scene/UI load.
            dk::ImageLayoutMaker maker{device};
            maker.setFormat(format).setDimensions(width,height)
                .setFlags(flags|DkImageFlags_HwCompression|DkImageFlags_CustomTileSize)
                .setType(samples==DkMsMode_1x?DkImageType_2D:DkImageType_2DMS).setMsMode(samples);
            for (const auto tile : {DkTileSize_EightGobs,DkTileSize_FourGobs,DkTileSize_TwoGobs,DkTileSize_OneGob}) {
                maker.setTileSize(tile).initialize(layout);
                if (align_up(layout.getSize(),DK_MEMBLOCK_ALIGNMENT)<=ordinary_bytes) break;
            }
        }
        if (align_up(layout.getSize(),DK_MEMBLOCK_ALIGNMENT)>ordinary_bytes) return ordinary;
        std::printf("GPU_TARGET_HWCOMPRESSION resource=%s size=%ux%u samples_log2=%u bytes=%llu align=%u slots=%u\n",
            name,width,height,unsigned(samples),(unsigned long long)layout.getSize(),layout.getAlignment(),slots);
        return layout;
    }

    dk::ImageLayout compressed_target(const char* name, DkImageFormat format, unsigned width,
                                      unsigned height, unsigned slots=1, std::uint32_t flags=DkImageFlags_UsageRender) {
        return compress_layout(name,render_layout(format,width,height,flags),format,width,height,
                               flags,DkMsMode_1x,slots);
    }

    bool block(std::uint64_t bytes, std::uint32_t flags, const char* name,
               dk::MemBlock& out, std::string& error) {
        bytes = align_up(bytes ? bytes : 1, DK_MEMBLOCK_ALIGNMENT);
        if(!trace("allocation.before",error,name,bytes))return false;
        if (bytes > kMaxUploadResourceBytes || gpu_bytes + bytes > gpu_limit()) {
            high_resolution_refused=scene_target.output_height==1080;
            std::printf("GPU_BUDGET resource=%s requested=%llu resident=%llu limit=%llu\n",name,
                (unsigned long long)bytes,(unsigned long long)gpu_bytes,
                (unsigned long long)(kGpuBudgetPlaceholder+msaa_budget_extra+mip_budget_extra));
            error = std::string(name) + ": GPU memory budget exceeded"; return false;
        }
        dk::UniqueMemBlock memory = dk::MemBlockMaker{device, static_cast<std::uint32_t>(bytes)}
            .setFlags(flags).create();
        if (!memory || !healthy(error)) {
            if (error.empty()) error = std::string(name) + ": deko3d memory block allocation failed";
            high_resolution_refused=scene_target.output_height==1080;
            return false;
        }
        out = memory;
        blocks.push_back(std::move(memory));
        gpu_bytes += bytes;
        gpu_peak_bytes = std::max(gpu_peak_bytes,gpu_bytes);
        if(!trace("allocation.after",error,name,bytes))return false;
        return true;
    }

    // Caller must drain submissions and discard recorded commands before
    // retiring an allocation. Used for upload scratch and overlay replacement.
    bool release_completed_block(dk::MemBlock& scratch,const char* name,std::string& error) {
        if(!scratch) {error="upload scratch was already released";return false;}
        for(auto it=blocks.begin();it!=blocks.end();++it) {
            if(static_cast<DkMemBlock>(*it)!=static_cast<DkMemBlock>(scratch))continue;
            const auto bytes=scratch.getSize();
            if(bytes>gpu_bytes) {error="upload scratch accounting underflow";return false;}
            scratch=nullptr;
            blocks.erase(it);
            gpu_bytes-=bytes;
            std::printf("GPU_UPLOAD_RETIRED resource=%s freed=%llu resident=%llu\n",name,
                (unsigned long long)bytes,(unsigned long long)gpu_bytes);
            return true;
        }
        error="upload scratch owner missing";return false;
    }

    bool arena(MemoryArena& target, std::uint64_t bytes, std::string& error,
               std::uint32_t slots = kArenaAllocationsPlaceholder) {
        ArenaConfig config;
        config.category = MemoryCategory::gpu;
        config.capacity = align_up(bytes ? bytes : 1, DK_MEMBLOCK_ALIGNMENT);
        config.max_alignment = kMaxArenaAlignment;
        config.max_allocations = slots;
        return target.create(config, error);
    }

    dk::ImageLayout texture_layout(const UploadResource& resource) {
        dk::ImageLayout layout;
        const auto format = resource.texture.format == TextureUploadFormat::dxt1 ? DkImageFormat_RGBA_BC1 :
                            resource.texture.format == TextureUploadFormat::dxt3 ? DkImageFormat_RGBA_BC2 :
                            DkImageFormat_RGBA8_Unorm;
        auto maker = dk::ImageLayoutMaker{device};
        maker.setFormat(format).setDimensions(resource.texture.width, resource.texture.height)
            .setMipLevels(resource.texture.mip_count);
        if (deko_texture_needs_one_gob(resource.texture))
            maker.setFlags(DkImageFlags_CustomTileSize).setTileSize(DkTileSize_OneGob);
        maker.initialize(layout);
        return layout;
    }

    void begin(std::size_t slot = 0) {
        // Presentation waits for this slot's fence before overwriting it.
        cmd.clear();
        cmd.addMemory(command_memory[slot], 0, command_bytes[slot]);
    }

    bool submit(std::string& error) {
        if (!healthy(error)) return false;
        dk::Fence fence;
        cmd.signalFence(fence, true);
        const auto list = cmd.finishList();
        if (!healthy(error)) return false;
        queue.submitCommands(list);
        queue.flush();
        if (!healthy(error)) return false;
        const auto result = fence.wait();
        if (result != DkResult_Success) {
            error = "deko3d fence wait failed: " + std::to_string(static_cast<unsigned>(result));
            return false;
        }
        ++fence_number;
        ledger.retire(fence_number);
        return healthy(error);
    }

    struct ShaderTail {
        dk::MemBlock block;
        unsigned next=0;
    };
    bool shader(const char* name, DkStage stage, dk::Shader& out, std::string& error,
                ShaderTail* tail=nullptr) {
        const std::string path = std::string("romfs:/shaders/") + name + ".dksh";
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        if (!stream) { error = path + ": failed to open offline shader"; return false; }
        const auto length = stream.tellg();
        if (length < 24 || length > 1024*1024) {
            error = path + ": invalid offline shader size"; return false;
        }
        std::vector<unsigned char> blob(static_cast<std::size_t>(length));
        stream.seekg(0);
        if (!stream.read(reinterpret_cast<char*>(blob.data()), length)) {
            error = path + ": failed to read offline shader"; return false;
        }
        std::uint32_t header[6];
        std::memcpy(header, blob.data(), sizeof header);
        if (header[0] != 0x48534B44 || header[1] != 24 || header[2] < 24 ||
            header[2] > blob.size() || header[3] == 0 ||
            std::uint64_t{header[2]} + header[3] != blob.size() || header[5] != 1 ||
            header[4] < 24 || header[4] >= header[2]) {
            error = path + ": invalid DKSH header"; return false;
        }
        dk::MemBlock code;
        // The SDK reserves the final 0x400 bytes of every code block. Page
        // alignment alone does not guarantee this tail for every shader size.
        unsigned offset=0;
        if (tail && tail->block) {
            // The optional viewport variant fits in the same aligned code page.
            // If either shader grows, retain the ordinary stage and tiled draw.
            code=tail->block;
            offset=tail->next;
            if (std::uint64_t(offset)+header[3]+DK_SHADER_CODE_UNUSABLE_SIZE>code.getSize()) return false;
        } else {
            if (!block(std::uint64_t{header[3]} + DK_SHADER_CODE_UNUSABLE_SIZE,
                       kDataFlags | DkMemBlockFlags_Code, name, code, error)) return false;
            std::memset(code.getCpuAddr(),0,code.getSize());
        }
        std::memcpy(static_cast<unsigned char*>(code.getCpuAddr())+offset,blob.data()+header[2],header[3]);
        dk::ShaderMaker{code,offset}.setControl(blob.data()).initialize(out);
        if (!healthy(error) || !out.isValid() || out.getStage() != stage) {
            if (error.empty()) error = path + ": invalid shader or wrong stage";
            return false;
        }
        if (tail) {
            tail->block=code;
            tail->next=static_cast<unsigned>(align_up(offset+header[3],DK_SHADER_CODE_ALIGNMENT));
        }
        return true;
    }

    bool dense_vehicle_smoke(const RecordedDraw& draw) const {
        // Vehicle alpha billboards start at quad zero. Sparks follow them in
        // the same vertex stream and must not contribute to the coverage.
        if(draw.first_index || draw.first_vertex || draw.index_count%6 || draw.index_count<24)return false;
        const auto& stream=commands->resource_table().resources[draw.vertex_resource];
        const auto count=draw.index_count/6;
        if(!stream.streamed_elements || 4ULL*count>*stream.streamed_elements || *stream.streamed_elements>stream.elements)return false;
        const auto* vertices=reinterpret_cast<const MeshVertex*>(stream.data);
        const auto& frame=commands->frame;
        float coverage=0;
        for(unsigned i=0;i<count;++i) {
            // Opposite corners of a camera-facing quad bound its screen rectangle.
            float x[2],y[2];
            bool projectable=true;
            for(unsigned c=0;c<2;++c) {
                const auto& v=vertices[4*i+2*c];
                const float dx=v.px-frame.eye[0],dy=v.py-frame.eye[1],dz=-v.pz-frame.eye[2];
                const auto dot=[&](const float* axis){return dx*axis[0]+dy*axis[1]+dz*axis[2];};
                const float z=dot(frame.forward);
                // A billboard behind or across the eye cannot be priced by
                // its two projected corners. It contributes no guaranteed area.
                // Other visible billboards in the same draw can still qualify.
                if(!(z>0) || !std::isfinite(z)){projectable=false;break;}
                x[c]=std::clamp(dot(frame.right)*frame.projection[0]/z,-1.F,1.F);
                y[c]=std::clamp(dot(frame.up)*frame.projection[1]/z,-1.F,1.F);
            }
            if(!projectable)continue;
            coverage+=std::abs((x[1]-x[0])*(y[1]-y[0]));
            if(coverage>=16.F)return true; // Four viewport areas in clip coordinates.
        }
        return false;
    }

    bool allocate_water_pass(std::string& error) {
        const auto edge=render_layout(DkImageFormat_R8_Unorm,water_width,water_height);
        const auto layer=compressed_target("compact water",DkImageFormat_RGBA8_Unorm,water_width,water_height);
        const auto depth=render_layout(DkImageFormat_ZF32,water_width,water_height);
        ShaderTail seed_code{},accumulation_code{};
        if (!shader("water_seed.frag",DkStage_Fragment,water_seed,error,&seed_code) ||
            !shader("water_resolve.frag",DkStage_Fragment,water_resolve,error) ||
            !shader("water_accumulate.frag",DkStage_Fragment,water_accumulate,error,&accumulation_code) ||
            !shader("fxaa.vert",DkStage_Vertex,water_fullscreen,error)) return false;
        // Pack the optional smoke stages into the unused tails of existing GPU pages.
        // If either stops fitting, smoke can still use the ordinary particle pass.
        std::string optional;
        smoke_layer_ready=scene_target.height==1080 && smoke_draw &&
            shader("smoke_depth.frag",DkStage_Fragment,smoke_depth,optional,&seed_code) &&
            shader("smoke_resolve.frag",DkStage_Fragment,smoke_resolve,optional,&accumulation_code);
        const auto image=[&](dk::Image& dst,const dk::ImageLayout& layout,const char* name) {
            dk::MemBlock memory;
            if (!block(layout.getSize(),kImageFlags,name,memory,error)) return false;
            dst.initialize(layout,memory,0);
            return healthy(error);
        };
        if (!image(water_edge_mask,edge,"water edge mask") || !image(water_color,layer,"water color") ||
            !image(water_depth,depth,"water depth") ||
            !block(8*kDrawDescriptorBytes,kDataFlags,"water descriptors",water_descriptors,error) ||
            !block(2*water_command_bytes,kDataFlags,"water commands",water_recording_memory,error)) return false;
        for (auto& recorder:water_recorders) {
            recorder=dk::CmdBufMaker{device}.create();
            if (!recorder) return false;
        }
        const dk::Image* images[]={&depths[0],&depths[1],&colors[0],&colors[1],&water_edge_mask,&water_color,&water_depth};
        auto* dst=static_cast<unsigned char*>(water_descriptors.getCpuAddr());
        for (unsigned i=0;i<std::size(images);++i) {
            dk::ImageDescriptor desc;
            desc.initialize(dk::ImageView{*images[i]});
            std::memcpy(dst+i*kDrawDescriptorBytes,&desc,sizeof desc);
        }
        dk::Sampler sampler;
        sampler.setFilter(DkFilter_Linear,DkFilter_Linear,DkMipFilter_None)
            .setWrapMode(DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge);
        dk::SamplerDescriptor desc;
        desc.initialize(sampler);
        std::memcpy(dst+std::size(images)*kDrawDescriptorBytes,&desc,sizeof desc);
        // Materialize both slots' control storage at open. These lists are never
        // submitted. The first live batch will rerecord into the fenced slot.
        for (unsigned slot=0;slot<water_recorders.size();++slot) {
            const auto base=uniforms.getGpuAddr()+slot*uniform_stride;
            const dk::ImageView color_view{colors[slot]},depth_view{depths[slot]};
            const auto& material=water_draw?*water_draw:*smoke_draw;
            if (!record_water_pass(material,slot,base,base+256,base+512,color_view,depth_view) ||
                diagnostics->water_allocation_failed) return false;
        }
        return healthy(error);
    }

    void prepare_optional_water_pass(const FrontendUiAtlas* pause) {
        // Only 1080p has a smoke pass. Native 720p uses this layer for dense spray alone.
        if ((!(scene_target.height==1080 && smoke_draw) && !(water_draw && spans_enabled)) ||
            split_screen || fxaa_enabled || msaa_enabled || scene_target.upscale ||
            !RaceParticleTiles::span_target(scene_target.width,scene_target.height)) return;
        water_width=scene_target.width/2;
        water_height=scene_target.height/2;
        const auto first=blocks.size(),resident=gpu_bytes;
        const bool refused=high_resolution_refused;
        std::string optional;
        diagnostics->allocating_water=true;
        try {
            water_ready=allocate_water_pass(optional) && !diagnostics->water_allocation_failed &&
                (!pause || replacement_overlay_fits(*pause));
        } catch (const std::bad_alloc&) {}
        diagnostics->allocating_water=false;
        water_accumulating=false;
        if (!water_ready) {
            // No list referencing these blocks has been submitted. Keep the mandatory
            // scene and the pause/results overlay viable even after a partial setup.
            for (auto& recorder:water_recorders) recorder=nullptr;
            while (blocks.size()>first) blocks.pop_back();
            gpu_bytes=resident;
            high_resolution_refused=refused;
        }
    }

    DkCmdList record_water_pass(const RecordedDraw& draw,unsigned slot,DkGpuAddr base,
                         DkGpuAddr instance,DkGpuAddr material,const dk::ImageView& main_color,
                         const dk::ImageView& main_depth) {
        // Both ranges are protected by the existing streamed-frame fences. The main
        // world command buffer needs only one call, independent of this pass's size.
        const bool smoke_layer=smoke_layer_ready && &draw==smoke_draw;
        auto& list=water_recorders[slot];
        list.clear();
        // The prewarmed recorder still produces one contiguous list. For a
        // clipped batch, place the whole pass in this frame's unused stream tail.
        if(compact_water_bytes && &draw==water_draw)
            list.addMemory(streamed_memory,compact_water_offset,compact_water_bytes);
        else list.addMemory(water_recording_memory,slot*water_command_bytes,water_command_bytes);
        dk::ImageView edge_mask{water_edge_mask},color{water_color},depth{water_depth};
        const auto barrier=[&] {
            list.barrier(DkBarrier_Fragments,DkInvalidateFlags_Image);
        };
        const auto viewport=[&](unsigned w,unsigned h) {
            list.setViewports(0,{{0,0,float(w),float(h),0,1}});
            list.setScissors(0,{{0,0,w,h}});
        };
        const auto water_sets=[&] {
            list.bindImageDescriptorSet(water_descriptors.getGpuAddr(),7);
            list.bindSamplerDescriptorSet(water_descriptors.getGpuAddr()+7*kDrawDescriptorBytes,1);
        };
        const auto world_sets=[&] {
            list.bindImageDescriptorSet(image_descriptors(slot),unsigned(handles.size()+unsigned(reflection_ready)+unsigned(frontend_cube_ready)));
            list.bindSamplerDescriptorSet(descriptors.getGpuAddr()+sampler_offset,(reflection_ready||frontend_cube_ready)?3:2);
            list.bindUniformBuffer(DkStage_Vertex,0,base,sizeof(DrawFrameUniform));
            list.bindUniformBuffer(DkStage_Fragment,0,base,sizeof(DrawFrameUniform));
        };
        const auto fullscreen=[&](dk::Shader& fragment,bool seed) {
            dk::RasterizerState raster;
            raster.setCullMode(DkFace_None);
            list.bindRasterizerState(raster);
            dk::DepthStencilState z;
            z.setDepthTestEnable(seed).setDepthWriteEnable(seed).setDepthCompareOp(DkCompareOp_Always);
            list.bindDepthStencilState(z);
            dk::ColorState cs;
            cs.setBlendEnable(0,!seed).setBlendEnable(1,false).setAlphaCompareOp(DkCompareOp_Always);
            list.bindColorState(cs);
            dk::ColorWriteState write;
            write.setMask(0,seed ? 0 : DkColorMask_RGB);
            if (seed) write.setMask(1,smoke_layer ? 0 : DkColorMask_R);
            list.bindColorWriteState(write);
            if (!seed) {
                dk::BlendState blend;
                blend.setFactors(DkBlendFactor_One,DkBlendFactor_InvSrcAlpha,DkBlendFactor_One,DkBlendFactor_Zero);
                list.bindBlendStates(0,blend);
            }
            list.bindShaders(DkStageFlag_GraphicsMask,{&water_fullscreen,&fragment});
            list.bindVtxAttribState(std::array<DkVtxAttribState,0>{});
            list.draw(DkPrimitive_Triangles,3,1,0,0);
        };

        // Accumulate both effects on transparent black. The spray mask only
        // marks depth edges where the full-size resolve must choose one tap.
        barrier();
        if(smoke_layer)list.bindRenderTargets(&color,&depth);
        else list.bindRenderTargets({&color,&edge_mask},&depth);
        // Both effects reuse the same fenced targets. Limit smoke to the active subrectangle.
        viewport(smoke_layer?960:water_width,smoke_layer?360:water_height);
        list.clearColor(0,DkColorMask_RGBA,0,0,0,0);
        water_sets();
        list.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(slot,0));
        fullscreen(smoke_layer?smoke_depth:water_seed,true);
        list.bindRenderTargets(&color,&depth);
        world_sets();
        water_accumulating=true;
        emit_draw(list,draw,instance,material,nullptr);
        water_accumulating=false;

        barrier();
        list.bindRenderTargets(&main_color,nullptr);
        viewport(scene_target.width,scene_target.height);
        water_sets();
        list.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(5,0));
        list.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(slot,0));
        list.bindTextures(DkStage_Fragment,2,dkMakeTextureHandle(smoke_layer?6:4,0));
        fullscreen(smoke_layer?smoke_resolve:water_resolve,false);
        world_sets();
        const bool environment=reflection_ready || frontend_cube_ready;
        if (environment) list.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(
            unsigned(handles.size()+unsigned(reflection_ready&&frontend_cube_ready)),2));
        else if (first_texture!=kNoHandle) list.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(unsigned(first_texture),1));
        if (first_texture!=kNoHandle) list.bindTextures(DkStage_Fragment,2,dkMakeTextureHandle(
            unsigned(commands->headlight_texture==kNoHandle?first_texture:commands->headlight_texture),environment?2:1));
        list.bindRenderTargets(&main_color,&main_depth);
        return list.finishList();
    }

    // Keep the source unchanged until the final target has passed the
    // allocation and overlay checks. A 1080p retry must resample only once.
    bool restore_paused_history(std::string& error) {
        if(!previous_streak)return true;
        if(!streaks_enabled) {error="paused light history target missing";return false;}
        begin();
        cmd.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
        cmd.blitImage(dk::ImageView{previous_color},{0,0,0,previous_target.width,previous_target.height,1},
                      dk::ImageView{streak_color},{0,0,0,scene_target.width,scene_target.height,1},
                      DkBlitFlag_FilterLinear);
        cmd.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache|DkInvalidateFlags_Image);
        if(!submit(error))return false;
        cmd.clear();
        if(!release_completed_block(previous_streak,"paused light history",error))return false;
        streaks_initialized=true;
        light_history.frozen=true;
        return true;
    }

    bool replacement_overlay_fits(const FrontendUiAtlas& atlas) {
        dk::ImageLayout layout;
        dk::ImageLayoutMaker{device}.setFormat(DkImageFormat_RGBA8_Unorm)
            .setDimensions(atlas.width,atlas.height).initialize(layout);
        const auto stride=align_up(deko_overlay_stripe(atlas.width,atlas.height,0).bytes,DK_MEMBLOCK_ALIGNMENT);
        const auto geometry=align_up(sizeof(TrackVertex)*kFrontendUiMaxQuads*8,DK_MEMBLOCK_ALIGNMENT)+
            align_up(kFrontendUiMaxQuads*6*sizeof(std::uint16_t),DK_MEMBLOCK_ALIGNMENT);
        const auto incoming=align_up(layout.getSize(),DK_MEMBLOCK_ALIGNMENT)+stride+geometry+2*DK_MEMBLOCK_ALIGNMENT;
        // Any carried pause history is retired before the overlay upload.
        const auto retired=deko_allocated_block_size(previous_streak)+deko_allocated_block_size(hud_image_memory)+
            deko_allocated_block_size(hud_vertices)+
            deko_allocated_block_size(hud_indices)+deko_allocated_block_size(hud_uniforms)+deko_allocated_block_size(hud_descriptors);
        if(gpu_bytes-retired+incoming<=gpu_limit())return true;
        std::printf("GPU_OVERLAY_BUDGET required=%llu limit=%llu\n",
                    (unsigned long long)(gpu_bytes-retired+incoming),(unsigned long long)gpu_limit());
        return false;
    }

    std::size_t overlay_capacity=0;
    bool init_overlay(const std::vector<unsigned char>& pixels,std::uint32_t width,std::uint32_t height,
                      std::size_t capacity,std::string& error) {
        if(!width || !height || width>4096 || height>4096 || !capacity || capacity>kFrontendUiMaxQuads) {
            error="overlay atlas dimensions or capacity invalid";return false;
        }
        const std::uint32_t texel_bytes=width*height*4;
        const auto upload=deko_overlay_stripe(width,height,0);
        const std::uint32_t vertex_slot_bytes=sizeof(TrackVertex)*capacity*4;
        if (pixels.size() != texel_bytes) {
            error = "HUD atlas has the wrong size"; return false;
        }
        dk::ImageLayout layout;
        dk::ImageLayoutMaker{device}.setFormat(DkImageFormat_RGBA8_Unorm)
            .setDimensions(width,height).initialize(layout);
        if (!block(layout.getSize(),kImageFlags,"HUD image",hud_image_memory,error) ||
            !block(upload.bytes,kDataFlags,"HUD staging",hud_staging,error) ||
            !block(vertex_slot_bytes*2,kDataFlags,"HUD vertices",hud_vertices,error) ||
            !block(capacity*6*sizeof(std::uint16_t),kDataFlags,
                   "HUD indices",hud_indices,error) ||
            !block(3*256,kDataFlags,"HUD uniforms",hud_uniforms,error) ||
            !block(3*kDrawDescriptorBytes,kDataFlags,"HUD descriptors",hud_descriptors,error))
            return false;
        hud_image.initialize(layout,hud_image_memory,0);

        auto* indices=static_cast<std::uint16_t*>(hud_indices.getCpuAddr());
        for (std::uint16_t i=0;i<capacity;++i) {
            const std::uint16_t b=i*4;
            const std::uint16_t six[6]={b,static_cast<std::uint16_t>(b+1),
                static_cast<std::uint16_t>(b+2),b,
                static_cast<std::uint16_t>(b+2),static_cast<std::uint16_t>(b+3)};
            std::memcpy(indices+i*6,six,sizeof six);
        }
        DrawFrameUniform frame;
        frame.right[0]=1; frame.up[1]=-1; frame.forward[2]=1;
        frame.projection[0]=2.0F/source_width();
        frame.projection[1]=2.0F/source_height();
        frame.projection[2]=0.1F; frame.projection[3]=10;
        frame.options[1]=1;
        frame.options[2]=1024; // Unit-W HUD with separate projective route UVs.
        const DrawInstanceUniform instance;
        const DrawMaterialUniform material;
        auto* data=static_cast<unsigned char*>(hud_uniforms.getCpuAddr());
        std::memcpy(data,&frame,sizeof frame);
        std::memcpy(data+256,&instance,sizeof instance);
        std::memcpy(data+512,&material,sizeof material);
        dk::ImageView view{hud_image};
        dk::ImageDescriptor image_descriptor;
        image_descriptor.initialize(view);
        std::memcpy(hud_descriptors.getCpuAddr(),&image_descriptor,
                    sizeof image_descriptor);
        dk::Sampler sampler;
        sampler.setFilter(DkFilter_Nearest,DkFilter_Nearest)
            .setWrapMode(DkWrapMode_Repeat,DkWrapMode_Repeat,DkWrapMode_Repeat);
        dk::SamplerDescriptor sampler_descriptor;
        sampler_descriptor.initialize(sampler);
        std::memcpy(static_cast<unsigned char*>(hud_descriptors.getCpuAddr())+
                    kDrawDescriptorBytes,&sampler_descriptor,sizeof sampler_descriptor);
        sampler.setFilter(DkFilter_Linear,DkFilter_Linear);
        sampler_descriptor.initialize(sampler);
        std::memcpy(static_cast<unsigned char*>(hud_descriptors.getCpuAddr())+
                    2*kDrawDescriptorBytes,&sampler_descriptor,sizeof sampler_descriptor);
        // Each submit waits before the same staging memory is rewritten.
        // The destination remains one complete atlas, including odd tail rows.
        for(std::uint32_t y=0;y<height;) {
            const auto stripe=deko_overlay_stripe(width,height,y);
            std::memcpy(hud_staging.getCpuAddr(),pixels.data()+std::size_t(y)*stripe.row_pitch,stripe.bytes);
            begin();
            cmd.copyBufferToImage({hud_staging.getGpuAddr(),stripe.row_pitch,stripe.bytes},
                                  view,{0,y,0,width,stripe.rows,1});
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_Descriptors);
            if(!submit(error))return false;
            cmd.clear();y+=stripe.rows;
        }
        if(!release_completed_block(hud_staging,"HUD staging",error))return false;
        overlay_capacity=capacity;hud_enabled=true;
        return true;
    }

    bool init_hud(const RaceHudAtlas& atlas,std::string& error) {
        const auto height=atlas.rgba.size()/(4*kRaceHudAtlasWidth);
        const auto capacity=split_screen&&height>atlas.height?2*kRaceHudMaxQuads:kRaceHudMaxQuads;
        return init_overlay(atlas.rgba,kRaceHudAtlasWidth,height,capacity,error);
    }
    float source_width() const { return static_cast<float>(commands->width); }
    float source_height() const { return static_cast<float>(commands->height); }

    bool open(const RecordedCommands& source, std::string& error, bool presentation,
              std::size_t capacity, bool profile_frame, bool reorder_opaque, bool early_sky,
              std::uint32_t scene_height, const RaceHudAtlas* hud_atlas,bool reuse_frontend=false) {
        if (commands) { error = "deko3d renderer open is one-shot"; return false; }
        if (!plan_deko_scene_target(source.width, source.height, presentation, scene_height, scene_target)) {
            error = "invalid scene resolution: scaling requires 1280x720 direct presentation"; return false;
        }
#if defined(NFSU_RACE_FXAA)
        fxaa_enabled=presentation && source.race_environment && !split_screen;
#endif
#if defined(NFSU_RACE_MSAA2) || defined(NFSU_RACE_MSAA8)
        msaa_enabled=presentation && source.race_environment && !split_screen;
#endif
        if(fxaa_enabled && msaa_enabled) { error="select one race AA mode";return false; }
        DrawExecutionPlan plan;
        if (!plan_draw_execution(source, plan, error)) return false;
        draw_capacity = capacity ? capacity : source.draw_count();
        if (draw_capacity < source.draw_count() || draw_capacity > (source.package_identity() ? kDekoPreparedDrawCapacity : 4096)) {
            error = "invalid reserved draw capacity"; return false;
        }
        package = source.package_identity();
        opaque_first = reorder_opaque;
        sky_with_opaque = early_sky;
        if (package) {
            package_width = source.width; package_height = source.height;
            std::memcpy(package_clear.data(), source.clear_color, 4);
            static_instances = source.static_track_instance_count();
            movable_slots.assign(static_instances,kNoHandle);
            for(std::size_t i=0;i<static_instances;++i)if(source.movable_track_instance(i)) {
                movable_slots[i]=movable_uploaded.size();movable_uploaded.push_back(0);
            }
            if (source.static_track_draw_count() > source.draw_count()) {
                error = "prepared track count exceeds selected commands"; return false;
            }
            dynamic_capacity = source.draw_count() - source.static_track_draw_count();
            if (!deko_static_package_fits(static_instances,source.static_track_definition_count(),
                                          dynamic_capacity,draw_capacity)) {
                error = "prepared static package exceeds capacity: instances="+std::to_string(static_instances)+
                    " definitions="+std::to_string(source.static_track_definition_count())+
                    " dynamic="+std::to_string(dynamic_capacity)+" reserved="+std::to_string(draw_capacity); return false;
            }
            const auto count = source.static_track_definition_count();
            if (!prepare_static_group_slots(source,static_group_slots,error)) return false;
            static_definitions.reserve(count);
            for (std::size_t i = 0; i < count; ++i)
                static_definitions.push_back(&source.static_track_definition(i));
            for (std::size_t i = source.static_track_draw_count(); i < source.draw_count(); ++i)
                dynamic_definitions.push_back(&source.draw_view(i).definition);
            dynamic_submission_order.reserve(dynamic_capacity);
            for (std::size_t i = 0; i < dynamic_capacity; ++i)
                dynamic_submission_order.push_back(i);
            const auto& resources = source.resource_table().resources;
            // Draw other actors before native glass layers/window decals,
            // then retain source-order non-depth-writing additive effects.
            // Keep the original slots for texture aliases and uniform offsets.
            std::stable_partition(dynamic_submission_order.begin(),dynamic_submission_order.end(),
                [&](std::size_t index) {
                    const auto& draw = *dynamic_definitions[index];
                    const bool intact_window=draw.texture_resource<resources.size() &&
                        std::find(kIntactCrashWindowHashes.begin(),kIntactCrashWindowHashes.end(),
                            resources[draw.texture_resource].texture_hash)!=kIntactCrashWindowHashes.end();
                    const auto& p=draw.pipeline;
                    const bool additive_effect=!p.depth_write && p.blend_op==sm::BlendOp::add &&
                        p.blend_dst==sm::BlendFactor::one;
                    return deko_actor_before_glass(p.blend,intact_window || draw.window_slot>=0,draw.vehicle_window_layer,additive_effect);
                });
        } else dynamic_capacity = draw_capacity;
        // Prepared static draws are child lists, not repeated root commands.
        // Reserve root storage for the dynamic tail and child calls only.
        const auto root_draw_capacity = package ? dynamic_capacity +
            deko_track_list_calls(static_cast<std::uint32_t>(draw_capacity)) : draw_capacity;
        reflection_limit=(source.frame.options[2]&8U)?source.reflection_draw_count():reflection_capacity;
        plan.uniform_bytes = static_cast<std::uint32_t>((1 + 2 * dynamic_capacity) * 256);
        const auto root_commands=root_draw_capacity+
            (source.race_environment?kRaceCubeDrawLimit:6*source.frontend_cube_draws.size())+
            ((source.frame.options[2]&10U)?reflection_limit:0);
        plan.command_bytes = static_cast<std::uint32_t>(deko_command_memory(
            root_commands,source.resource_table().resources.size()));
        uniform_stride = plan.uniform_bytes;
        profile_enabled = profile_frame && presentation;
        const auto uniform_bytes = std::uint64_t{uniform_stride} * (presentation ? 2 : 1);
        uploaded = source.resource_table();
        commands = &source;
        if(!reuse_frontend) {
        if(!device)device = dk::DeviceMaker{}.setUserData(diagnostics.get()).setCbDebug(debug)
            .setFlags(DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft).create();
        if (!device || !healthy(error)) {
            if (error.empty()) error = "deko3d device creation failed";
            return false;
        }
        queue = dk::QueueMaker{device}.setFlags(DkQueueFlags_Graphics).create();
        if (!queue || !healthy(error)) {
            if (error.empty()) error = "deko3d graphics queue creation failed";
            return false;
        }
        }
        const ImageLayoutQuery layout_query = [this](const UploadResource& r, std::uint64_t& bytes,
                                                    std::uint64_t& alignment, std::string& e) {
            const auto layout = texture_layout(r);
            bytes = layout.getSize(); alignment = layout.getAlignment();
            std::uint64_t bound = 0, bound_alignment = 0;
            if (!deko_texture_image_bound(r, bound, bound_alignment, e)) return false;
            if (bytes > bound || alignment > bound_alignment) {
                e = r.name + ": deko3d layout exceeds the desktop image bound";
                return false;
            }
            return healthy(e) && bytes && alignment;
        };
        SceneMemoryRequirement need;
        if (!upload_table_requirement(source.resource_table(), layout_query, need, error)) return false;
        if(source.race_environment) {
            auto top_table=source.resource_table();
            std::uint64_t top_staging=top_table.resources.size()*32;
            std::size_t chains=0,levels=0;
            for(auto& resource:top_table.resources)if(resource.kind==UploadResourceKind::texture) {
                levels+=resource.texture.mip_count;
                // Validate the intact owner before narrowing this layout-only view.
                TextureCopyPlan copy;if(!plan_texture_copy(resource,copy,error))return false;
                if(resource.texture.mip_count>1) {
                    ++chains;TextureUploadShape top;std::uint64_t offset=0;
                    if(!texture_upload_mip(resource.texture,0,top,offset,error))return false;
                    resource.texture=top;resource.bytes=top.bytes;resource.elements=top.bytes/top.texel_bytes;
                }
                top_staging+=resource.bytes+(copy.padded?copy.staging_bytes+31:0);
            }
            if(chains) {
                SceneMemoryRequirement top_need;
                if(!upload_table_requirement(top_table,layout_query,top_need,error))return false;
                const auto actual=align_up(need.image_extent,DK_MEMBLOCK_ALIGNMENT)+align_up(plan.staging_bytes,DK_MEMBLOCK_ALIGNMENT);
                const auto baseline=align_up(top_need.image_extent,DK_MEMBLOCK_ALIGNMENT)+align_up(top_staging,DK_MEMBLOCK_ALIGNMENT);
                // Increase only by real image/staging costs of authored mips.
                mip_budget_extra=actual>baseline?actual-baseline:0;
                std::printf("WORLD MIPS chains=%zu levels=%zu extra_GPU_bytes=%llu staging_slots=%u\n",
                    chains,levels,(unsigned long long)mip_budget_extra,plan.staging_allocations);
            }
        }
        const auto resource_count=source.resource_table().resources.size();
        if(resource_count>kDrawResourceCapacity){error="upload resource namespace exceeds backing limit";return false;}
        const auto ledger_capacity=static_cast<std::uint32_t>(std::max<std::size_t>(8192,resource_count));
        if (!block(need.buffer_extent, kDataFlags, "mesh buffers", buffers, error) ||
            !block(need.image_extent, kImageFlags, "texture images", images, error) ||
            !block(plan.staging_bytes,
                   kDataFlags, "texture staging", staging, error) ||
            !block(uniform_bytes, kDataFlags, "draw uniforms", uniforms, error) ||
            !block(plan.descriptor_bytes + (((source.frame.options[2] & 10U) ? 32U : 0U)+((source.race_environment || !source.frontend_cube_draws.empty())?32U:0U)+(((source.frame.options[2] & 10U) || (source.race_environment || !source.frontend_cube_draws.empty()))?32U:0U)), kDataFlags, "texture descriptors", descriptors, error)) return false;
        if (package && !block((static_instances + static_definitions.size()) * 256ULL,
                kDataFlags, "prepared track uniforms", static_uniforms, error)) return false;
        if (!arena(buffer_arena, need.buffer_extent, error,
                   plan.buffer_allocations) ||
            !arena(image_arena, need.image_extent, error) ||
            !arena(staging_arena, plan.staging_bytes, error, std::max(1U,plan.staging_allocations)) ||
            !arena(uniform_arena, uniform_bytes, error) ||
            !ledger.create({&buffer_arena, &image_arena, &staging_arena}, layout_query, ledger_capacity, error) ||
            !ledger.upload_table(source.resource_table(), 1, handles, error)) return false;
        command_bytes[0] = plan.command_bytes;
        command_bytes[1] = static_cast<std::uint32_t>(deko_command_memory(root_commands));
        if (!block(command_bytes[0], kDataFlags, "command memory", command_memory[0], error) ||
            (presentation && !block(command_bytes[1], kDataFlags, "second frame command memory",
                                    command_memory[1], error))) return false;
        if (profile_enabled && !block(2*query_stride,
            DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached,
            "GPU timestamp reports", query_memory, error))
            return false;
        cmd = dk::CmdBufMaker{device}.create();
        if (!cmd || !healthy(error)) {
            if (error.empty()) error = "deko3d command buffer creation failed";
            return false;
        }
        streamed_resources.clear();streamed_offsets.assign(handles.size(),UINT64_MAX);streamed_stride=0;
        for(std::size_t i=0;i<uploaded.resources.size();++i)if(uploaded.resources[i].streamed_vertices) {
            const auto& r=uploaded.resources[i];
            if(r.kind!=UploadResourceKind::vertex_buffer || r.bytes>2*1024*1024 ||
                streamed_stride+r.bytes>2*1024*1024){error="streamed vertices exceed bounded buffer";return false;}
            streamed_offsets[i]=streamed_stride;streamed_resources.emplace_back(i,streamed_stride);
            streamed_stride=(streamed_stride+r.bytes+255)&~UINT64_C(255);
        }
        if(streamed_stride&&!block(streamed_stride*2,kDataFlags,"streamed vertices",streamed_memory,error))return false;
        flat_color_watch.assign(handles.size(),0);flat_color_valid.assign(handles.size(),0);
        flat_particle_material_count=0;
        for(const auto* definition:dynamic_definitions) {
            const auto& draw=*definition;
            if(!race_particle_zero_alpha_shader(draw) || draw.vertex_resource>=uploaded.resources.size() ||
               draw.index_resource>=uploaded.resources.size() || draw.first_vertex%4 || draw.first_index%3 ||
               draw.program->buffers[0].stride!=sizeof(MeshVertex))continue;
            const auto& vertices=uploaded.resources[draw.vertex_resource];
            const auto& indices=uploaded.resources[draw.index_resource];
            if(!vertices.streamed_vertices || vertices.element_bytes!=sizeof(MeshVertex) ||
               indices.kind!=UploadResourceKind::index_buffer || indices.element_bytes!=2 ||
               !race_particle_flat_indices(indices.data,static_cast<std::size_t>(indices.bytes)))continue;
            if(flat_particle_material_count==flat_particle_materials.size())break;
            flat_particle_materials[flat_particle_material_count++]={definition,false};
            flat_color_watch[draw.vertex_resource]=1;
        }
        if(presentation && source.race_environment && !split_screen) {
            for(std::size_t i=0;i<flat_particle_material_count;++i) {
                const auto* draw=flat_particle_materials[i].definition;
                if(race_vehicle_smoke_draw(*draw)) {smoke_draw=draw;break;}
            }
            for(const auto* draw:dynamic_definitions) {
                if(draw->name.find("particle/water/")==std::string::npos || !race_particle_zero_alpha_shader(*draw))
                    continue;
                const auto& vb=uploaded.resources[draw->vertex_resource];
                if(!vb.streamed_vertices || !vb.streamed_elements || vb.element_bytes!=sizeof(MeshVertex))
                    continue;
                try {
                    auto tiles=std::make_unique<RaceParticleTiles>();
                    if(!tiles->initialize(uploaded.resources[draw->texture_resource],
                                          uploaded.resources[draw->index_resource],vb.elements))break;
                    for(auto& part:water_commands)part=dk::CmdBufMaker{device}.create();
                    if(water_commands[0]&&water_commands[1]) {
                        water_tiles=std::move(tiles);water_draw=draw;
                    }
                } catch(const std::bad_alloc&) {}
                break;
            }
        }
        textures.resize(handles.size()); records.resize(handles.size());
        begin();
        for (std::size_t i = 0; i < handles.size(); ++i) {
            const auto& r = source.resource_table().resources[i];
            if (!ledger.find(handles[i], records[i])) { error = r.name + ": lost upload handle"; return false; }
            const auto& placement = records[i];
            if (r.kind != UploadResourceKind::texture) {
                std::memcpy(static_cast<unsigned char*>(buffers.getCpuAddr()) + placement.placement.offset,
                            r.data, static_cast<std::size_t>(r.bytes));
                continue;
            }
            if(first_texture==kNoHandle)first_texture=i;
            textures[i].initialize(texture_layout(r), images, static_cast<std::uint32_t>(placement.placement.offset));
            for(std::uint32_t level=0;level<r.texture.mip_count;++level) {
                TextureCopyPlan copy;
                if (!plan_texture_copy(r, copy, error,level)) return false;
                auto offset=placement.staging.offset+copy.source_offset;
                if (copy.padded) {
                    ArenaAllocation padded;
                    const auto refusal = staging_arena.allocate(copy.staging_bytes, 32, padded);
                    if (refusal != ArenaRefusal::none) {
                        error = r.name + ": padded mip staging: " + arena_refusal_name(refusal); return false;
                    }
                    padded_staging.push_back(padded); offset = padded.offset;
                }
                if (!placement.staged || offset % kTextureStagingAlignment || offset > plan.staging_bytes ||
                    copy.staging_bytes > plan.staging_bytes - offset ||
                    (!copy.padded && (copy.source_offset > placement.staging.size ||
                        copy.staging_bytes > placement.staging.size - copy.source_offset))) {
                    error = r.name + ": mip staging range exceeds allocation";
                    return false;
                }
                auto* dst = static_cast<unsigned char*>(staging.getCpuAddr()) + offset;
                if (!copy_texture_packet(r, level, dst, copy.staging_bytes, copy, error)) return false;
                dk::ImageView level_view{textures[i]};level_view.setMipLevels(level,1);
                cmd.copyBufferToImage({staging.getGpuAddr()+offset,copy.row_pitch_bytes,copy.layer_stride_bytes},
                    level_view,{0,0,0,copy.width,copy.height,1});
            }
            dk::ImageView view{textures[i]};
            dk::ImageDescriptor descriptor;
            descriptor.initialize(view);
            std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr()) + i*sizeof descriptor,
                        &descriptor, sizeof descriptor);
        }
        // Legacy nearest stays available. Authored world mip chains use linear min/mag/mip.
        dk::Sampler sampler;
        sampler.setFilter(DkFilter_Nearest, DkFilter_Nearest)
            .setWrapMode(DkWrapMode_Repeat, DkWrapMode_Repeat, DkWrapMode_Repeat);
        dk::SamplerDescriptor sampler_descriptor;
        sampler_descriptor.initialize(sampler);
        sampler_offset = plan.sampler_offset+((source.frame.options[2]&10U)?32U:0U)+((source.race_environment || !source.frontend_cube_draws.empty())?32U:0U);
        std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr()) + sampler_offset,
                    &sampler_descriptor, sizeof sampler_descriptor);
        sampler.setFilter(DkFilter_Linear, DkFilter_Linear);
        if(source.race_environment) {
            sampler.setFilter(DkFilter_Linear,DkFilter_Linear,DkMipFilter_Linear)
                .setMaxAnisotropy(4.0f);
            std::puts("WORLD FILTER min=linear mag=linear mip=linear anisotropy=4");
        }
        sampler_descriptor.initialize(sampler);
        std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr()) +
                        sampler_offset + kDrawDescriptorBytes,
                    &sampler_descriptor, sizeof sampler_descriptor);
        if ((source.frame.options[2] & 10U) != 0 || (source.race_environment || !source.frontend_cube_draws.empty())) {
        // Original worldheadlight sampler: linear min/mag/mip and clamp.
        // One-level reflection targets still use level0.
        sampler.setFilter(DkFilter_Linear, DkFilter_Linear, DkMipFilter_Linear)
            .setMaxAnisotropy(1.0f)
            .setWrapMode(DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge);
        sampler_descriptor.initialize(sampler);
        std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr()) +
                        sampler_offset + 2*kDrawDescriptorBytes,
                    &sampler_descriptor, sizeof sampler_descriptor);
        }
        cmd.barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        if (!submit(error)) return false;
        for (const auto& a : padded_staging) {
            if (staging_arena.release(a.handle) != ArenaRefusal::none) {
                error = "padded texture staging release failed"; return false;
            }
        }
        padded_staging.clear();
        if(ledger.stats().staged) {error="texture upload fence left staging live";return false;}
        cmd.clear();
        if(!release_completed_block(staging,"texture staging",error))return false;
        // Upload copies are complete and cmd was cleared above. Their command
        // reserve is never needed by presentation; keep only the frame span.
        if(command_bytes[0]!=command_bytes[1]) {
            if(!release_completed_block(command_memory[0],"upload command memory",error))return false;
            command_bytes[0]=command_bytes[1];
            if(!block(command_bytes[0],kDataFlags,"frame command memory",command_memory[0],error))return false;
        }
        if (uniform_arena.allocate(uniform_bytes, 256, uniform_allocation) != ArenaRefusal::none) {
            error = "draw uniform reservation failed"; return false;
        }
        uniform_live = true;
        if ((source.frame.options[2] & 10U) != 0) {
        if (!block(2*(1+2*reflection_limit)*256, kDataFlags, "reflection uniforms", reflection_uniforms, error)) return false;
        reflection_width = (source.frame.options[2]&8U)?320U:std::min(160U,source.width);
        reflection_height = (source.frame.options[2]&8U)?240U:std::max(1U,reflection_width*source.height/source.width);
        const auto reflected_color_layout=compressed_target("reflection color",DkImageFormat_RGBA8_Unorm,reflection_width,reflection_height);
        const auto reflected_depth_layout=compressed_target("reflection depth",DkImageFormat_ZF32,reflection_width,reflection_height);
        if (!block(reflected_color_layout.getSize(), kImageFlags, "reflection color", reflected_color_memory, error) ||
            !block(reflected_depth_layout.getSize(), kImageFlags, "reflection depth", reflected_depth_memory, error)) return false;
        reflection_color.initialize(reflected_color_layout, reflected_color_memory, 0);
        reflection_depth.initialize(reflected_depth_layout, reflected_depth_memory, 0);
        dk::ImageView reflected_view{reflection_color};
        dk::ImageDescriptor reflected_descriptor;
        reflected_descriptor.initialize(reflected_view);
        std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr()) + plan.sampler_offset+((source.race_environment || !source.frontend_cube_draws.empty())?32U:0U),
                    &reflected_descriptor, sizeof reflected_descriptor);
        reflection_ready = true;
        }
        if((source.race_environment || !source.frontend_cube_draws.empty())) {
            if((source.frame.options[2]&2U)!=0 && !source.race_environment){error="frontend cube and race reflection targets cannot share a frame";return false;}
            frontend_cube_capacity=source.race_environment ? kRaceCubeDrawLimit : source.frontend_cube_draws.size();
            if(!block(2*(6+2*frontend_cube_capacity)*256,kDataFlags,"frontend cube uniforms",frontend_cube_uniforms,error))return false;
            const auto color_layout=compressed_target("cube color",DkImageFormat_RGBA8_Unorm,384,256);
            const auto z_layout=compressed_target("cube depth",DkImageFormat_ZF32,384,256);
            if(!block(color_layout.getSize(),kImageFlags,"frontend cube faces",cube_color_memory,error) ||
               !block(z_layout.getSize(),kImageFlags,"frontend cube depth",cube_depth_memory,error))return false;
            frontend_cube_color[0].initialize(color_layout,cube_color_memory,0);
            if(split_screen) {
                // The five unchanged faces belong to this camera. Depth is
                // scratch and gets cleared independently for every capture.
                if(!block(color_layout.getSize(),kImageFlags,"P2 cube faces",second_cube_memory,error))return false;
                frontend_cube_color[1].initialize(color_layout,second_cube_memory,0);
            }
            frontend_cube_depth.initialize(z_layout,cube_depth_memory,0);
            dk::ImageDescriptor descriptor;descriptor.initialize(dk::ImageView{frontend_cube_color[0]});
            std::memcpy(static_cast<unsigned char*>(descriptors.getCpuAddr())+plan.sampler_offset,&descriptor,sizeof descriptor);
            frontend_cube_ready=true;
        }
#if defined(NFSU_FRONTEND_PREFLIGHT)
        if(!reuse_frontend && frontend_cube_ready && (!shader("frontend_probe.vert",DkStage_Vertex,probe_vertex,error) ||
            !shader("frontend_probe.frag",DkStage_Fragment,probe_constant,error) ||
            !shader("frontend_probe_textured.frag",DkStage_Fragment,probe_textured,error)))return false;
#endif
        if (!block(2*RecordedCommands::race_light_slots*256,kDataFlags,"frontend light uniforms",frontend_light_uniforms,error))return false;
        if (!block(2*256,kDataFlags,"headlight uniforms",headlight_uniforms,error))return false;
        if(!movable_uploaded.empty() && !block(2*movable_uploaded.size()*256,kDataFlags,"moving prop uniforms",movable_uniforms,error))return false;
        if(!write_uniforms(source, 0,error))return false;
        if(!reuse_frontend) {
        if (!shader("frontend_car.vert",DkStage_Vertex,frontend_car_vertex,error) ||
            !shader("frontend_car.frag",DkStage_Fragment,frontend_car_fragment,error))return false;
        ShaderTail flat_vertex_tail{};
        if (!shader("car_shaded.vert", DkStage_Vertex, car_vertex, error) ||
            !shader("car_shaded.frag", DkStage_Fragment, car_fragment, error) ||
            !shader("sky.vert", DkStage_Vertex, sky_vertex, error) ||
            !shader("sky.frag", DkStage_Fragment, sky_fragment, error) ||
            !shader("placed.vert", DkStage_Vertex, vertex, error) ||
            !shader("placed_headlight.vert", DkStage_Vertex, headlight_vertex, error) ||
            !shader("car_shadow.vert", DkStage_Vertex, shadow_vertex, error) ||
            !shader("car_shadow.frag", DkStage_Fragment, shadow_fragment, error) ||
            !shader("textured.frag", DkStage_Fragment, textured, error) ||
            !shader("textured_opaque.frag", DkStage_Fragment, textured_opaque, error) ||
            !shader("race_particle.frag", DkStage_Fragment, race_particle, error) ||
            !shader("race_particle_flat.vert", DkStage_Vertex, race_particle_flat_vertex, error,&flat_vertex_tail) ||
            !shader("race_particle_flat.frag", DkStage_Fragment, race_particle_flat_fragment, error) ||
            !shader("frontend_ui.vert", DkStage_Vertex, frontend_vertex, error) ||
            !shader("frontend_ui.frag", DkStage_Fragment, frontend_fragment, error) ||
            !shader("fallback.frag", DkStage_Fragment, fallback, error)) return false;
#if defined(NFSU_RACE_WORLD_SHADER)
        if (water_tiles && presentation && !msaa_enabled && !fxaa_enabled && !split_screen &&
            !scene_target.upscale && RaceParticleTiles::span_target(scene_target.width,scene_target.height)) {
            spans_enabled=nfsu::try_load_water_span_shader([&](std::string& optional_error) {
                return shader("water_spans.vert",DkStage_Vertex,span_vertex,optional_error,&flat_vertex_tail);
            });
            if (!healthy(error)) return false;
            if (spans_enabled) measure_span_commands();
        }
        if (package && !static_definitions.empty()) {
            ShaderTail world_tail{};
            if (!shader("race_world.frag", DkStage_Fragment, race_world, error, &world_tail)) return false;
            // Only consume already allocated code space. Preserve the world path otherwise.
            if (presentation && source.race_environment && !split_screen && !scene_target.upscale &&
                scene_target.width==1920 && scene_target.height==1080 && world_tail.block) {
                std::string note;
                foliage_ready=shader("leaf_kill.frag",DkStage_Fragment,foliage,note,&world_tail);
                if (!healthy(error)) return false;
            }
            if(source.race_environment) {
                if (!shader("race_body.frag",DkStage_Fragment,race_body,error) ||
                    !shader("race_glow.frag",DkStage_Fragment,race_glow,error) ||
                    !shader("race_diffuse.frag",DkStage_Fragment,race_diffuse,error) ||
                    !shader("race_hud.frag",DkStage_Fragment,race_hud,error) ||
                    !shader("race_receiver.frag",DkStage_Fragment,race_receiver,error)) return false;
                race_stages_ready=true;
            }
            race_world_available = true;
        }
#endif
        }
        if(!check_draw_command_encoding(source,error))return false;
        if (package && !prepare_static_commands(source, presentation, error)) return false;
        // The comparison uses the existing single-sample scene/depth path.
        // MSAA remains independently selectable; its depth cannot be attached
        // to a single-sample light history target.
        streaks_enabled=streaks_requested && presentation && source.race_environment && !msaa_enabled;
        if(streaks_enabled) {
            light_history.draws.reserve(dynamic_capacity);
            if(!shader("fxaa.vert",DkStage_Vertex,streak_vertex,error) ||
               !shader("streak_fade.frag",DkStage_Fragment,streak_fade_fragment,error) ||
               !shader("streak_copy.frag",DkStage_Fragment,streak_copy_fragment,error) ||
               !block(2*kDrawDescriptorBytes,kDataFlags,"light streak descriptors",streak_descriptors,error))return false;
            const auto layout=compressed_target("light streak history",DkImageFormat_RGBA8_Unorm,
                scene_target.width,scene_target.height,1,DkImageFlags_UsageRender|DkImageFlags_Usage2DEngine);
            if(!block(layout.getSize(),kImageFlags,"light streak history",streak_memory,error))return false;
            streak_color.initialize(layout,streak_memory,0);
            dk::ImageDescriptor image;image.initialize(dk::ImageView{streak_color});
            dk::Sampler sampler;sampler.setFilter(DkFilter_Linear,DkFilter_Linear)
                .setWrapMode(DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge);
            dk::SamplerDescriptor descriptor;descriptor.initialize(sampler);
            std::memcpy(streak_descriptors.getCpuAddr(),&image,sizeof image);
            std::memcpy(static_cast<unsigned char*>(streak_descriptors.getCpuAddr())+kDrawDescriptorBytes,&descriptor,sizeof descriptor);
            std::printf("LIGHT STREAKS history=%ux%u decay_RGB=130,150,180/255 original409B70 before_FXAA_HUD=1\n",scene_target.width,scene_target.height);
        }
        if(fxaa_enabled) {
            if(!shader("fxaa.vert",DkStage_Vertex,fxaa_vertex,error) ||
               !shader("fxaa.frag",DkStage_Fragment,fxaa_fragment,error) ||
               !block(3*kDrawDescriptorBytes,kDataFlags,"FXAA descriptors",fxaa_descriptors,error))return false;
            dk::Sampler sampler;
            sampler.setFilter(DkFilter_Linear,DkFilter_Linear)
                .setWrapMode(DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge);
            dk::SamplerDescriptor descriptor;descriptor.initialize(sampler);
            std::memcpy(static_cast<unsigned char*>(fxaa_descriptors.getCpuAddr())+2*kDrawDescriptorBytes,
                        &descriptor,sizeof descriptor);
        }
        if(!reuse_frontend) {
        dk::ImageLayout color_layout, depth_layout, scene_layout;
        const bool offscreen_scene=scene_target.upscale || fxaa_enabled;
#if defined(NFSU_SPEED_BLUR_PROBE)
        constexpr bool scene_cpu_copy=true;
#else
        constexpr bool scene_cpu_copy=false;
#endif
        const auto transfer_flags = (scene_target.upscale || msaa_enabled || scene_cpu_copy) ? DkImageFlags_Usage2DEngine : 0;
        const auto output_flags=DkImageFlags_UsageRender|transfer_flags|
            (presentation?DkImageFlags_UsagePresent:0);
        const unsigned color_slots=presentation?2U:1U;
        const unsigned depth_slots=presentation&&!msaa_enabled?2U:1U;
        const auto samples=msaa_enabled?msaa_mode:DkMsMode_1x;
        color_layout=render_layout(DkImageFormat_RGBA8_Unorm,scene_target.output_width,
                                   scene_target.output_height,output_flags);
        // Compress a swap image when it receives the primary 3D pass.
        // Final-only output stays Generic to avoid a present-time
        // decompress after the scene has already been resolved or filtered.
        if (presentation && !offscreen_scene && !msaa_enabled && !scene_cpu_copy)
            color_layout=compress_layout("present image",color_layout,DkImageFormat_RGBA8_Unorm,
                scene_target.output_width,scene_target.output_height,output_flags,DkMsMode_1x,color_slots);
        const auto ordinary_depth=render_layout(DkImageFormat_ZF32,scene_target.width,scene_target.height,
                                                DkImageFlags_UsageRender,samples);
        depth_layout=compress_layout("depth image",ordinary_depth,DkImageFormat_ZF32,
            scene_target.width,scene_target.height,DkImageFlags_UsageRender,samples,depth_slots);
        constexpr auto scene_flags=DkImageFlags_UsageRender|DkImageFlags_Usage2DEngine;
        if(msaa_enabled) {
            // One queue completes each resolve before the next clear. These
            // GPU-only color/depth targets can be shared across frame slots,
            // as in the SDK multisampling example; resolved images stay per slot.
            const auto ordinary_msaa=render_layout(DkImageFormat_RGBA8_Unorm,scene_target.width,
                                                    scene_target.height,scene_flags,msaa_mode);
            if(msaa_samples==8) {
                // The opt-in 8x comparison reserves only the measured extra
                // color/depth allocation over the tested 2x configuration.
                // Other resources retain the existing budget; no fallback.
                dk::ImageLayout base_color,base_depth;
                dk::ImageLayoutMaker{device}.setFlags(DkImageFlags_UsageRender|DkImageFlags_Usage2DEngine)
                    .setType(DkImageType_2DMS).setMsMode(DkMsMode_2x)
                    .setFormat(DkImageFormat_RGBA8_Unorm)
                    .setDimensions(scene_target.width,scene_target.height).initialize(base_color);
                dk::ImageLayoutMaker{device}.setFlags(DkImageFlags_UsageRender)
                    .setType(DkImageType_2DMS).setMsMode(DkMsMode_2x)
                    .setFormat(DkImageFormat_ZF32)
                    .setDimensions(scene_target.width,scene_target.height).initialize(base_depth);
                const auto actual=align_up(ordinary_msaa.getSize(),DK_MEMBLOCK_ALIGNMENT)+
                                  align_up(ordinary_depth.getSize(),DK_MEMBLOCK_ALIGNMENT);
                const auto baseline=align_up(base_color.getSize(),DK_MEMBLOCK_ALIGNMENT)+
                                    align_up(base_depth.getSize(),DK_MEMBLOCK_ALIGNMENT);
                if(actual<baseline){error="MSAA allocation size order invalid";return false;}
                msaa_budget_extra=actual-baseline;
                std::printf("RACE AA MSAA8 extra_target_bytes=%llu GPU_budget_bytes=%llu\n",
                    (unsigned long long)msaa_budget_extra,
                    (unsigned long long)(kGpuBudgetPlaceholder+msaa_budget_extra));
            }
            // The SDK resolves a compressed MSAA source into a Generic
            // framebuffer with the 2D engine.
            const auto msaa_layout=compress_layout("MSAA scene color",ordinary_msaa,DkImageFormat_RGBA8_Unorm,
                scene_target.width,scene_target.height,scene_flags,msaa_mode);
            dk::MemBlock memory;
            if(!block(msaa_layout.getSize(),kImageFlags,"MSAA scene color",memory,error))return false;
            msaa_color.initialize(msaa_layout,memory,0);
        }
        dk::ImageLayout aa_layout;
        if (offscreen_scene) {
            const auto ordinary_scene=render_layout(DkImageFormat_RGBA8_Unorm,scene_target.width,
                                                     scene_target.height,scene_flags);
            scene_layout=ordinary_scene;
            if (!msaa_enabled && !scene_cpu_copy)
                scene_layout=compress_layout("scene image",ordinary_scene,DkImageFormat_RGBA8_Unorm,
                    scene_target.width,scene_target.height,scene_flags,DkMsMode_1x,color_slots);
            if (scene_target.upscale && fxaa_enabled)
                aa_layout=compress_layout("FXAA scene output",ordinary_scene,DkImageFormat_RGBA8_Unorm,
                    scene_target.width,scene_target.height,scene_flags,DkMsMode_1x,color_slots);
        }
        for (std::size_t i = 0; i < color_slots; ++i) {
            auto& color = colors[i];
            dk::MemBlock memory;
            if (!block(color_layout.getSize(), kImageFlags, "present image", memory, error)) return false;
            if(!trace("image.initialize.before",error,"present image",color_layout.getSize()))return false;
            color.initialize(color_layout, memory, 0);
            if(!trace("image.initialize.after",error,"present image",color_layout.getSize()))return false;
            if (offscreen_scene) {
                dk::MemBlock scene_memory;
                if (!block(scene_layout.getSize(), kImageFlags, "scene image", scene_memory, error)) return false;
                if(!trace("image.initialize.before",error,"scene image",scene_layout.getSize()))return false;
                scene_colors[i].initialize(scene_layout, scene_memory, 0);
                if(!trace("image.initialize.after",error,"scene image",scene_layout.getSize()))return false;
                if(fxaa_enabled) {
                    dk::ImageDescriptor descriptor;descriptor.initialize(dk::ImageView{scene_colors[i]});
                    std::memcpy(static_cast<unsigned char*>(fxaa_descriptors.getCpuAddr())+i*kDrawDescriptorBytes,
                                &descriptor,sizeof descriptor);
                    if(scene_target.upscale) {
                        dk::MemBlock aa_memory;
                        if(!block(aa_layout.getSize(),kImageFlags,"FXAA scene output",aa_memory,error))return false;
                        fxaa_colors[i].initialize(aa_layout,aa_memory,0);
                    }
                }
            }
        }
        // Two half-resolution images are shared by the single ordered queue.
        // Constants have four distinct pass slots per fenced presentation slot.
        speed_blur_enabled=speed_blur_requested && deko_speed_blur_enabled(presentation,source.race_environment,
            msaa_enabled,split_screen,source.borrowed());
        if(speed_blur_enabled) {
            if(!shader("speed_blur.vert",DkStage_Vertex,speed_blur_vertex,error) ||
               !shader("speed_blur.frag",DkStage_Fragment,speed_blur_fragment,error) ||
               !shader("speed_blur_reduce.frag",DkStage_Fragment,speed_blur_reduce,error) ||
               !shader("speed_blur_copy.frag",DkStage_Fragment,speed_blur_copy,error) ||
               !block(5*kDrawDescriptorBytes,kDataFlags,"speed blur descriptors",speed_blur_descriptors,error) ||
               !block(2*4*256,kDataFlags,"speed blur constants",speed_blur_uniforms,error))return false;
#if defined(NFSU_SPEED_BLUR_PROBE)
            blur_probe_total=0;
            for(unsigned stage=0;stage<5;++stage) {
                const auto width=stage==0||stage==4?scene_target.width:scene_target.width/2;
                const auto height=stage==0||stage==4?scene_target.height:scene_target.height/2;
                blur_probe_offsets[stage]=blur_probe_total;
                blur_probe_bytes[stage]=std::size_t(width)*height*4;
                blur_probe_total+=((blur_probe_bytes[stage]+255)&~std::size_t(255))+256;
            }
            if(!block(blur_probe_total,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached,
                      "speed blur full-frame probe",speed_blur_probe,error))return false;
            std::memset(speed_blur_probe.getCpuAddr(),0xCD,blur_probe_total);
#endif
            auto* data=static_cast<unsigned char*>(speed_blur_descriptors.getCpuAddr());
            const auto half_width=scene_target.width/2, half_height=scene_target.height/2;
            const auto layout=scene_cpu_copy?render_layout(DkImageFormat_RGBA8_Unorm,half_width,half_height):
                compressed_target("speed blur half image",DkImageFormat_RGBA8_Unorm,half_width,half_height,2);
            for(unsigned i=0;i<2;++i) {
                if(!block(layout.getSize(),kImageFlags,"speed blur half image",speed_blur_memory[i],error))return false;
                speed_blur_colors[i].initialize(layout,speed_blur_memory[i],0);
                dk::ImageDescriptor full,half;
                full.initialize(dk::ImageView{deko_single_sample_color(scene_target.upscale,fxaa_enabled,scene_colors[i],colors[i])});
                half.initialize(dk::ImageView{speed_blur_colors[i]});
                std::memcpy(data+i*kDrawDescriptorBytes,&full,sizeof full);
                std::memcpy(data+(i+2)*kDrawDescriptorBytes,&half,sizeof half);
            }
            dk::Sampler sampler;
            sampler.setFilter(DkFilter_Linear,DkFilter_Linear,DkMipFilter_None)
                .setWrapMode(DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge,DkWrapMode_ClampToEdge);
            dk::SamplerDescriptor descriptor;descriptor.initialize(sampler);
            std::memcpy(data+4*kDrawDescriptorBytes,&descriptor,sizeof descriptor);
            std::printf("RACE SPEED_BLUR original=40CD40 half=%ux%u passes=4 HUD=sharp\n",
                scene_target.width/2,scene_target.height/2);
        }
        if(fxaa_enabled)std::printf("RACE AA FXAA source=%ux%u search=8 subpixel=0.5 before_upscale_and_HUD=1\n",scene_target.width,scene_target.height);
        if(msaa_enabled)std::printf("RACE AA MSAA%u source=%ux%u samples=%u FXAA=off before_upscale_and_HUD=1\n",msaa_samples,scene_target.width,scene_target.height,msaa_samples);
        for (std::size_t i = 0; i < depth_slots; ++i) {
            dk::MemBlock depth_memory;
            if (!block(depth_layout.getSize(), kImageFlags, "depth image", depth_memory, error)) return false;
            if(!trace("image.initialize.before",error,"depth image",depth_layout.getSize()))return false;
            depths[i].initialize(depth_layout, depth_memory, 0);
            if(!trace("image.initialize.after",error,"depth image",depth_layout.getSize()))return false;
        }
        if (presentation) {
            const std::array<const DkImage*, 2> targets{&colors[0], &colors[1]};
            if(!trace("swapchain.before",error))return false;
            swapchain = dk::SwapchainMaker{device, nwindowGetDefault(), targets}.create();
            if(!trace("swapchain.after",error))return false;
            if (!swapchain || !healthy(error)) {
                if (error.empty()) error = "deko3d swapchain creation failed";
                high_resolution_refused=scene_target.output_height==1080;
                return false;
            }
        }
        }
        if (hud_atlas && !init_hud(*hud_atlas,error)) return false;
        animation_aliases=source.texture_alias_count();
        if(animation_aliases || (split_screen && frontend_cube_ready)) {
            animation_descriptor_stride=sampler_offset;
            if(!block(2*animation_descriptor_stride,kDataFlags,"animated texture descriptors",animated_descriptors,error))return false;
            for(unsigned slot=0;slot<2;++slot)std::memcpy(static_cast<unsigned char*>(animated_descriptors.getCpuAddr())+slot*animation_descriptor_stride,
                descriptors.getCpuAddr(),animation_descriptor_stride);
            if(split_screen && frontend_cube_ready) {
                // Keep the cube and wet-road bindings identical to solo.
                // Only the cube descriptor of the second fenced table differs.
                dk::ImageDescriptor second;
                second.initialize(dk::ImageView{frontend_cube_color[1]});
                auto* p2=static_cast<unsigned char*>(animated_descriptors.getCpuAddr())+animation_descriptor_stride;
                std::memcpy(p2+plan.sampler_offset,&second,sizeof second);
            }
            std::printf("WORLD ANIMATION texture_aliases=%zu immutable_frames=1 per_slot_descriptors=1\n",animation_aliases);
        }

        std::printf("DEKO_TARGET scene=%ux%u output=%ux%u split=%u\n",
            scene_target.width,scene_target.height,scene_target.output_width,scene_target.output_height,unsigned(split_screen));
        std::printf("deko3d: %zu draws, %zu uploads, %llu bytes of GPU blocks (placeholder budget)\n",
            source.draw_count(), handles.size(), static_cast<unsigned long long>(gpu_bytes));
        std::printf("GPU_RESIDENCY live=%llu peak=%llu limit=%llu\n",
            (unsigned long long)gpu_bytes,(unsigned long long)gpu_peak_bytes,
            (unsigned long long)(kGpuBudgetPlaceholder+msaa_budget_extra+mip_budget_extra));
        return true;
    }

    bool update(const RecordedCommands& next, std::string& error, DekoUpdateTiming* timing) {
        if (timing) *timing = {};
        if (!commands || !uniform_live) {
            if (error.empty()) error = "renderer is not ready for a frame update";
            return false;
        }
        const auto validate_start = armGetSystemTick();
        if (package) {
            if (!next.generation_valid() || next.package_identity() != package ||
                next.width != package_width || next.height != package_height ||
                std::memcmp(next.clear_color, package_clear.data(), 4) != 0 ||
                next.draw_count() > draw_capacity ||
                next.static_track_draw_count() > next.draw_count() ||
                next.draw_count() - next.static_track_draw_count() > dynamic_capacity) {
                error = "prepared command package changed or exceeded capacity"; return false;
            }
            if(!validate_prepared_dynamic_prefix(dynamic_definitions,next,error))return false;
            const auto track_count = next.static_track_draw_count();
            for (std::size_t i = 0; i < track_count; ++i) {
                const auto view = next.draw_view(i);
                const auto group = view.definition.group;
                if (!view.track_instance || view.instance >= static_instances ||
                    group >= static_group_slots.size() ||
                    static_group_slots[group] == kNoHandle ||
                    &view.definition != static_definitions[static_group_slots[group]] ||
                    &view.placement != &next.static_track_instance(view.instance) ||
                    &view.material != &view.definition.material) {
                    error = "prepared track selection left its static package"; return false;
                }
            }
        } else if (!validate_draw_update(uploaded, next, draw_capacity, error)) return false;
        if (timing) timing->validation_ms = elapsed_ms(validate_start);
        // The presentation path writes constants only after waiting for the
        // selected slot. The offscreen path is synchronous and keeps slot 0.
        if (!swapchain) {
            const auto write_start = armGetSystemTick();
            if(!write_uniforms(next, 0,error))return false;
            if (timing) timing->uniform_write_ms = elapsed_ms(write_start);
        }
        commands = &next;
        return true;
    }

    void consume_query(std::size_t slot) {
        if (!query_pending[slot]) return;
        query_pending[slot] = false;
        if (!query_frames[slot].active || query_generations[slot] != profile_generation) return;
        const auto* words = static_cast<const std::uint64_t*>(query_memory.getCpuAddr()) + slot*(query_stride/8);
        const auto begin_timestamp = words[1], end_timestamp = words[3];
        if (!begin_timestamp || end_timestamp <= begin_timestamp) {
            ++gpu_profile.invalid; return;
        }
        const double value = dkTimestampToNs(end_timestamp-begin_timestamp)/1000000.0;
        gpu_profile.add_scene(value, query_frames[slot]);
        if(query_frames[slot].ordinal && ab_rows.size()<6000) {
            AbGpuRow row{query_frames[slot],value,{},true};
            if(ab_passes)for(unsigned i=0;i<7;++i) {
                const auto a=words[5+2*i],b=words[7+2*i];
                if(!a || b<a)row.valid=false;
                else row.stages[i]=dkTimestampToNs(b-a)/1000000.0;
            }
            ab_rows.push_back(row);
        }
    }

    static constexpr unsigned span_viewports=RaceParticleSpans::viewport_count;
    static_assert(span_viewports==DK_NUM_VIEWPORTS);
    static void set_span_viewports(dk::CmdBuf& list,float width,float height) {
        std::array<DkViewport,span_viewports> views;
        views.fill({0,0,width,height,0,1});
        list.setViewports(0,views);
    }
    void reset_span_scissors(dk::CmdBuf& list) const {
        std::array<DkScissor,span_viewports> scissors;
        scissors.fill({0,0,scene_target.width,scene_target.height});
        list.setScissors(0,scissors);
    }
    void measure_span_commands() {
        // Use this SDK's encoded sizes. The viewport/scissor values and first
        // index are data words; the number of instances/scissors selects the size.
        std::array<std::uint32_t,1024> scratch{};
        cmd.beginCaptureCmds(scratch.data(),scratch.size());
        set_span_viewports(cmd,scene_target.width,scene_target.height);
        reset_span_scissors(cmd);
        span_fixed_bytes=4*cmd.endCaptureCmds()+256; // same list tail allowance as tiles
        std::array<DkScissor,span_viewports> scissors;
        scissors.fill({0,0,scene_target.width,scene_target.height});
        for (unsigned n=1;n<=span_viewports;++n) {
            cmd.beginCaptureCmds(scratch.data(),scratch.size());
            cmd.setScissors(0,{n,scissors.data()});
            cmd.drawIndexed(DkPrimitive_Triangles,6,n,6,0,0);
            span_group_bytes[n]=4*cmd.endCaptureCmds();
        }
    }

    bool prepare_water_spans(const DrawFrameUniform& frame,const UploadResource& vb,unsigned count,
                             unsigned slot,unsigned offset,std::size_t spare,bool* dense_fallback) {
        const RaceParticleSpans::CommandBudget budget{spare,span_fixed_bytes,span_group_bytes};
        if (!water_tiles->prepare_spans(frame,reinterpret_cast<const MeshVertex*>(vb.data),
                                        count/4,scene_target.width,scene_target.height,&budget,dense_fallback)) return false;
        const auto& plan=water_tiles->spans();
        const auto bytes=plan.command_bytes(span_fixed_bytes,span_group_bytes);
        if (bytes>spare) return false;
        auto& list=water_commands[slot];
        list.clear();
        list.addMemory(streamed_memory,offset,static_cast<unsigned>(bytes));
        set_span_viewports(list,scene_target.width,scene_target.height);
        std::array<DkScissor,span_viewports> scissors;
        for (const auto& group:plan.groups()) {
            for (unsigned k=0;k<group.count;++k) {
                const auto& r=plan.boxes()[group.first+k];
                scissors[k]={unsigned(r.x),unsigned(r.y),unsigned(r.right-r.x),unsigned(r.bottom-r.y)};
            }
            list.setScissors(0,{group.count,scissors.data()});
            list.drawIndexed(DkPrimitive_Triangles,6,group.count,6*group.quad,0,0);
        }
        reset_span_scissors(list);
        water_list=list.finishList();
        water_span_list=water_list!=0;
        heavy_water=water_ready && water_span_list &&
            plan.kept_pixels()>=RaceParticleTiles::dense_threshold(scene_target.width,scene_target.height);
        return water_span_list;
    }

    void prepare_compact_water(const DrawFrameUniform& frame,const UploadResource& vb,unsigned count,
                               unsigned offset,std::size_t spare) {
        if(spare<=water_command_bytes)return;
        const RaceParticleSpans::CommandBudget budget{spare-water_command_bytes,span_fixed_bytes,span_group_bytes};
        if(!water_tiles->compact_plan(frame,reinterpret_cast<const MeshVertex*>(vb.data),count/4,
                                      water_width,water_height,budget))return;
        compact_water_offset=offset;compact_water_bytes=static_cast<unsigned>(spare);
        // A native list prepared earlier may reference the same stream tail.
        // On an optional pass failure the main scene can still draw the ordinary quad batch.
        water_list=0;water_span_list=false;
    }

    void emit_compact_water(dk::CmdBuf& list) {
        const auto& draws=water_tiles->compact_draws();
        set_span_viewports(list,water_width,water_height);
        std::array<DkScissor,span_viewports> scissors;
        for(const auto& d:draws) {
            for(unsigned i=0;i<d.rect_count;++i){
                const auto r=d.rects[i];
                scissors[i]={unsigned(r.x),unsigned(r.y),unsigned(r.right-r.x),unsigned(r.bottom-r.y)};
            }
            list.setScissors(0,{d.rect_count,scissors.data()});
            list.drawIndexed(DkPrimitive_Triangles,6*d.count,d.rect_count,6*d.quad,0,0);
        }
    }

    void prepare_water_tiles(const RecordedCommands& source,const RecordedDrawView& view,std::size_t slot) {
        const auto& draw=view.definition;
        const DrawInstanceUniform identity;
        if(split_screen || source.frontend_light_enabled || !view.submit || view.material.alpha[0]!=1 ||
           !race_particle_flat_frame(source.frame.options[0],source.frame.options[2]) ||
           std::memcmp(view.placement.rows,identity.rows,sizeof identity.rows)!=0 ||
           draw.first_index || draw.first_vertex || draw.index_count%6)return;
        const auto& vb=source.resource_table().resources[draw.vertex_resource];
        const auto count=*vb.streamed_elements;
        if(count!=4ULL*(draw.index_count/6) || count>vb.elements)return;
        const auto used=count*sizeof(MeshVertex);
        const auto spare=vb.bytes-used;
        const auto offset=slot*streamed_stride+streamed_offsets[draw.vertex_resource]+used;
        if (spans_enabled && draw.pipeline.blend_dst==sm::BlendFactor::one_minus_src_alpha &&
            draw.pipeline.depth_test==sm::CompareOp::less_equal &&
            particle_flat_enabled(draw,race_particle_zero_alpha_shader(draw))) {
            try {
                const bool compatible=water_ready && !draw.pipeline.depth_write &&
                    draw.pipeline.blend_src==sm::BlendFactor::src_alpha;
                if (prepare_water_spans(source.frame,vb,static_cast<unsigned>(count),static_cast<unsigned>(slot),
                                        static_cast<unsigned>(offset),spare,compatible?&heavy_water:nullptr) ||
                    heavy_water) {
                    if(heavy_water && water_tiles->spans().projected_pixels()>=24ULL*scene_target.width*scene_target.height)
                        prepare_compact_water(source.frame,vb,static_cast<unsigned>(count),
                            static_cast<unsigned>(offset),spare);
                    return;
                }
            } catch (const std::bad_alloc&) {
                spans_enabled=false;
                heavy_water=false;
            }
        }
        // The unused tail of this frame's fenced vertex stream holds both
        // the re-indexed tile lists and their small Deko command list.
        // Fully occupied streams retain their ordinary single draw.
        constexpr auto cmd_bytes=RaceParticleTiles::command_bytes;
        if(spare<cmd_bytes || !water_tiles->prepare(source.frame,reinterpret_cast<const MeshVertex*>(vb.data),
            draw.index_count/6,scene_target.width,scene_target.height,spare-cmd_bytes))return;
        const auto& ix=water_tiles->indices();
        const auto index_bytes=ix.size()*sizeof(RaceParticleTiles::Indices);
        if(!index_bytes)return;
        std::memcpy(static_cast<unsigned char*>(streamed_memory.getCpuAddr())+offset,ix.data(),index_bytes);
        auto& list=water_commands[slot];
        list.clear();list.addMemory(streamed_memory,std::uint32_t(offset+index_bytes),cmd_bytes);
        list.bindIdxBuffer(DkIdxFormat_Uint16,streamed_memory.getGpuAddr()+offset);
        for(unsigned i=0;i<water_tiles->tile_count();++i) {
            const auto& tile=water_tiles->tiles()[i];
            list.setScissors(0,{{tile.x,tile.y,tile.width,tile.height}});
            list.drawIndexed(DkPrimitive_Triangles,tile.count,1,tile.first,0,0);
        }
        list.setScissors(0,{{0,0,scene_target.width,scene_target.height}});
        list.bindIdxBuffer(DkIdxFormat_Uint16,buffers.getGpuAddr()+records[draw.index_resource].placement.offset);
        water_list=list.finishList();
    }

    bool write_uniforms(const RecordedCommands& source, std::size_t slot, std::string& error) {
        water_list=0;compact_water_bytes=0;water_span_list=false;heavy_water=false;
        streamed_slot=slot;
        // The caller has waited for this frame slot's fence before writing.
        for(const auto& item:streamed_resources) {
            const auto& r=source.resource_table().resources.at(item.first);
            auto bytes=r.bytes;
            if(r.streamed_elements) {
                const auto count=*r.streamed_elements;
                if(count>r.elements){error="live vertex stream exceeds its allocation";return false;}
                bytes=count*r.element_bytes;
            }
            if(flat_color_watch[item.first])
                flat_color_valid[item.first]=race_particle_flat_colors(r.data,static_cast<std::size_t>(bytes),sizeof(MeshVertex),offsetof(MeshVertex,color));
            if(!bytes)continue;
            std::memcpy(static_cast<unsigned char*>(streamed_memory.getCpuAddr())+slot*streamed_stride+item.second,
                r.data,static_cast<std::size_t>(bytes));
        }
        auto* data = static_cast<unsigned char*>(uniforms.getCpuAddr()) +
            uniform_allocation.offset + slot * uniform_stride;
        std::memcpy(data, &source.frame, sizeof source.frame);
        std::memcpy(static_cast<unsigned char*>(headlight_uniforms.getCpuAddr())+slot*256,&source.headlight_frame,sizeof(DrawHeadlightUniform));
        if(frontend_cube_ready) {
            if(source.frontend_cube_draws.size()>frontend_cube_capacity){error="cube draw capacity changed";return false;}
            auto* cube=static_cast<unsigned char*>(frontend_cube_uniforms.getCpuAddr())+slot*(6+2*frontend_cube_capacity)*256;
            for(unsigned face=0;face<6;++face)std::memcpy(cube+face*256,&source.frontend_cube_frames[face],sizeof(DrawFrameUniform));
            for(std::size_t i=0;i<source.frontend_cube_draws.size();++i) {
                std::memcpy(cube+(6+2*i)*256,&source.frontend_cube_draws[i].placement,sizeof(DrawInstanceUniform));
                std::memcpy(cube+(7+2*i)*256,&source.frontend_cube_draws[i].material,sizeof(DrawMaterialUniform));
            }
        }
        static_assert(sizeof(FrontendLighting)<=256);
        auto* light_base=static_cast<unsigned char*>(frontend_light_uniforms.getCpuAddr())+
            slot*RecordedCommands::race_light_slots*256;
        std::memcpy(light_base,&source.frontend_light,sizeof source.frontend_light);
        if(source.race_environment)for(unsigned i=0;i<source.actor_lights.size();++i)
            std::memcpy(light_base+(i+1)*256,&source.actor_lights[i],sizeof(FrontendLighting));
        auto mirror = source.frame;
        mirror.options[2] = (mirror.options[2] & 1U) | 4U;
        if((source.frame.options[2]&8U)!=0)mirror=source.frontend_floor_frame;
        if (reflection_ready) {
            auto* reflected = static_cast<unsigned char*>(reflection_uniforms.getCpuAddr()) + slot*(1+2*reflection_limit)*256;
            std::memcpy(reflected, &mirror, sizeof mirror);
            for (std::size_t i = 0; i < source.reflection_draw_count() && i < reflection_limit; ++i) {
                const auto& draw = source.reflection_draw(i);
                std::memcpy(reflected+(1+2*i)*256, &draw.placement, sizeof draw.placement);
                auto material=source.frontend_light_enabled ? draw.material :
                    race_effect_gpu_material(draw,draw.material);
                std::memcpy(reflected+(2+2*i)*256, &material, sizeof material);
            }
        }
        const auto first_dynamic = package ? source.static_track_draw_count() : 0;
        light_history.draws.clear();
        const auto end_dynamic=source.draw_count();
        for (std::size_t i = first_dynamic; i < end_dynamic; ++i) {
            const auto view = source.draw_view(i);
            if(!view.submit)continue;
            if(streaks_enabled && !light_history.select(i,view.material.alpha[3],view.material.alpha[0]))continue;
            const auto index = i - first_dynamic;
            // Both direct exhaust and history lights need current constants.
            // Submission selection belongs to the draw passes below.
            std::memcpy(data + (1+2*index)*256, &view.placement, sizeof(DrawInstanceUniform));
            // Copy a private GPU payload; the recorded retail material stays intact.
            auto material=view.material;
            if(source.frontend_light_enabled && frontend_glow_fast(view,source.frame))
                material.fallback[3]=3;
            else if(!source.frontend_light_enabled)
                material=race_effect_gpu_material(view.definition,view.material);
            if(view.definition.material.fallback[3]==9.F)
                for(std::size_t k=0;k<flat_particle_material_count;++k)if(flat_particle_materials[k].definition==&view.definition) {
                    flat_particle_materials[k].unit_alpha=race_particle_flat_material(material.fallback[3],material.alpha[0],material.alpha[3]);
                    break;
                }
            if(&view.definition==water_draw)prepare_water_tiles(source,view,slot);
            std::memcpy(data + (2+2*index)*256, &material, sizeof(DrawMaterialUniform));
        }
        return true;
    }

    bool particle_flat_enabled(const RecordedDraw& draw,bool particle) const {
        if(!particle || !race_particle_flat_frame(commands->frame.options[0],commands->frame.options[2]) ||
           draw.first_vertex%4 || draw.first_index%3 || draw.vertex_resource>=flat_color_valid.size() ||
           !flat_color_valid[draw.vertex_resource])return false;
        for(std::size_t k=0;k<flat_particle_material_count;++k)
            if(flat_particle_materials[k].definition==&draw)return flat_particle_materials[k].unit_alpha;
        return false;
    }

    template<class Recorder>
    void emit_draw(Recorder& out, const RecordedDraw& draw,
                   std::uint64_t instance_addr, std::uint64_t material_addr,
                   const RecordedDraw* previous = nullptr,dk::Shader* fragment_override=nullptr,bool main_water=false) {
        const auto bindings = deko_draw_bindings(draw,previous);
        const auto& state = draw.pipeline;
        const bool has_texture = draw.texture_resource != kNoHandle;
        const bool cutout = deko_textured_uses_cutout_shader(
            state.alpha_test != sm::CompareOp::always, commands->frame.options[3]);
        const bool shadow=std::strcmp(draw.program->name,"car_shadow_textured")==0;
        const bool frontend=std::strcmp(draw.program->name,"frontend_car_textured")==0;
        const bool shaded = frontend || std::strcmp(draw.program->name, "car_shaded_textured") == 0 ||
                            std::strcmp(draw.program->name, "car_shaded_linear_textured") == 0;
        const bool sky = std::strcmp(draw.program->name, "sky_textured") == 0;
        const bool particle=race_particle_zero_alpha_shader(draw);
        const bool flat_particle=!fragment_override && particle_flat_enabled(draw,particle);
        dk::Shader* fragment = flat_particle ? &race_particle_flat_fragment : particle ? &race_particle : shadow ? &shadow_fragment : frontend ? &frontend_car_fragment : shaded ? &car_fragment : sky ? &sky_fragment :
            !has_texture ? &fallback :
            cutout ? &textured : &textured_opaque;
        if(fragment_override)fragment=fragment_override;
        const bool compact=water_accumulating && compact_water_bytes && &draw==water_draw;
        if (water_accumulating) fragment=&water_accumulate;
        bool shader_changed=bindings.shaders;
        if(!shader_changed) {
            const bool previous_particle=previous && race_particle_zero_alpha_shader(*previous);
            const bool previous_flat=previous && !fragment_override && particle_flat_enabled(*previous,previous_particle);
            shader_changed=race_particle_stage_changed(particle,flat_particle,previous_particle,previous_flat);
        }
        if (shader_changed)
            out.bindShaders(DkStageFlag_GraphicsMask,
                            {compact ? &span_vertex : flat_particle ? &race_particle_flat_vertex : shadow ? &shadow_vertex : frontend ? &frontend_car_vertex : shaded ? &car_vertex : sky ? &sky_vertex : has_texture ? &headlight_vertex : &vertex, fragment});
        if (instance_addr)
            out.bindUniformBuffer(DkStage_Vertex, 1, instance_addr, sizeof(DrawInstanceUniform));
        out.bindUniformBuffer(DkStage_Fragment, 2, material_addr, sizeof(DrawMaterialUniform));
        if (shaded || shadow) out.bindUniformBuffer(DkStage_Vertex, 2, material_addr, sizeof(DrawMaterialUniform));
        // world.efx uses a linear sampler for the sky. CPU diagnostics
        // retain the legacy sampler specified by the manifest.
        if (bindings.texture && has_texture) out.bindTextures(DkStage_Fragment, 0,
            dkMakeTextureHandle(static_cast<std::uint32_t>(draw.texture_resource),
                sky || draw.program->textures[0].filter == sm::Filter::linear ? 1 : 0));
        if (bindings.pipeline) {
            dk::RasterizerState raster;
            raster.setCullMode(state.cull == sm::Cull::back ? DkFace_Back :
                state.cull == sm::Cull::front ? DkFace_Front : DkFace_None).setFrontFace(DkFrontFace_CCW);
            dk::ColorState color;
            color.setBlendEnable(0, state.blend).setAlphaCompareOp(kCompare[static_cast<unsigned>(state.alpha_test)]);
            dk::ColorWriteState write;
            write.setMask(0, state.color_write == sm::ColorWrite::rgb ? DkColorMask_RGB : DkColorMask_RGBA);
            dk::BlendState blend;
            blend.setOps(kBlend[static_cast<unsigned>(state.blend_op)], DkBlendOp_Add)
                .setFactors(kFactor[static_cast<unsigned>(state.blend_src)],
                            kFactor[static_cast<unsigned>(state.blend_dst)], DkBlendFactor_One, DkBlendFactor_Zero);
            dk::DepthStencilState z;
            z.setDepthTestEnable(true).setDepthWriteEnable(state.depth_write)
                .setDepthCompareOp(kCompare[static_cast<unsigned>(state.depth_test)]);
            out.bindRasterizerState(raster); out.bindColorState(color);
            out.bindColorWriteState(write); out.bindBlendStates(0, blend); out.bindDepthStencilState(z);
            out.setAlphaRef(state.alpha_ref/255.0F);
        }
        if (bindings.layout) {
            std::array<DkVtxAttribState, 4> attributes{};
            for(auto& attribute:attributes)attribute={0,1,0,DkVtxAttribSize_1x32,DkVtxAttribType_Float,0};
            for (std::size_t a = 0; a < draw.program->attribute_count; ++a) {
                const auto& input = draw.program->attributes[a];
                const bool byte = input.format == sm::VertexFormat::unorm8x4;
                attributes[input.location] = {input.buffer, 0, input.offset,
                    byte ? DkVtxAttribSize_4x8 : input.format == sm::VertexFormat::float32x3 ? DkVtxAttribSize_3x32 : DkVtxAttribSize_2x32,
                    byte ? DkVtxAttribType_Unorm : DkVtxAttribType_Float, 0};
            }
            // Attribute locations can be sparse (FE car: 0, 2, 3). The
            // API count covers locations, not the number of manifest records.
            // Match SDK trailing defaults: holes are fixed valid float slots,
            // not zero descriptors with an invalid size and active fetch.
            out.bindVtxAttribState(attributes);
            out.bindVtxBufferState(DkVtxBufferState{draw.program->buffers[0].stride, 0});
        }
        const auto& v = records[draw.vertex_resource].placement;
        if (bindings.vertex) out.bindVtxBuffer(0,
            streamed_offsets[draw.vertex_resource]==UINT64_MAX?buffers.getGpuAddr()+v.offset:
                streamed_memory.getGpuAddr()+streamed_slot*streamed_stride+streamed_offsets[draw.vertex_resource],
            static_cast<std::uint32_t>(v.size));
        if (bindings.index) out.bindIdxBuffer(DkIdxFormat_Uint16, buffers.getGpuAddr()+records[draw.index_resource].placement.offset);
        if (main_water && water_list && (!water_span_list || flat_particle)) {
            if (water_span_list)
                out.bindShaders(DkStageFlag_GraphicsMask,{&span_vertex,&race_particle_flat_fragment});
            out.callList(water_list);
            if (water_span_list)
                out.bindShaders(DkStageFlag_GraphicsMask,{&race_particle_flat_vertex,&race_particle_flat_fragment});
            return;
        }
        if (water_accumulating) {
            dk::ColorWriteState mask;mask.setMask(0,DkColorMask_RGBA);out.bindColorWriteState(mask);
            dk::BlendState blend;blend.setFactors(DkBlendFactor_SrcAlpha,DkBlendFactor_InvSrcAlpha,
                DkBlendFactor_One,DkBlendFactor_InvSrcAlpha);
            out.bindBlendStates(0,blend);
            if(compact){emit_compact_water(out);return;}
        }
        out.drawIndexed(DkPrimitive_Triangles, draw.index_count, 1, draw.first_index,
                        static_cast<std::int32_t>(draw.first_vertex), 0);
    }

    bool check_draw_command_encoding(const RecordedCommands& source,std::string& error) {
        // SDK capture writes ordinary GPU words into CPU scratch only. All
        // upload submissions have completed; no captured list is submitted.
        // Force every binding on each draw to cover pass/list boundaries.
        std::array<std::uint32_t,4096> scratch{};
        std::uint64_t maximum=0;std::size_t checked=0;
        const auto check=[&](const RecordedDraw& draw) {
            cmd.beginCaptureCmds(scratch.data(),scratch.size());
            emit_draw(cmd,draw,uniforms.getGpuAddr(),uniforms.getGpuAddr());
            const auto bytes=std::uint64_t(cmd.endCaptureCmds())*4;
            maximum=std::max(maximum,bytes);++checked;
            return healthy(error) && bytes<=kDekoDrawCommandBytes;
        };
        for(std::size_t i=0;i<source.draw_count();++i)
            if(!check(source.draw_view(i).definition)) {
                if(error.empty())error="draw command encoding exceeds reservation";return false;
            }
        for(std::size_t i=0;i<source.reflection_draw_count();++i)
            if(!check(source.reflection_draw(i))) {
                if(error.empty())error="reflection command encoding exceeds reservation";return false;
            }
        for(const auto& draw:source.frontend_cube_draws)if(!check(draw)) {
            if(error.empty())error="cube command encoding exceeds reservation";return false;
        }
        std::printf("GPU_COMMAND_ENCODING draws=%zu max_draw_bytes=%llu reserved_draw_bytes=%llu root0=%u root1=%u static_slot=%llu\n",
            checked,(unsigned long long)maximum,(unsigned long long)kDekoDrawCommandBytes,
            command_bytes[0],command_bytes[1],(unsigned long long)(package?deko_command_memory(draw_capacity):0));
        return true;
    }

    bool prepare_static_commands(const RecordedCommands& source, bool presentation, std::string& error) {
        auto* data = static_cast<unsigned char*>(static_uniforms.getCpuAddr());
        for (std::size_t i = 0; i < static_instances; ++i)
            std::memcpy(data + i*256, &source.static_track_instance(i), sizeof(DrawInstanceUniform));
        for (std::size_t i = 0; i < static_definitions.size(); ++i) {
            const auto& draw=*static_definitions[i];
            const auto material=source.frontend_light_enabled ? draw.material :
                race_effect_gpu_material(draw,draw.material);
            std::memcpy(data + (static_instances+i)*256, &material, sizeof material);
        }
        if (static_definitions.empty()) return true;
        const auto bytes = deko_command_memory(draw_capacity);
        for (std::size_t slot = 0; slot < (presentation ? 2U : 1U); ++slot) {
            if (!block(bytes, kDataFlags, "visible track commands", static_command_memory[slot], error))
                return false;
            static_cmd[slot] = dk::CmdBufMaker{device}.create();
            if (!static_cmd[slot] || !healthy(error)) {
                if (error.empty()) error = "visible command buffer creation failed";
                return false;
            }
            static_lists[slot].reserve(deko_track_list_calls(static_cast<std::uint32_t>(draw_capacity)));
            static_selection[slot].draws.reserve(draw_capacity);
        }
        return true;
    }

    // This is also used by the streak pass, which owns the light draws
    // when history is enabled. Keep exhaust, projected decals and particles
    // on their own paths, even when the next draw reuses the same mesh.
    dk::Shader* glow_stage(const RecordedDrawView& view) {
        const auto& d=view.definition;
        const auto& m=view.material;
        const auto& f=commands->frame.options;
        if(!race_stages_ready || f[3]!=0 || (f[2]&1024U) || m.alpha[3]!=5 ||
           m.fallback[3]!=0 || m.uv_animation[3]!=0 || m.environment_min[3]!=0 ||
           d.texture_resource==kNoHandle || std::strcmp(d.program->name,"car_textured"))
            return nullptr;
        return &race_glow;
    }

    bool prepare_visible_commands(std::size_t slot, std::string& error) {
        const auto count = commands->static_track_draw_count();
        auto& selection = static_selection[slot];
        // Already past this slot's fence. Upload only placements addressed
        // by the current selection, including when reusing a command list.
        const bool changed=selection.refresh(count,commands->frame.options[3],movable_slots,movable_uploaded,
            [&](std::size_t i) {
                const auto view=commands->draw_view(i);
                return DekoTrackSelection::Draw{static_group_slots.at(view.definition.group),view.instance};
            },
            [&](std::size_t movable,std::size_t instance) {
                const auto offset=(slot*movable_uploaded.size()+movable)*256;
                std::memcpy(static_cast<unsigned char*>(movable_uniforms.getCpuAddr())+offset,
                            &commands->static_track_instance(instance),sizeof(DrawInstanceUniform));
            });
        if(!changed)return true;
        auto& recorder = static_cmd[slot];
        recorder.clear();
        recorder.addMemory(static_command_memory[slot], 0,
                           static_cast<std::uint32_t>(static_command_memory[slot].getSize()));
        auto& lists = static_lists[slot];
        lists.clear();
        const RecordedDraw* previous = nullptr;
        const bool world_available = race_world_available && commands->frame.options[3] == 0;
        const auto world_draw = [](const RecordedDraw& draw) {
            const auto marker = draw.material.fallback[3];
            const auto lamp = draw.material.alpha[3];
            return (marker == 6.0F || marker == 7.0F) &&
                lamp != 5.0F && lamp != 6.0F && lamp != 7.0F && lamp != 8.0F;
        };
        const auto leaf=[&](const RecordedDraw& d){
            return foliage_ready && world_available && world_draw(d) && d.material.fallback[3]==6 &&
                d.pipeline.alpha_test==sm::CompareOp::greater && d.pipeline.alpha_ref==170 &&
                !d.pipeline.blend && d.material.alpha[0]==1 && d.material.uv_animation[3]==0;
        };
        // Cached lists see immutable definitions. Keep UV animation, alpha
        // cutoffs and the 1080p foliage override on their original paths.
        const auto world_stage=[&](const RecordedDraw& d)->dk::Shader* {
            if(!world_available || !world_draw(d))return nullptr;
            if(leaf(d))return &foliage;
            if(race_stages_ready && d.material.uv_animation[3]==0)
                return d.material.fallback[3]==6 ? &race_diffuse : &race_receiver;
            return &race_world;
        };
        dk::Shader* previous_world=nullptr;
        std::size_t emitted = 0;
        bool ok = true;
        auto visit =
            [&](std::size_t i) {
                if (!ok) return;
                if (emitted % kDekoTrackChunkDraws == 0) previous = nullptr;
                const auto [index,instance]=selection.draws[i];
                const auto* definition = static_definitions.at(index);
                auto* stage=world_stage(*definition);
                if(previous_world!=stage)previous=nullptr;
                previous_world=stage;
                emit_draw(recorder, *definition,
                          movable_slots[instance]==kNoHandle ? static_uniforms.getGpuAddr()+instance*256 :
                              movable_uniforms.getGpuAddr()+(slot*movable_uploaded.size()+movable_slots[instance])*256,
                          static_uniforms.getGpuAddr() + (static_instances+index)*256,
                          previous, stage);
                previous = definition;
                ++emitted;
                if (emitted % kDekoTrackChunkDraws == 0 || emitted == count) {
                    lists.push_back(recorder.finishList());
                    ok = healthy(error);
                }
            };
        if (opaque_first) deko_visit_opaque_first(count,
            [&](std::size_t i) {
                const auto& definition = *static_definitions.at(selection.draws[i].first);
                const auto& state = definition.pipeline;
                return deko_draw_in_opaque_pass(
                    std::strcmp(definition.program->name, "sky_textured") == 0, state.blend,
                    state.alpha_test != sm::CompareOp::always, state.depth_write, sky_with_opaque);
            }, visit);
        else for (std::size_t i = 0; i < count; ++i) visit(i);
        if (!ok || emitted != count) return false;
        return true;
    }

    void emit_overlay(std::size_t slot,const TrackVertex* input,std::size_t quads,
                      const unsigned char* additive=nullptr,std::size_t linear_from=kRaceHudMaxQuads,std::size_t quad_offset=0) {
        if (!hud_enabled || !quads || quad_offset>overlay_capacity || quads>overlay_capacity-quad_offset) return;
        const std::uint32_t slot_bytes=sizeof(TrackVertex)*overlay_capacity*4;
        auto* vertices=reinterpret_cast<TrackVertex*>(
            static_cast<unsigned char*>(hud_vertices.getCpuAddr())+slot*slot_bytes+quad_offset*4*sizeof(TrackVertex));
        for (std::size_t i=0;i<quads*4;++i) {
            vertices[i]=input[i];
            // The two HUDs use local pixel coordinates. A shared dialog or
            // song card is already laid out on the full presentation image.
            const bool half=split_screen&&!additive;
            const bool side=half&&split_layout==SplitLayout::side_by_side;
            vertices[i].px=input[i].px*(side?2.F:1.F)-source_width()*0.5F;
            vertices[i].py=input[i].py*(half&&!side?2.F:1.F)-source_height()*0.5F;
            const float z=input[i].pz;
            vertices[i].pz=additive || z>0 || z==kRaceHudModulate2xVertexZ ? z : -1.0F;
        }
        auto* hud = race_stages_ready ? &race_hud : &textured_opaque;
        cmd.bindShaders(DkStageFlag_GraphicsMask,{additive?&frontend_vertex:&vertex,additive?&frontend_fragment:hud});
        const auto base=hud_uniforms.getGpuAddr();
        cmd.bindUniformBuffer(DkStage_Vertex,0,base,sizeof(DrawFrameUniform));
        cmd.bindUniformBuffer(DkStage_Fragment,0,base,sizeof(DrawFrameUniform));
        cmd.bindUniformBuffer(DkStage_Vertex,1,base+256,sizeof(DrawInstanceUniform));
        cmd.bindUniformBuffer(DkStage_Fragment,2,base+512,sizeof(DrawMaterialUniform));
        cmd.bindImageDescriptorSet(hud_descriptors.getGpuAddr(),1);
        cmd.bindSamplerDescriptorSet(hud_descriptors.getGpuAddr()+kDrawDescriptorBytes,2);
        cmd.barrier(DkBarrier_None,DkInvalidateFlags_Shader|DkInvalidateFlags_Descriptors);
        cmd.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(0,0));
        dk::RasterizerState raster;
        raster.setCullMode(DkFace_None).setFrontFace(DkFrontFace_CCW);
        dk::ColorState color;
        color.setBlendEnable(0,true).setAlphaCompareOp(DkCompareOp_Always);
        dk::ColorWriteState write;
        write.setMask(0,DkColorMask_RGB);
        dk::BlendState blend;
        blend.setOps(DkBlendOp_Add,DkBlendOp_Add)
            .setFactors(DkBlendFactor_SrcAlpha,DkBlendFactor_InvSrcAlpha,
                        DkBlendFactor_One,DkBlendFactor_Zero);
        dk::DepthStencilState depth;
        depth.setDepthTestEnable(false).setDepthWriteEnable(false);
        cmd.bindRasterizerState(raster); cmd.bindColorState(color);
        cmd.bindColorWriteState(write); cmd.bindBlendStates(0,blend);
        cmd.bindDepthStencilState(depth); cmd.setAlphaRef(0);
        std::array<DkVtxAttribState,3> attributes{};
        attributes[0]={0,0,0,DkVtxAttribSize_3x32,DkVtxAttribType_Float,0};
        attributes[1]={0,0,12,DkVtxAttribSize_4x8,DkVtxAttribType_Unorm,0};
        attributes[2]={0,0,16,DkVtxAttribSize_2x32,DkVtxAttribType_Float,0};
        cmd.bindVtxAttribState(attributes);
        cmd.bindVtxBufferState(DkVtxBufferState{sizeof(TrackVertex),0});
        cmd.bindVtxBuffer(0,hud_vertices.getGpuAddr()+slot*slot_bytes+quad_offset*4*sizeof(TrackVertex),
                          quads*4*sizeof(TrackVertex));
        cmd.bindIdxBuffer(DkIdxFormat_Uint16,hud_indices.getGpuAddr());
        const auto linear_at=[&](std::size_t index) {
            return additive?input[4*index].pz<=kFrontendFontVertexZ:index>=linear_from;
        };
        for(std::size_t first=0;first<quads;) {
            const bool add=additive && additive[first];
            const bool linear=linear_at(first);
            std::size_t end=first+1;
            while(end<quads && bool(additive && additive[end])==add &&
                  linear_at(end)==linear)++end;
            cmd.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(0,linear?1:0));
            blend.setFactors(DkBlendFactor_SrcAlpha,add?DkBlendFactor_One:DkBlendFactor_InvSrcAlpha,
                             DkBlendFactor_One,DkBlendFactor_Zero);
            cmd.bindBlendStates(0,blend);
            cmd.drawIndexed(DkPrimitive_Triangles,(end-first)*6,1,first*6,0,0);first=end;
        }
    }

    void consume_frontend_query(std::size_t slot) {
        if(!frontend_query_pending[slot])return;
        frontend_query_pending[slot]=false;
        const auto* words=static_cast<const std::uint64_t*>(frontend_query_memory.getCpuAddr())+slot*26;
        double elapsed[9]{};
        for(unsigned i=0;i<9;++i) {
            const auto a=words[i*2+1],b=words[(i+1)*2+1];
            if(!a || b<a){std::printf("MENU GPU invalid timestamp sample\n");return;}
            elapsed[i]=dkTimestampToNs(b-a)/1000000.0;
        }
        const auto road_end=words[21],car_end=words[23],sprites_end=words[25];
        if(road_end<words[15] || car_end<road_end || sprites_end<car_end || words[17]<sprites_end) {
            std::printf("MENU GPU invalid main span timestamp sample\n");return;
        }
        if(++frontend_profile_samples<=3 || frontend_profile_samples%60==0)
            std::printf("MENU GPU timestamp_ms cube0=%.3f cube1=%.3f cube2=%.3f cube3=%.3f cube4=%.3f cube5=%.3f floor=%.3f main_upscale=%.3f ui=%.3f main_road=%.3f main_car=%.3f main_sprites_upscale=%.3f main_sprites=%.3f upscale=%.3f (profile barriers enabled)\n",
                elapsed[0],elapsed[1],elapsed[2],elapsed[3],elapsed[4],elapsed[5],elapsed[6],elapsed[7],elapsed[8],
                dkTimestampToNs(road_end-words[15])/1000000.0,dkTimestampToNs(car_end-road_end)/1000000.0,
                dkTimestampToNs(words[17]-car_end)/1000000.0,
                dkTimestampToNs(sprites_end-car_end)/1000000.0,dkTimestampToNs(words[17]-sprites_end)/1000000.0);
    }

    bool record_frame(const dk::Image& target, std::size_t slot,
                      const RaceHudFrame* hud, std::string& error,const FrontendUiFrame* frontend=nullptr,
                      const FrontendUiFrame* shared_ui=nullptr) {
        if(commands->texture_alias_count()!=animation_aliases){error="texture animation package changed";return false;}
        if(animation_aliases) {
            // Called after this slot's existing fence. Never modify descriptors
            // referenced by the other in-flight slot, or upload texture pixels.
            auto* out=static_cast<unsigned char*>(animated_descriptors.getCpuAddr())+slot*animation_descriptor_stride;
            const auto* original=static_cast<const unsigned char*>(descriptors.getCpuAddr());
            const auto& resources=commands->resource_table().resources;
            for(std::size_t i=0;i<animation_aliases;++i){
                const auto alias=commands->texture_alias(i);
                if(alias.resource>=handles.size()||alias.frame>=handles.size()||
                   resources[alias.resource].kind!=UploadResourceKind::texture||resources[alias.frame].kind!=UploadResourceKind::texture){error="texture animation left image resources";return false;}
                std::memcpy(out+alias.resource*kDrawDescriptorBytes,original+alias.frame*kDrawDescriptorBytes,kDrawDescriptorBytes);
            }
        }
        if (package && !prepare_visible_commands(slot, error)) return false;
        const auto track_draws = package ? commands->static_track_draw_count() : 0;
        const auto calls = static_cast<std::uint32_t>(static_lists[slot].size());
        const auto entries = deko_frame_gpfifo_bound(calls);
        if (calls != deko_track_list_calls(static_cast<std::uint32_t>(track_draws)) ||
            entries >= kDekoGpfifoRingEntries) {
            error = "visible command lists exceed GPFIFO ring budget";
            return false;
        }
        gpfifo_usage.last_lists = calls;
        gpfifo_usage.last_entries = entries;
        gpfifo_usage.max_entries = std::max(gpfifo_usage.max_entries, entries);
        begin(slot);
        if(msaa_enabled) {
            // Cube and road-reflection targets are single-sampled.
            cmd.bindMultisampleState(dk::MultisampleState{});
            cmd.setSampleMask(0xFFFFU);
        }
        // Diagnose the first live FE frame without dropping any pass. Waiting
        // completes each command-memory use before begin() reuses that slot.
        // Later frames keep the ordinary asynchronous presentation path.
        #if defined(NFSU_FRONTEND_PREFLIGHT)
        const bool diagnose=frontend && frontend_first_frame;
#else
        constexpr bool diagnose=false;
#endif
        const auto checkpoint=[&](const char* pass) {
            if(!diagnose)return true;
            std::printf("frontend GPU first frame: submit %s\n",pass);
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
            if(!submit(error)) {error=std::string("first-frame ")+pass+": "+error;return false;}
            std::printf("frontend GPU first frame: complete %s\n",pass);
            begin(slot);return true;
        };
        const auto msaa_checkpoint=[&](const char* pass) {
            if(!msaa_enabled || !msaa_first_frame)return true;
            std::printf("MSAA PREFLIGHT submit %s\n",pass);
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
            if(!submit(error)) {error=std::string("MSAA first-frame ")+pass+": "+error;return false;}
            std::printf("MSAA PREFLIGHT complete %s\n",pass);
            begin(slot);return true;
        };
        if (query_recording)
            cmd.reportCounter(DkCounter_TimestampPipelineTop, query_memory.getGpuAddr()+slot*query_stride);
        const auto mark_ab=[&](unsigned point) {
            if(!query_recording || !query_frames[slot].ordinal || !ab_passes)return;
            if(point)cmd.barrier(DkBarrier_Fragments,0);
            cmd.reportCounter(point?DkCounter_Timestamp:DkCounter_TimestampPipelineTop,
                query_memory.getGpuAddr()+slot*query_stride+32+point*16);
        };
        mark_ab(0);
        const auto mark_frontend=[&](unsigned point) {
            if(!frontend || !frontend_profile_passes)return;
            if(point)cmd.barrier(DkBarrier_Fragments,0);
            cmd.reportCounter(point?DkCounter_Timestamp:DkCounter_TimestampPipelineTop,
                frontend_query_memory.getGpuAddr()+slot*208+point*16);
        };
        mark_frontend(0);
        const auto base = uniforms.getGpuAddr() + uniform_allocation.offset + slot * uniform_stride;
        cmd.bindImageDescriptorSet(image_descriptors(slot), static_cast<std::uint32_t>(handles.size()+(reflection_ready?1:0)+(frontend_cube_ready?1:0)));
        cmd.bindSamplerDescriptorSet(descriptors.getGpuAddr()+sampler_offset, (reflection_ready || frontend_cube_ready) ? 3 : 2);
        cmd.barrier(DkBarrier_None, DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
        cmd.bindUniformBuffer(DkStage_Vertex,4,headlight_uniforms.getGpuAddr()+slot*256,sizeof(DrawHeadlightUniform));
        cmd.bindUniformBuffer(DkStage_Fragment,4,headlight_uniforms.getGpuAddr()+slot*256,sizeof(DrawHeadlightUniform));
        if(first_texture!=kNoHandle)cmd.bindTextures(DkStage_Fragment,2,dkMakeTextureHandle(
            static_cast<std::uint32_t>(commands->headlight_texture==kNoHandle ? first_texture : commands->headlight_texture),
            (reflection_ready || frontend_cube_ready)?2:1));
        if(!frontend_cube_ready && !reflection_ready && first_texture!=kNoHandle)
            cmd.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(static_cast<std::uint32_t>(first_texture),1));
        if(frontend_cube_ready) {
            // Both basic fragment stages declare sampler1. Define its handle
            // even for capture frames whose reflection branch is inactive.
            // This table entry is an ordinary uploaded asset, never the
            // capture target being written. Authored active bindings override
            // it after capture exactly as before.
            if(first_texture==kNoHandle){error="frontend capture has no safe uploaded texture";return false;}
            cmd.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(static_cast<std::uint32_t>(first_texture),2));
            if(commands->frontend_cube_draws.size()>frontend_cube_capacity || (!commands->race_environment && commands->frontend_cube_draws.size()!=frontend_cube_capacity)){error="frontend cube draw capacity changed";return false;}
            const auto camera=split_screen ? slot : 0;
            dk::ImageView color{frontend_cube_color[camera]},z{frontend_cube_depth};
            cmd.bindRenderTargets(&color,&z);
            cmd.setViewports(0,{{0,0,384,256,0,1}});cmd.setScissors(0,{{0,0,384,256}});
            // Clear once when replacing the entire atlas. For rolling
            // reflections preserve all faces except the ones being updated.
            const bool clear_atlas=!commands->race_environment || !cube_initialized[camera] ||
                commands->cube_face_mask==63U;
            if(clear_atlas) {
                cmd.clearColor(0,DkColorMask_RGBA,0,0,0,1);cmd.clearDepthStencil(true,1,0,0);
                cube_initialized[camera]=true;
            }
            if(!checkpoint("cube target bind/clear"))return false;
            const auto cube=frontend_cube_uniforms.getGpuAddr()+slot*(6+2*frontend_cube_capacity)*256;
            deko_cube_ranges(commands->frontend_cube_draws.size(),
                [&](std::size_t i){return commands->frontend_cube_draws[i].frontend_sprite_view;},cube_ranges);
            // Native quality3 face mask updates all six; each logical face is
            // 128-square. Atlas packing changes neither orientation nor view.
            for(unsigned face=0;face<6;++face) {
                if(!(commands->cube_face_mask & (1U<<face)))continue;
                cmd.setViewports(0,{{float((face%3)*128),float((face/3)*128),128,128,0,1}});
                cmd.setScissors(0,{{(face%3)*128,(face/3)*128,128,128}});
                if(!clear_atlas){cmd.clearColor(0,DkColorMask_RGBA,0,0,0,1);cmd.clearDepthStencil(true,1,0,0);}
                cmd.bindUniformBuffer(DkStage_Vertex,0,cube+face*256,sizeof(DrawFrameUniform));
                cmd.bindUniformBuffer(DkStage_Fragment,0,cube+face*256,sizeof(DrawFrameUniform));
                const RecordedDraw* previous=nullptr;
                std::size_t emitted=0;
                for(const auto& range:cube_ranges[face]) for(std::size_t i=range.first;i<range.second;++i) {
                    const auto& draw=commands->frontend_cube_draws[i];
                    if(diagnose && previous && (previous->program!=draw.program ||
                        bool(previous->frontend_sprite_view)!=bool(draw.frontend_sprite_view))) {
                        char pass[96];std::snprintf(pass,sizeof pass,"cube face%u %s %s",face,
                            previous->program->name,previous->frontend_sprite_view?"sprites":"solids");
                        if(!checkpoint(pass))return false;
                        previous=nullptr;
                    }
                    if(diagnose && !emitted)std::printf(
                        "frontend GPU first cube draw: face%u %s %s vertex%zu index%zu texture%zu first%u count%u\n",
                        face,draw.name.c_str(),draw.program->name,draw.vertex_resource,draw.index_resource,
                        draw.texture_resource,draw.first_index,draw.index_count);
#if defined(NFSU_FRONTEND_PREFLIGHT)
                    if(diagnose && face==0 && !emitted) {
                        const auto& vb=records.at(draw.vertex_resource).placement;
                        const auto& ib=records.at(draw.index_resource).placement;
                        const auto& resources=commands->resource_table().resources;
                        const auto& vr=resources.at(draw.vertex_resource);
                        const auto& ir=resources.at(draw.index_resource);
                        const auto instance=cube+(6+2*i)*256,material=cube+(7+2*i)*256;
                        if(vb.offset+vb.size>buffers.getSize() || ib.offset+ib.size>buffers.getSize() ||
                            vb.offset%4 || ib.offset%2 || instance%256 || material%256 ||
                            material+sizeof(DrawMaterialUniform)>frontend_cube_uniforms.getGpuAddr()+frontend_cube_uniforms.getSize() ||
                            vr.bytes>vb.size || ir.bytes>ib.size ||
                            std::memcmp(static_cast<unsigned char*>(buffers.getCpuAddr())+vb.offset,vr.data,vr.bytes) ||
                            std::memcmp(static_cast<unsigned char*>(buffers.getCpuAddr())+ib.offset,ir.data,ir.bytes)) {
                            error="first mesh GPU buffer address/copy contract failed";return false;
                        }
                        std::printf("frontend GPU bindings: vertex%llX+%llu index%llX+%llu frame%llX instance%llX material%llX\n",
                            (unsigned long long)(buffers.getGpuAddr()+vb.offset),(unsigned long long)vb.size,
                            (unsigned long long)(buffers.getGpuAddr()+ib.offset),(unsigned long long)ib.size,
                            (unsigned long long)(cube+face*256),(unsigned long long)instance,(unsigned long long)material);
                        const auto clear_probe=[&] {
                            cmd.clearColor(0,DkColorMask_RGBA,0,0,0,1);cmd.clearDepthStencil(true,1,0,0);
                        };
                        cmd.bindShaders(DkStageFlag_GraphicsMask,{&probe_vertex,&probe_constant});
                        dk::RasterizerState raster;raster.setCullMode(DkFace_None);
                        dk::ColorState color;color.setBlendEnable(0,false).setAlphaCompareOp(DkCompareOp_Always);
                        dk::ColorWriteState write;write.setMask(0,DkColorMask_RGBA);
                        dk::DepthStencilState depth;depth.setDepthTestEnable(false).setDepthWriteEnable(false);
                        cmd.bindRasterizerState(raster);cmd.bindColorState(color);cmd.bindColorWriteState(write);
                        cmd.bindDepthStencilState(depth);cmd.bindVtxAttribState(std::array<DkVtxAttribState,0>{});
                        cmd.bindVtxBufferState(std::array<DkVtxBufferState,0>{});
                        cmd.draw(DkPrimitive_Triangles,3,1,0,0);
                        if(!checkpoint("preflight procedural constant"))return false;
                        clear_probe();
                        emit_draw(cmd,draw,instance,material,nullptr,&probe_constant);
                        if(!checkpoint("preflight actual mesh constant"))return false;
                        clear_probe();
                        emit_draw(cmd,draw,instance,material,nullptr,&probe_textured);
                        if(!checkpoint("preflight actual mesh texture0"))return false;
                        clear_probe();previous=nullptr;
                    }
#endif
                    emit_draw(cmd,draw,cube+(6+2*i)*256,cube+(7+2*i)*256,
                        previous);previous=&draw;
                    if(diagnose && !emitted++) {
                        char pass[40];std::snprintf(pass,sizeof pass,"cube face%u first solid",face);
                        if(!checkpoint(pass))return false;
                        previous=nullptr;
                    }
                }
                if(diagnose) {
                    char pass[32];std::snprintf(pass,sizeof pass,"cube face%u",face);
                    if(!checkpoint(pass))return false;
                }
                mark_frontend(face+1);
            }
            cmd.barrier(DkBarrier_Fragments,DkInvalidateFlags_Image);
            cmd.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(static_cast<std::uint32_t>(handles.size()),2));
        }
        mark_ab(1);
        if ((commands->frame.options[2] & 10U) != 0) {
            if (!reflection_ready || commands->reflection_draw_count() > reflection_limit) {
                error = "reflection resources unavailable or capacity exceeded"; return false;
            }
            dk::ImageView reflection_view{reflection_color}, reflected_z{reflection_depth};
            cmd.bindRenderTargets(&reflection_view, &reflected_z);
            cmd.setViewports(0, {{0, 0, float(reflection_width), float(reflection_height), 0, 1}});
            cmd.setScissors(0, {{0, 0, reflection_width, reflection_height}});
            cmd.clearColor(0, DkColorMask_RGBA, 0, 0, 0, 1);
            cmd.clearDepthStencil(true, 1, 0, 0);
            const auto reflected_frame = reflection_uniforms.getGpuAddr() + slot*(1+2*reflection_limit)*256;
            cmd.bindUniformBuffer(DkStage_Vertex, 0, reflected_frame, sizeof(DrawFrameUniform));
            cmd.bindUniformBuffer(DkStage_Fragment, 0, reflected_frame, sizeof(DrawFrameUniform));
            const RecordedDraw* previous = nullptr;
            for (std::size_t i=0; i<commands->reflection_draw_count(); ++i) {
                const auto& draw = commands->reflection_draw(i);
                emit_draw(cmd, draw, reflected_frame+(1+2*i)*256, reflected_frame+(2+2*i)*256,
                          previous);
                previous = &draw;
            }
            cmd.barrier(DkBarrier_Fragments, DkInvalidateFlags_Image);
            if(!checkpoint("floor reflection"))return false;
        }
        mark_ab(2);
        mark_frontend(7);
        if(!msaa_checkpoint("single-sample reflections"))return false;
        if (reflection_ready) cmd.bindTextures(DkStage_Fragment, 1,
            dkMakeTextureHandle(static_cast<std::uint32_t>(handles.size()+(frontend_cube_ready?1:0)), 2));
        dk::ImageView color_view{msaa_enabled?msaa_color:deko_single_sample_color(scene_target.upscale,fxaa_enabled,scene_colors[slot],target)};
        dk::ImageView depth_view{depths[msaa_enabled?0:slot]};
        cmd.bindRenderTargets(&color_view, &depth_view);
        if(msaa_enabled) {
            dk::MultisampleState samples;
            samples.setMode(msaa_mode).setLocations();
            cmd.bindMultisampleState(samples);
            cmd.setSampleMask(0xFFFFU);
        }
        const auto view=split_screen?split_viewport(scene_target.width,scene_target.height,split_layout,unsigned(slot)):
            SplitViewport{0,0,scene_target.width,scene_target.height};
        cmd.setViewports(0,{{float(view.x),float(view.y),float(view.width),float(view.height),0,1}});
        cmd.setScissors(0,{{view.x,view.y,view.width,view.height}});
        if(deko_clear_scene_color(split_screen,unsigned(slot),scene_target.upscale||fxaa_enabled)) {
            const auto* clear=commands->clear_color;
            cmd.setScissors(0,{{0,0,scene_target.width,scene_target.height}});
            cmd.clearColor(0,DkColorMask_RGBA,clear[0]/255.0F,clear[1]/255.0F,clear[2]/255.0F,clear[3]/255.0F);
        }
        cmd.clearDepthStencil(true,1,0,0);
        cmd.setScissors(0,{{view.x,view.y,view.width,view.height}});
        if(!msaa_checkpoint("MSAA target clear"))return false;
        if(frontend&&frontend->background_quads){
            emit_overlay(slot,frontend->vertices.data(),frontend->background_quads,frontend->additive.data());
            cmd.bindImageDescriptorSet(image_descriptors(slot),static_cast<std::uint32_t>(handles.size()+(reflection_ready?1:0)+(frontend_cube_ready?1:0)));
            cmd.bindSamplerDescriptorSet(descriptors.getGpuAddr()+sampler_offset,(reflection_ready||frontend_cube_ready)?3:2);
            cmd.barrier(DkBarrier_None,DkInvalidateFlags_Shader|DkInvalidateFlags_Descriptors);
        }
        cmd.bindUniformBuffer(DkStage_Vertex, 0, base, sizeof(DrawFrameUniform));
        cmd.bindUniformBuffer(DkStage_Fragment, 0, base, sizeof(DrawFrameUniform));
        const auto light_base=frontend_light_uniforms.getGpuAddr()+slot*RecordedCommands::race_light_slots*256;
        unsigned bound_light=0;
        cmd.bindUniformBuffer(DkStage_Vertex,3,light_base,sizeof(FrontendLighting));
        for (const auto list : static_lists[slot]) cmd.callList(list);
        if(split_screen)mark_ab(8);
        // 40997E scenery/4099BA blur precede 4099C5 actors and
        // 4099D3 car nodes in the original. Keep cars, shadows and glows sharp.
        if(speed_blur_enabled && speed_blur_frame.active()) {
#if defined(NFSU_SPEED_BLUR_PROBE)
            sample_blur(0,color_view,scene_target.width,scene_target.height);
#endif
            const auto pass=[&](unsigned index,unsigned input,const dk::ImageView& output,
                                unsigned width,unsigned height,float mode,float multiplier,bool blend_on) {
                cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache|DkInvalidateFlags_Descriptors);
                const std::size_t offset=(slot*4+index)*256;
                const auto& radial=speed_blur_frame.offsets;
                const float uniform[]={1.0F/float(width),1.0F/float(height),
                    float(speed_blur_frame.alpha)/255.0F,mode,
                    radial[0]*multiplier,radial[1]*multiplier,radial[2]*multiplier,radial[3]*multiplier};
                std::memcpy(static_cast<unsigned char*>(speed_blur_uniforms.getCpuAddr())+offset,uniform,sizeof uniform);
                cmd.bindUniformBuffer(DkStage_Fragment,0,speed_blur_uniforms.getGpuAddr()+offset,sizeof uniform);
                cmd.bindRenderTargets(&output,nullptr);
                cmd.setViewports(0,{{0,0,float(width),float(height),0,1}});
                cmd.setScissors(0,{{0,0,width,height}});
                const auto* fragment=index==0 ? &speed_blur_reduce :
                    (index==3 ? &speed_blur_copy : &speed_blur_fragment);
                cmd.bindShaders(DkStageFlag_GraphicsMask,{&speed_blur_vertex,fragment});
                cmd.bindImageDescriptorSet(speed_blur_descriptors.getGpuAddr(),4);
                cmd.bindSamplerDescriptorSet(speed_blur_descriptors.getGpuAddr()+4*kDrawDescriptorBytes,1);
                cmd.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(input,0));
                dk::RasterizerState raster;raster.setCullMode(DkFace_None);
                dk::ColorState color;color.setBlendEnable(0,blend_on).setAlphaCompareOp(DkCompareOp_Always);
                dk::ColorWriteState write;write.setMask(0,DkColorMask_RGBA);
                dk::DepthStencilState depth;depth.setDepthTestEnable(false).setDepthWriteEnable(false);
                // Original 40CD40 sets D3DRS_BLENDFACTOR; 40D6E0 uses
                // BLENDFACTOR/INVBLENDFACTOR for RGBA. Keep image alpha intact.
                const float factor=float(speed_blur_frame.alpha)/255.F;
                cmd.setBlendConst(factor,factor,factor,factor);
                dk::BlendState blend;blend.setFactors(DkBlendFactor_ConstColor,DkBlendFactor_InvConstColor,
                                                     DkBlendFactor_ConstColor,DkBlendFactor_InvConstColor);
                cmd.bindRasterizerState(raster);cmd.bindColorState(color);cmd.bindColorWriteState(write);
                cmd.bindDepthStencilState(depth);cmd.bindBlendStates(0,{blend});
                cmd.bindVtxAttribState(std::array<DkVtxAttribState,0>{});
                cmd.draw(DkPrimitive_Triangles,3,1,0,0);
#if defined(NFSU_SPEED_BLUR_PROBE)
                sample_blur(index+1,output,width,height);
#endif
            };
            dk::ImageView a{speed_blur_colors[0]},b{speed_blur_colors[1]};
            const unsigned w=scene_target.width/2,h=scene_target.height/2;
            pass(0,static_cast<unsigned>(slot),a,w,h,0,0,false);
            pass(1,2,b,w,h,1,1,false);
            pass(2,3,a,w,h,1,4,false);
            pass(3,2,color_view,scene_target.width,scene_target.height,2,0,true);
#if defined(NFSU_SPEED_BLUR_PROBE)
            if(speed_blur_probe_enabled&&!speed_blur_probe_recorded&&speed_blur_frame.alpha>=240) {
                speed_blur_probe_recorded=true;speed_blur_probe_slot=int(slot);
                speed_blur_probe_frame=speed_blur_frame;
            }
#endif
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache|DkInvalidateFlags_Descriptors);
            cmd.bindRenderTargets(&color_view,&depth_view);
            cmd.bindImageDescriptorSet(image_descriptors(slot),static_cast<std::uint32_t>(handles.size()+(reflection_ready?1:0)+(frontend_cube_ready?1:0)));
            cmd.bindSamplerDescriptorSet(descriptors.getGpuAddr()+sampler_offset,(reflection_ready||frontend_cube_ready)?3:2);
            cmd.bindUniformBuffer(DkStage_Vertex,0,base,sizeof(DrawFrameUniform));
            cmd.bindUniformBuffer(DkStage_Fragment,0,base,sizeof(DrawFrameUniform));
            if(reflection_ready)cmd.bindTextures(DkStage_Fragment,1,
                dkMakeTextureHandle(static_cast<std::uint32_t>(handles.size()+(frontend_cube_ready?1:0)),2));
        }
        const auto first_dynamic = package ? commands->static_track_draw_count() : 0;
        const RecordedDraw* previous_dynamic = nullptr;
        dk::Shader* previous_stage=nullptr;
        bool environment_is_car = false;
        const auto dynamic_count = commands->draw_count() - first_dynamic;
        const auto submission_count = package ? dynamic_submission_order.size() : dynamic_count;
        for (std::size_t order = 0; order < submission_count; ++order) {
            const auto submitted_index = package ? dynamic_submission_order[order] : order;
            if (submitted_index >= dynamic_count) continue;
            const auto i = first_dynamic + submitted_index;
            const auto index = i - first_dynamic;
            if(frontend && frontend_profile_passes) {
                if(i==frontend_car_begin)mark_frontend(10);
                if(i==frontend_car_end)mark_frontend(11);
            }
            const auto view = commands->draw_view(i);
            if(!view.submit)continue;
            if(commands->frontend_car_only && std::strcmp(view.definition.program->name,"frontend_car_textured"))continue;
            // Zero source alpha contributes no RGB, alpha or depth under
            // this validated additive state. Keep original uniform indices
            // and the last emitted draw for fixed-state reuse.
            // History lights are emitted once in the later streak pass.
            // Direct exhaust (marker 6) stays in this main scene pass.
            if(streaks_enabled && view.material.alpha[3]==5.0F)continue;
            // A song card or pause overlay does not change the underlying scene.
            if(commands->frontend_light_enabled && frontend_glow_no_output(view,commands->frame))continue;
            if(!commands->frontend_light_enabled && race_effect_no_output(view))continue;
            if(commands->race_environment && bound_light!=view.definition.race_light_slot) {
                bound_light=view.definition.race_light_slot;
                if(bound_light>=RecordedCommands::race_light_slots){error="invalid race light slot";return false;}
                cmd.bindUniformBuffer(DkStage_Vertex,3,light_base+bound_light*256,sizeof(FrontendLighting));
            }
            if(diagnose && previous_dynamic &&
                previous_dynamic->program!=view.definition.program) {
                if(!checkpoint(previous_dynamic->program->name))return false;
                previous_dynamic=nullptr;
                environment_is_car=false;
            }
            if(frontend_cube_ready && reflection_ready) {
                const bool car=std::strcmp(view.definition.program->name,"frontend_car_textured")==0 ||
                    std::strcmp(view.definition.program->name,"car_shaded_textured")==0 ||
                    std::strcmp(view.definition.program->name,"car_shaded_linear_textured")==0;
                if(!previous_dynamic || car != environment_is_car) {
                    cmd.bindTextures(DkStage_Fragment,1,dkMakeTextureHandle(
                        static_cast<std::uint32_t>(handles.size()+(car?0:1)),2));
                    environment_is_car=car;
                }
            }
            // One fenced recording slot is available per frame. Prefer the already
            // priced water batch if both effects are dense in the same frame.
            const bool dense_smoke=water_ready && smoke_layer_ready && !heavy_water && &view.definition==smoke_draw &&
                dense_vehicle_smoke(view.definition);
            if(((heavy_water && &view.definition==water_draw) || dense_smoke) &&
               !view.definition.pipeline.depth_write &&
               view.definition.pipeline.depth_test==sm::CompareOp::less_equal &&
               view.definition.pipeline.blend_dst==sm::BlendFactor::one_minus_src_alpha &&
               view.definition.pipeline.blend_src==sm::BlendFactor::src_alpha &&
               particle_flat_enabled(view.definition,race_particle_zero_alpha_shader(view.definition))) {
                const auto record=[&] {
                    return record_water_pass(view.definition,slot,base,base+(1+2*index)*256,
                                             base+(2+2*index)*256,color_view,depth_view);
                };
                if (try_submit_water_pass(diagnostics->allocating_water,diagnostics->water_allocation_failed,record,
                                          [&](DkCmdList list){cmd.callList(list);})) {
                    previous_dynamic=nullptr;
                    continue;
                }
                // The main buffer has seen no auxiliary commands. Its cached
                // bindings and the native water list are valid for this draw.
                water_accumulating=false;
                water_ready=false;
                heavy_water=false;
            }
            // Consecutive car_textured draws can use different fragment stages.
            // Invalidate cached bindings at both boundaries, even on the same mesh.
            dk::Shader* stage=nullptr;
            if(frontend && room_ready && commands->frontend_light_enabled &&
               !commands->race_environment && commands->frame.options[3]==0) {
                if(frontend_room_fast(view,commands->frame))stage=&room_shader;
                else if(frontend_sprite_fast(view,commands->frame))stage=&frontend_sprite;
                else if(!std::strcmp(view.definition.program->name,"frontend_car_textured"))
                    stage=&frontend_body;
            } else if(race_stages_ready && commands->race_environment &&
                      commands->frame.options[3]==0 && (commands->frame.options[2]&32U)) {
                const auto* name=view.definition.program->name;
                const float lamp=view.material.alpha[3];
                if((lamp==0 || lamp==1 || lamp==2 || lamp==3) &&
                   (!std::strcmp(name,"car_shaded_textured") ||
                    !std::strcmp(name,"car_shaded_linear_textured")))stage=&race_body;
                else stage=glow_stage(view);
            }
            emit_draw(cmd, view.definition, base+(1+2*index)*256,
                      base+(2+2*index)*256,
                      previous_stage==stage?previous_dynamic:nullptr,stage,&view.definition==water_draw);
            previous_stage=stage;
            previous_dynamic = &view.definition;
        }
        cmd.barrier(DkBarrier_Fragments, 0);
        if(frontend && frontend_profile_passes && frontend_car_end==commands->draw_count())mark_frontend(11);
        // The preceding fragment barrier already completes the sprite pass.
        // This opt-in report reuses it; the normal path adds no GPU command.
        if(frontend && frontend_profile_passes)
            cmd.reportCounter(DkCounter_Timestamp,frontend_query_memory.getGpuAddr()+slot*208+12*16);
        if(!checkpoint(previous_dynamic?previous_dynamic->program->name:"main scene"))return false;
        mark_ab(3);
        if(!msaa_checkpoint("MSAA scene draw"))return false;
        if(msaa_enabled) {
            // Resolve at the original scene resolution, then use the same
            // linear upscale as the baseline. HUD is never multisampled.
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
            dk::ImageView resolved_view{scene_target.upscale?scene_colors[slot]:target};
            cmd.resolveImage(color_view,resolved_view);
            if(!msaa_checkpoint("MSAA resolve"))return false;
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
            cmd.bindMultisampleState(dk::MultisampleState{});
            if(!scene_target.upscale)cmd.bindRenderTargets(&resolved_view,nullptr);
        }
        if(streaks_enabled) {
            // One ordered GPU queue owns this persistent image across both
            // swap slots. Barriers separate sample, render and next-frame use.
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
            dk::ImageView history{streak_color};
            cmd.bindRenderTargets(&history,nullptr);
            if(!streaks_initialized) {
                cmd.setScissors(0,{{0,0,scene_target.width,scene_target.height}});
                cmd.clearColor(0,DkColorMask_RGBA,0,0,0,0);
                streaks_initialized=true;
            }
            // Each half fades, depth-tests and copies only its own history.
            // The copy shader addresses the shared image by framebuffer pixel.
            cmd.setViewports(0,{{float(view.x),float(view.y),float(view.width),float(view.height),0,1}});
            cmd.setScissors(0,{{view.x,view.y,view.width,view.height}});
            const auto fullscreen=[&](dk::Shader& fragment,bool fading) {
                cmd.bindShaders(DkStageFlag_GraphicsMask,{&streak_vertex,&fragment});
                dk::RasterizerState raster;raster.setCullMode(DkFace_None);
                dk::ColorState color;color.setBlendEnable(0,true).setAlphaCompareOp(DkCompareOp_Always);
                dk::ColorWriteState write;write.setMask(0,DkColorMask_RGB);
                dk::BlendState blend;blend.setFactors(fading?DkBlendFactor_Zero:DkBlendFactor_One,
                    fading?DkBlendFactor_SrcColor:DkBlendFactor_One,DkBlendFactor_Zero,DkBlendFactor_One);
                dk::DepthStencilState depth;depth.setDepthTestEnable(false).setDepthWriteEnable(false);
                cmd.bindRasterizerState(raster);cmd.bindColorState(color);cmd.bindColorWriteState(write);
                cmd.bindBlendStates(0,blend);cmd.bindDepthStencilState(depth);
                cmd.bindVtxAttribState(std::array<DkVtxAttribState,0>{});
                cmd.draw(DkPrimitive_Triangles,3,1,0,0);
            };
            // Paused views still composite the last trail, but do not
            // age it or repeatedly inject the stationary lights.
            if(!light_history.frozen) {
                fullscreen(streak_fade_fragment,true);
                cmd.barrier(DkBarrier_Fragments,0);
                // Test new lights against this frame's scene depth. Old history
                // remains in screen space, as in the original persistent target.
                cmd.bindRenderTargets(&history,&depth_view);
                cmd.bindImageDescriptorSet(image_descriptors(slot),static_cast<std::uint32_t>(handles.size()+(reflection_ready?1:0)+(frontend_cube_ready?1:0)));
                cmd.bindSamplerDescriptorSet(descriptors.getGpuAddr()+sampler_offset,(reflection_ready||frontend_cube_ready)?3:2);
                const RecordedDraw* previous_light=nullptr;
                dk::Shader* previous_glow=nullptr;
                for(const auto i:light_history.draws) {
                    const auto view=commands->draw_view(i);
                    auto* lamp=glow_stage(view);
                    const auto index=i-first_dynamic;
                    emit_draw(cmd,view.definition,base+(1+2*index)*256,base+(2+2*index)*256,
                        previous_glow==lamp?previous_light:nullptr,lamp);
                    previous_glow=lamp;
                    previous_light=&view.definition;
                }
            }
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache|DkInvalidateFlags_Descriptors);
            cmd.bindRenderTargets(&color_view,nullptr);
            cmd.bindImageDescriptorSet(streak_descriptors.getGpuAddr(),1);
            cmd.bindSamplerDescriptorSet(streak_descriptors.getGpuAddr()+kDrawDescriptorBytes,1);
            cmd.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(0,0));
            fullscreen(streak_copy_fragment,false);
        }
        mark_ab(4);
        if(fxaa_enabled) {
            // Complete scene writes before sampling. Every slot has distinct
            // input/output images; its fence protects descriptors and contents.
            cmd.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache|DkInvalidateFlags_Descriptors);
            dk::ImageView aa_view{scene_target.upscale?fxaa_colors[slot]:target};
            cmd.bindRenderTargets(&aa_view,nullptr);
            cmd.setViewports(0,{{0,0,float(scene_target.width),float(scene_target.height),0,1}});
            cmd.setScissors(0,{{0,0,scene_target.width,scene_target.height}});
            cmd.bindShaders(DkStageFlag_GraphicsMask,{&fxaa_vertex,&fxaa_fragment});
            cmd.bindImageDescriptorSet(fxaa_descriptors.getGpuAddr(),2);
            cmd.bindSamplerDescriptorSet(fxaa_descriptors.getGpuAddr()+2*kDrawDescriptorBytes,1);
            cmd.bindTextures(DkStage_Fragment,0,dkMakeTextureHandle(static_cast<std::uint32_t>(slot),0));
            dk::RasterizerState raster;raster.setCullMode(DkFace_None);
            dk::ColorState color;color.setBlendEnable(0,false).setAlphaCompareOp(DkCompareOp_Always);
            dk::ColorWriteState write;write.setMask(0,DkColorMask_RGBA);
            dk::DepthStencilState depth;depth.setDepthTestEnable(false).setDepthWriteEnable(false);
            cmd.bindRasterizerState(raster);cmd.bindColorState(color);cmd.bindColorWriteState(write);
            cmd.bindDepthStencilState(depth);cmd.bindVtxAttribState(std::array<DkVtxAttribState,0>{});
            cmd.draw(DkPrimitive_Triangles,3,1,0,0);
        }
        mark_ab(5);
        if (scene_target.upscale) {
            // Complete rendering before the 2D engine reads this slot. The
            // second full barrier includes its work in the timestamp span
            // and makes the native-size image ready for presentation/HUD.
            cmd.barrier(DkBarrier_Full, DkInvalidateFlags_L2Cache);
            dk::ImageView present_view{target};
            dk::ImageView filtered_view{fxaa_enabled?fxaa_colors[slot]:scene_colors[slot]};
            const auto output=split_screen?split_viewport(commands->width,commands->height,split_layout,unsigned(slot)):
                SplitViewport{0,0,commands->width,commands->height};
            cmd.blitImage(filtered_view, {view.x,view.y,0,view.width,view.height,1},
                          present_view, {output.x,output.y,0,output.width,output.height,1},
                          DkBlitFlag_FilterLinear);
            cmd.barrier(DkBarrier_Full, DkInvalidateFlags_L2Cache);
            // The HUD is native 1280x720 artwork. Draw it on the presentation
            // image after the linear scene upscale, with no scene depth.
            cmd.bindRenderTargets(&present_view, nullptr);
            cmd.setViewports(0, {{float(output.x),float(output.y),float(output.width),float(output.height),0,1}});
            cmd.setScissors(0, {{output.x,output.y,output.width,output.height}});
        }
        mark_ab(6);
        mark_frontend(8);
        if(!msaa_checkpoint("single-sample upscale"))return false;
        if (hud) emit_overlay(slot,hud->vertices.data(),hud->quads,nullptr,hud->lap_first_quad);
        if(shared_ui&&!shared_ui->additive.empty()) {
            cmd.setViewports(0,{{0,0,source_width(),source_height(),0,1}});
            cmd.setScissors(0,{{0,0,commands->width,commands->height}});
            emit_overlay(slot,shared_ui->vertices.data(),shared_ui->additive.size(),
                         shared_ui->additive.data(),kRaceHudMaxQuads,hud?hud->quads:0);
        }
        if(frontend){const auto first=frontend->background_quads;
            emit_overlay(slot,frontend->vertices.data()+first*4,frontend->additive.size()-first,
                         frontend->additive.data()+first,kRaceHudMaxQuads,first+(hud?hud->quads:0));
        }
        if(!checkpoint("UI overlay"))return false;
        if(!msaa_checkpoint("single-sample HUD"))return false;
        msaa_first_frame=false;
        mark_ab(7);
        mark_frontend(9);
        if(diagnose)frontend_first_frame=false;
        cmd.barrier(DkBarrier_Fragments, 0);
        if (query_recording)
            cmd.reportCounter(DkCounter_Timestamp, query_memory.getGpuAddr()+slot*query_stride+16);
        return true;
    }

    bool present_split(const DekoRenderer::SplitViewSource& next,std::string& error,DekoSplitTiming* timing,const FrontendUiFrame* shared_ui) {
        if(timing)*timing={};
        if(!split_screen||!swapchain||!healthy(error)) {
            if(error.empty())error="split-screen renderer is not open";
            return false;
        }
        // A single fence covers both views. Each uses its own existing slot
        // for uniforms, descriptors, HUD vertices and GPU commands.
        auto stage=timing?armGetSystemTick():0;
        for(unsigned i=0;i<frame_in_flight.size();++i)if(frame_in_flight[i]){
            if(frame_fences[i].wait()!=DkResult_Success){error="split-screen frame fence failed";return false;}
            frame_in_flight[i]=false;
        }
        if(timing) {
            timing->fence_ms=elapsed_ms(stage);
            if(split_query_pending)for(unsigned player=0;player<2;++player) {
                const auto* words=static_cast<const std::uint64_t*>(query_memory.getCpuAddr())+player*(query_stride/8);
                auto& view=timing->views[player];
                const auto delta=[&](unsigned from,unsigned to){
                    return words[from]&&words[to]>=words[from]?
                        dkTimestampToNs(words[to]-words[from])/1000000.0:-1.;
                };
                view.gpu_ms=delta(1,3);view.reflections_gpu_ms=delta(7,9);
                view.world_gpu_ms=delta(9,21);view.dynamic_gpu_ms=delta(21,11);
                view.upscale_gpu_ms=delta(15,17);view.hud_gpu_ms=delta(17,19);
            }
            stage=armGetSystemTick();
        }
        split_query_pending=false;
        const int image=queue.acquireImage(swapchain);
        if(timing)timing->acquire_ms=elapsed_ms(stage);
        if(!healthy(error)||image<0||image>=2) {
            if(error.empty())error="split-screen swapchain acquisition failed";
            return false;
        }
        for(unsigned player=0;player<2;++player) {
            const RecordedCommands* view=nullptr;
            const RaceHudFrame* hud=nullptr;
            stage=timing?armGetSystemTick():0;
            if(!next(player,view,hud,error))return false;
            if(timing)timing->views[player].source_ms=elapsed_ms(stage);
            if(!view||!hud){error="split-screen frame missing a view or HUD";return false;}
            auto* measured=timing?&timing->views[player]:nullptr;
            stage=timing?armGetSystemTick():0;
            if(!update(*view,error,nullptr))return false;
            if(measured){measured->validate_ms=elapsed_ms(stage);stage=armGetSystemTick();}
            if(!write_uniforms(*view,player,error))return false;
            if(measured){measured->uniforms_ms=elapsed_ms(stage);stage=armGetSystemTick();}
            query_recording=profile_enabled&&timing;
            if(query_recording) {
                std::memset(static_cast<unsigned char*>(query_memory.getCpuAddr())+player*query_stride,0,query_stride);
                query_frames[player].ordinal=1;ab_passes=true;
            }
            // Submit the full-screen UI once, after P2, with its own region
            // of slot 1. P1 and P2 may still be reading their HUD vertices.
            const auto* overlay=player==1?shared_ui:nullptr;
            if(overlay&&(overlay->background_quads||overlay->vertices.size()!=4*overlay->additive.size()||
                         overlay->additive.size()+hud->quads>overlay_capacity)) {
                error="shared two-player overlay exceeds its vertex allocation";return false;
            }
            if(!record_frame(colors[image],player,hud,error,nullptr,overlay))return false;
            const auto list=cmd.finishList();
            if(measured){measured->record_ms=elapsed_ms(stage);stage=armGetSystemTick();}
            if(!healthy(error))return false;
            // finishList's control records belong to cmd until its next clear.
            queue.submitCommands(list);
            if(measured)measured->submit_ms=elapsed_ms(stage);
        }
        split_query_pending=query_recording;
        query_recording=false;
        stage=timing?armGetSystemTick():0;
        queue.signalFence(frame_fences[image]);
        queue.presentImage(swapchain,image);
        frame_in_flight[image]=true;
        if(timing)timing->queue_ms=elapsed_ms(stage);
        ++fence_number;
        return healthy(error);
    }

    bool present(std::string& error, DekoPresentTiming* timing,
                 const DekoSceneFrame* scene_frame, const RaceHudFrame* hud_frame,
                 const FrontendUiFrame* frontend=nullptr,bool loading_only=false) {
        if (timing) *timing = {};
        if (!swapchain || !healthy(error)) {
            if (error.empty()) error = "deko3d renderer is not open";
            return false;
        }
        auto stage = timing ? armGetSystemTick() : 0;
        if(!trace("present.acquire.before",error))return false;
        const int slot = queue.acquireImage(swapchain);
        if(!trace("present.acquire.after",error))return false;
        if (!healthy(error) || slot < 0 || slot >= 2) {
            if (error.empty()) error = "deko3d swapchain image acquisition failed";
            return false;
        }
        if (timing) timing->acquire_ms = elapsed_ms(stage);
        stage = timing ? armGetSystemTick() : 0;
        if (frame_in_flight[slot]) {
            if(!trace("present.fence.before",error))return false;
            const auto result = frame_fences[slot].wait();
            if(!trace("present.fence.after",error))return false;
            if (result != DkResult_Success) {
                error = "deko3d frame fence wait failed: " + std::to_string(static_cast<unsigned>(result));
                return false;
            }
            frame_in_flight[slot] = false;
#if defined(NFSU_SPEED_BLUR_PROBE)
            consume_blur_probe(slot);
#endif
            if (profile_enabled) consume_query(slot);
            consume_frontend_query(slot);
        }
        if (timing) timing->fence_wait_ms = elapsed_ms(stage);
        query_recording=profile_enabled && (!frontend || scene_frame) && (!scene_frame || scene_frame->sample);
        if (query_recording) {
            auto* report = static_cast<unsigned char*>(query_memory.getCpuAddr()) + slot*query_stride;
            std::memset(report, 0, query_stride);
            query_frames[slot] = scene_frame ? *scene_frame : DekoSceneFrame{};
            query_generations[slot] = profile_generation;
        }
        if(!loading_only && frontend && frontend_profile_passes)
            std::memset(static_cast<unsigned char*>(frontend_query_memory.getCpuAddr())+slot*208,0,208);
        stage = timing ? armGetSystemTick() : 0;
        if(!loading_only && !write_uniforms(*commands, slot,error))return false;
        if (timing) timing->uniform_write_ms = elapsed_ms(stage);
        stage = timing ? armGetSystemTick() : 0;
        if(!trace("present.record.before",error))return false;
        if(loading_only) {
            // PC_Loading covers every pixel. Draw it at output resolution
            // without reading live draw views or touching effect history.
            begin(slot);
            dk::ImageView output{colors[slot]};
            cmd.bindRenderTargets(&output,nullptr);
            const auto w=scene_target.output_width,h=scene_target.output_height;
            cmd.setViewports(0,{{0,0,float(w),float(h),0,1}});
            cmd.setScissors(0,{{0,0,w,h}});
            cmd.clearColor(0,DkColorMask_RGBA,0,0,0,1);
            emit_overlay(slot,frontend->vertices.data(),frontend->additive.size(),frontend->additive.data());
            cmd.barrier(DkBarrier_Fragments,0);
        } else if (!record_frame(colors[slot],slot,hud_frame,error,frontend)) return false;
        if(!trace("present.record.after",error))return false;
        if (timing) timing->record_ms = elapsed_ms(stage);
        stage = timing ? armGetSystemTick() : 0;
        const auto list = cmd.finishList();
        if (!healthy(error)) return false;
        if (timing) timing->finish_ms = elapsed_ms(stage);
        stage = timing ? armGetSystemTick() : 0;
        if(!trace("present.submit.before",error))return false;
        queue.submitCommands(list);
        if(!trace("present.submit.after",error))return false;
        queue.signalFence(frame_fences[slot]);
        if(!trace("present.queue.before",error))return false;
        queue.presentImage(swapchain, slot);
        if(!trace("present.queue.after",error))return false;
        frame_in_flight[slot] = true;
        query_pending[slot] = query_recording;
        frontend_query_pending[slot]=!loading_only && frontend && frontend_profile_passes;
        ++fence_number;
        if (timing) timing->submit_ms = elapsed_ms(stage);
        startup_journal=nullptr;
        return healthy(error);
    }

    bool capture(std::vector<unsigned char>& rgba, double& render_ms,
                 double& readback_ms, std::string& error,
                 const RaceHudFrame* hud_frame) {
        rgba.clear(); render_ms = readback_ms = 0;
        if (!commands || !queue || !cmd || swapchain || !healthy(error)) {
            if (error.empty()) error = "capture requires an open offscreen renderer";
            return false;
        }
        const std::uint32_t pitch = commands->width * 4;
        const std::size_t bytes = std::size_t{pitch} * commands->height;
        constexpr std::size_t guard = 32;
        if (!readback && !block(bytes + 2*guard,
                DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached,
                "frame readback", readback, error)) return false;
        auto* data = static_cast<unsigned char*>(readback.getCpuAddr());
        std::memset(data, 0xCD, bytes + 2*guard);
        const auto render_start = armGetSystemTick();
        query_recording=profile_enabled;
        if (!record_frame(colors[0],0,hud_frame,error)) return false;
        if (!submit(error)) return false;
        render_ms = armTicksToNs(armGetSystemTick() - render_start) / 1000000.0;
        const auto copy_start = armGetSystemTick();
        begin();
        cmd.barrier(DkBarrier_Full, DkInvalidateFlags_L2Cache);
        dk::ImageView view{colors[0]};
        // deko3d uses rowLength as a BYTE pitch. Depth 1 needs no layer
        // stride. No flipping or swizzling is done by the comparison.
        cmd.copyImageToBuffer(view, {0, 0, 0, commands->width, commands->height, 1},
                              {readback.getGpuAddr() + guard, pitch, 0});
        cmd.barrier(DkBarrier_Full, DkInvalidateFlags_L2Cache);
        if (!submit(error)) return false;
        readback_ms = armTicksToNs(armGetSystemTick() - copy_start) / 1000000.0;
        for (std::size_t i = 0; i < guard; ++i) {
            if (data[i] != 0xCD || data[guard+bytes+i] != 0xCD) {
                error = "GPU readback overwrote a guard region"; return false;
            }
        }
        rgba.assign(data + guard, data + guard + bytes);
        return healthy(error);
    }

    bool replace_frontend(const RecordedCommands& source,std::size_t capacity,std::string& error) {
        if(!commands || commands->race_environment || source.race_environment || package ||
           source.package_identity() || !swapchain || !hud_enabled ||
           source.width!=commands->width || source.height!=commands->height ||
           source.texture_alias_count()) {
            error="frontend replacement needs compatible resident menu targets";return false;
        }
        DrawExecutionPlan plan;
        if(!plan_draw_execution(source,plan,error))return false;
        queue.waitIdle();cmd.clear();
        // A drained queue cannot reference the command allocations below.
        cmd=nullptr;
        if(!ledger.release_all(handles,fence_number,error))return false;
        ledger.retire(fence_number<1?1:fence_number);
        if(uniform_live) {
            if(uniform_arena.release(uniform_allocation.handle)!=ArenaRefusal::none) {
                error="frontend replacement uniform retirement failed";return false;
            }
            uniform_live=false;
        }
        const auto stats=ledger.stats();
        if(stats.resident||stats.releasing||stats.staged||stats.lost_placements) {
            error="frontend replacement has outstanding uploads";return false;
        }
        auto retire=[&](dk::MemBlock& memory) {
            return !memory||release_completed_block(memory,"frontend scene",error);
        };
        for(auto* memory:{&buffers,&images,&staging,&uniforms,&descriptors,&streamed_memory,
             &command_memory[0],&command_memory[1],&reflection_uniforms,
             &reflected_color_memory,&reflected_depth_memory,&frontend_cube_uniforms,
             &cube_color_memory,&cube_depth_memory,&frontend_light_uniforms,&headlight_uniforms})
            if(!retire(*memory))return false;
        ledger=UploadLedger{};handles.clear();records.clear();textures.clear();
        uploaded={};first_texture=kNoHandle;commands=nullptr;
        frame_in_flight.fill(false);frontend_query_pending.fill(false);
        reflection_ready=false;frontend_cube_ready=false;cube_initialized.fill(false);frontend_first_frame=true;
        frontend_profile_samples=0;
        if(!open(source,error,true,capacity,false,true,false,scene_target.height,nullptr,true))return false;
        frontend_car_begin=0;
        while(frontend_car_begin<source.draw_count() &&
              std::strcmp(source.draw_view(frontend_car_begin).definition.program->name,"frontend_car_textured"))++frontend_car_begin;
        frontend_car_end=frontend_car_begin;
        while(frontend_car_end<source.draw_count() &&
              !std::strcmp(source.draw_view(frontend_car_end).definition.program->name,"frontend_car_textured"))++frontend_car_end;
        std::puts("MENU SCENE replaced uploads; device, swapchain, display and HUD retained");
        return true;
    }

    bool shutdown(std::string& error) {
        if (shut_down) return true;
        shut_down = true;
        if (queue) queue.waitIdle();
#if defined(NFSU_SPEED_BLUR_PROBE)
        if(speed_blur_probe_slot>=0)consume_blur_probe(std::size_t(speed_blur_probe_slot));
#endif
        if (profile_enabled) for (std::size_t slot = 0; slot < query_pending.size(); ++slot) {
            if (!query_pending[slot]) continue;
            const auto result = frame_fences[slot].wait();
            if (result != DkResult_Success) {
                ++gpu_profile.dropped;
                query_pending[slot] = false;
            } else consume_query(slot);
        }
        // waitIdle completes every submitted use, including presentation.
        bool ok = ledger.release_all(handles, fence_number, error);
        ledger.retire(fence_number < 1 ? 1 : fence_number);
        for (const auto& a : padded_staging) {
            if (staging_arena.release(a.handle) != ArenaRefusal::none) {
                error = "padded staging release failed"; ok = false;
            }
        }
        padded_staging.clear();
        if (uniform_live) {
            const auto result = uniform_arena.release(uniform_allocation.handle);
            if (result != ArenaRefusal::none) { error = "draw uniform release failed"; ok = false; }
            uniform_live = false;
        }
        const auto stats = ledger.stats();
        if (stats.resident || stats.releasing || stats.staged || stats.lost_placements) {
            error = "deko3d upload ledger has unreclaimed or lost placements"; ok = false;
        }
        handles.clear();
        return ok;
    }
};

DekoRenderer::DekoRenderer() : impl_(std::make_unique<Impl>()) {}
DekoRenderer::~DekoRenderer() {
    try { std::string ignored; impl_->shutdown(ignored); }
    catch (...) { if (impl_->queue) impl_->queue.waitIdle(); }
}
bool DekoRenderer::open(const RecordedCommands& commands, std::string& error, bool presentation,
                        std::size_t draw_capacity, bool profile_frame, bool opaque_first,
                        bool sky_with_opaque, std::uint32_t scene_height,
                        const RaceHudAtlas* hud_atlas) {
    error.clear();
    try { return impl_->open(commands, error, presentation, draw_capacity, profile_frame,
                             opaque_first, sky_with_opaque, scene_height, hud_atlas); }
    catch (const std::bad_alloc&) { error = "not enough memory for deko3d renderer"; return false; }
}
// Called only after shutdown drained the old queue, including on a 720p
// retry. A paused trail belongs to its device. Carry just that image and
// its owner, counting it against the new budget until the blit completes.
bool DekoRenderer::reset_target(std::string& error) {
    auto next=std::make_unique<Impl>();
    next->streaks_requested=impl_->streaks_requested;
    next->speed_blur_frame=impl_->speed_blur_frame;
    const bool frozen=impl_->light_history.frozen && impl_->streaks_initialized;
    if(frozen || impl_->previous_streak) {
        dk::MemBlock memory=frozen?impl_->streak_memory:impl_->previous_streak;
        const auto owner=std::find_if(impl_->blocks.begin(),impl_->blocks.end(),[&](const auto& block) {
            return static_cast<DkMemBlock>(block)==static_cast<DkMemBlock>(memory);
        });
        if(owner==impl_->blocks.end()) {error="paused history owner missing";return false;}
        next->blocks.push_back(std::move(*owner));
        next->previous_streak=memory;
        next->previous_color=frozen?impl_->streak_color:impl_->previous_color;
        next->previous_target=frozen?impl_->scene_target:impl_->previous_target;
        next->gpu_bytes=next->gpu_peak_bytes=memory.getSize();
        next->diagnostics=std::move(impl_->diagnostics);
        next->device=std::move(impl_->device);
        if(impl_->high_resolution_refused)*next->diagnostics={};
    }
    impl_=std::move(next);
    return true;
}
bool DekoRenderer::open_race_target(const RecordedCommands& commands, std::string& error,
                                   std::size_t capacity, bool profile_frame, bool sky_with_opaque,
                                   std::uint32_t& scene_height, const RaceHudAtlas* atlas, bool split_screen,
                                   const FrontendUiAtlas* pause_atlas, bool request_blur) {
    impl_->split_screen=split_screen;
    impl_->speed_blur_requested=request_blur;
    if (open(commands,error,true,capacity,profile_frame,true,sky_with_opaque,scene_height,atlas)) {
        if (scene_height!=1080 || !pause_atlas || impl_->replacement_overlay_fits(*pause_atlas)) {
            if(!impl_->restore_paused_history(error))return false;
            impl_->prepare_optional_water_pass(pause_atlas);
            return impl_->healthy(error);
        }
        impl_->high_resolution_refused=true;
        error="Not enough GPU memory for the race pause and results atlas";
    }
    if (scene_height != 1080 || !impl_->high_resolution_refused) return false;
    std::printf("RACE_RESOLUTION_FALLBACK requested=1080 actual=720 reason=%s\n",error.c_str());
    if (!impl_->shutdown(error)) return false;
    if(!reset_target(error))return false;
    impl_->split_screen=split_screen;
    impl_->speed_blur_requested=request_blur;
    scene_height=720;
    if (!open(commands,error,true,capacity,profile_frame,true,sky_with_opaque,scene_height,atlas)) return false;
    if(!impl_->restore_paused_history(error))return false;
    impl_->prepare_optional_water_pass(pause_atlas);
    return impl_->healthy(error);
}
bool DekoRenderer::present_split(const SplitViewSource& next,std::string& error,SplitLayout layout,DekoSplitTiming* timing,const FrontendUiFrame* shared_ui) {
    impl_->split_layout=layout;
    return impl_->present_split(next,error,timing,shared_ui);
}
bool DekoRenderer::open_frontend(const RecordedCommands& commands,const FrontendUiAtlas& atlas,std::string& error,std::uint32_t scene_height,bool profile_passes,StartupJournal* startup_journal,std::size_t draw_capacity) {
    impl_->startup_journal=startup_journal;
    if(!open(commands,error,true,draw_capacity,false,true,false,scene_height))return false;
    if(!impl_->shader("frontend_room.frag",DkStage_Fragment,impl_->room_shader,error) ||
       !impl_->shader("frontend_body.frag",DkStage_Fragment,impl_->frontend_body,error) ||
       !impl_->shader("frontend_sprite.frag",DkStage_Fragment,impl_->frontend_sprite,error)) {
        const auto failure=error;std::string cleanup;close(cleanup);error=failure;return false;
    }
    impl_->room_ready=true;
    impl_->frontend_profile_passes=profile_passes;
    if(profile_passes) {
        auto& begin=impl_->frontend_car_begin;auto& end=impl_->frontend_car_end;
        begin=0;
        while(begin<commands.draw_count() && std::strcmp(commands.draw_view(begin).definition.program->name,"frontend_car_textured"))++begin;
        end=begin;
        while(end<commands.draw_count() && !std::strcmp(commands.draw_view(end).definition.program->name,"frontend_car_textured"))++end;
        if(begin==end) {error="frontend profile car span absent";return false;}
        for(std::size_t i=end;i<commands.draw_count();++i)
            if(!std::strcmp(commands.draw_view(i).definition.program->name,"frontend_car_textured")) {error="frontend profile car span not contiguous";return false;}
        for(std::size_t first=0;first<commands.draw_count();) {
            const auto& draw=commands.draw_view(first).definition;
            std::size_t last=first,triangles=0,blended=0,depth_write=0;
            while(last<commands.draw_count() && commands.draw_view(last).definition.program==draw.program) {
                const auto& current=commands.draw_view(last++).definition;
                triangles+=current.index_count/3;blended+=current.pipeline.blend;depth_write+=current.pipeline.depth_write;
            }
            std::printf("MENU GPU main span first=%zu end=%zu program=%s draws=%zu triangles=%zu blended=%zu depth_write=%zu\n",
                first,last,draw.program->name,last-first,triangles,blended,depth_write);first=last;
        }
        std::fflush(stdout);
    }
    if(profile_passes && !impl_->block(416,DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached,
        "frontend pass timestamp reports",impl_->frontend_query_memory,error)) {
        const auto failure=error;std::string cleanup;close(cleanup);error=failure;return false;
    }
    if(impl_->init_overlay(atlas.rgba,atlas.width,atlas.height,kFrontendUiMaxQuads,error))return true;
    const auto failure=std::string("frontend atlas upload: ")+error;
    std::string cleanup;close(cleanup);error=failure;return false;
}
bool DekoRenderer::replace_frontend(const RecordedCommands& commands,std::size_t capacity,std::string& error) {
    error.clear();
    try {return impl_->replace_frontend(commands,capacity,error);}
    catch(const std::bad_alloc&) {error="not enough memory for frontend replacement";return false;}
}
bool DekoRenderer::set_frontend_overlay(const FrontendUiAtlas& atlas,std::string& error,bool final) {
    if(!impl_->queue || !impl_->commands) {error="overlay transition needs an open renderer";return false;}
    impl_->queue.waitIdle();
    impl_->cmd.clear();
    impl_->hud_enabled=false;
    impl_->light_history.frozen=!final && impl_->streaks_enabled;
    // Only the HUD changes. World geometry, textures and the final frame stay
    // resident; never allocate a second renderer with a second copy of them.
    auto retire=[&](dk::MemBlock& block,const char* name) {
        return !block || impl_->release_completed_block(block,name,error);
    };
    // Results have no live NOS or light-history effect. Retire these before
    // uploading the larger combined frontend atlas; keep the race scene and
    // presentation targets so results still compose over the finish frame.
    if(final) {
    impl_->speed_blur_enabled=false;impl_->streaks_enabled=false;impl_->streaks_requested=false;
    if(!retire(impl_->speed_blur_memory[0],"finished speed blur image0") ||
       !retire(impl_->speed_blur_memory[1],"finished speed blur image1") ||
       !retire(impl_->speed_blur_descriptors,"finished speed blur descriptors") ||
       !retire(impl_->speed_blur_uniforms,"finished speed blur constants") ||
       !retire(impl_->streak_memory,"finished light streak history") ||
       !retire(impl_->streak_descriptors,"finished light streak descriptors"))return false;
    }
    if(!retire(impl_->hud_image_memory,"race HUD image") ||
       !retire(impl_->hud_vertices,"race HUD vertices") ||
       !retire(impl_->hud_indices,"race HUD indices") ||
       !retire(impl_->hud_uniforms,"race HUD uniforms") ||
       !retire(impl_->hud_descriptors,"race HUD descriptors"))return false;
    return impl_->init_overlay(atlas.rgba,atlas.width,atlas.height,kFrontendUiMaxQuads,error);
}
bool DekoRenderer::finish_split_presentation(std::string& error) {
    if(!impl_->queue||!impl_->commands){error="split finish needs an open renderer";return false;}
    impl_->queue.waitIdle();impl_->cmd.clear();
    if(impl_->split_screen && impl_->frontend_cube_ready) {
        // Slot 1 returns to being a swap slot in the single-camera results.
        auto* tables=static_cast<unsigned char*>(impl_->animated_descriptors.getCpuAddr());
        const auto offset=impl_->handles.size()*kDrawDescriptorBytes;
        std::memcpy(tables+impl_->animation_descriptor_stride+offset,tables+offset,kDrawDescriptorBytes);
        if(!impl_->release_completed_block(impl_->second_cube_memory,"finished P2 cube",error))return false;
        impl_->streaks_initialized=false;
    }
    impl_->split_screen=false;error.clear();return true;
}
bool DekoRenderer::restore_race_overlay(const RaceHudAtlas& atlas,std::string& error) {
    impl_->light_history.frozen=false;
    // Replace only the temporary UI allocation. Effect history/world resources
    // were retained by the non-final pause transition.
    impl_->queue.waitIdle();impl_->cmd.clear();impl_->hud_enabled=false;
    for(auto* block:{&impl_->hud_image_memory,&impl_->hud_vertices,&impl_->hud_indices,&impl_->hud_uniforms,&impl_->hud_descriptors})
        if(*block&&!impl_->release_completed_block(*block,"paused overlay",error))return false;
    if(atlas.rgba.empty())return true; // Explicit no-HUD launches have no atlas.
    return impl_->init_hud(atlas,error);
}
static bool valid_frontend_frame(const FrontendUiFrame& frame,std::string& error) {
    if(frame.background_quads>frame.additive.size() || frame.additive.size()>kFrontendUiMaxQuads || frame.vertices.size()!=frame.additive.size()*4 ||
       std::any_of(frame.additive.begin(),frame.additive.end(),[](auto mode){return mode>1;})) {
        error="frontend overlay frame invalid";return false;
    }
    return true;
}
bool DekoRenderer::present_loading(const FrontendUiFrame& frame,std::string& error) {
    if(!valid_frontend_frame(frame,error))return false;
    if(!impl_->hud_enabled || impl_->split_screen || frame.background_quads ||
       frame.additive.empty() || frame.additive.size()>impl_->overlay_capacity) {
        error="finish loading overlay unavailable";return false;
    }
    return impl_->present(error,nullptr,nullptr,nullptr,&frame,true);
}
bool DekoRenderer::present_frontend(const FrontendUiFrame& frame,std::string& error,DekoPresentTiming* timing) {
    if(!valid_frontend_frame(frame,error))return false;
    if(impl_->present(error,timing,nullptr,nullptr,&frame))return true;
    error="frontend composed frame: "+error;return false;
}
bool DekoRenderer::reconfigure_target(const RecordedCommands& commands, std::string& error,
                                      std::size_t draw_capacity, bool profile_frame,
                                      bool sky_with_opaque, std::uint32_t& scene_height,
                                      const RaceHudAtlas* hud_atlas, bool split_screen,
                                      const FrontendUiAtlas* pause_atlas, bool request_blur) {
    if (!close(error)) return false;
    if(!reset_target(error))return false;
    return open_race_target(commands,error,draw_capacity,profile_frame,sky_with_opaque,scene_height,hud_atlas,split_screen,pause_atlas,request_blur);
}
bool DekoRenderer::update(const RecordedCommands& commands, std::string& error,
                          DekoUpdateTiming* timing) {
    error.clear();
    try { return impl_->update(commands, error, timing); }
    catch (const std::bad_alloc&) { error = "not enough memory for draw update validation"; return false; }
}
std::uint64_t DekoRenderer::gpu_bytes() const noexcept { return impl_->gpu_bytes; }
DekoMemoryUsage DekoRenderer::memory_usage() const noexcept {
    return {deko_allocated_block_size(impl_->uniforms) +
            deko_allocated_block_size(impl_->reflection_uniforms),
        deko_allocated_block_size(impl_->static_uniforms)+deko_allocated_block_size(impl_->movable_uniforms),
        deko_allocated_block_size(impl_->static_command_memory[0]) +
            deko_allocated_block_size(impl_->static_command_memory[1])};
}
DekoGpfifoUsage DekoRenderer::gpfifo_usage() const noexcept { return impl_->gpfifo_usage; }
bool DekoRenderer::capture(std::vector<unsigned char>& rgba, double& render_ms,
                           double& readback_ms, std::string& error,
                           const RaceHudFrame* hud_frame) {
    error.clear();
    try { return impl_->capture(rgba, render_ms, readback_ms, error, hud_frame); }
    catch (const std::bad_alloc&) { rgba.clear(); error = "not enough memory for GPU readback"; return false; }
}
bool DekoRenderer::present(std::string& error, DekoPresentTiming* timing,
                           const DekoSceneFrame* scene_frame,
                           const RaceHudFrame* hud_frame,const FrontendUiFrame* song_card) {
    error.clear();
    if(song_card && (song_card->background_quads || song_card->vertices.size()!=4*song_card->additive.size() ||
                    (hud_frame?hud_frame->quads:0)+song_card->additive.size()>kRaceHudMaxQuads)) {
        error="race song card exceeds overlay capacity";
        return false;
    }
    return impl_->present(error, timing, scene_frame, hud_frame,song_card);
}
void DekoRenderer::set_speed_blur(const SpeedBlurFrame& frame) {
    if(impl_)impl_->speed_blur_frame=frame;
}

void DekoRenderer::enable_speed_blur_probe(bool enabled) noexcept {
#ifdef NFSU_SPEED_BLUR_PROBE
    if(impl_)impl_->speed_blur_probe_enabled=enabled;
#else
    (void)enabled;
#endif
}
bool DekoRenderer::speed_blur_probe_complete() const noexcept {
#ifdef NFSU_SPEED_BLUR_PROBE
    return impl_&&impl_->speed_blur_probe_recorded&&impl_->speed_blur_probe_slot<0;
#else
    return false;
#endif
}

void DekoRenderer::prepare_ab_trace(bool passes) { impl_->ab_passes=passes;impl_->ab_rows.reserve(6000); }
void DekoRenderer::dump_ab_trace() const {
    std::puts(impl_->ab_passes?"AB_GPU_COLUMNS frame,tick,valid,total_ms,cube_ms,road_ms,main_ms,streak_resolve_ms,fxaa_ms,upscale_ms,hud_ms":"AB_GPU_COLUMNS frame,tick,valid,total_ms");
    for(const auto& r:impl_->ab_rows) {
        std::printf("AB_GPU %llu,%llu,%u,%.6f",(unsigned long long)r.frame.ordinal,
            (unsigned long long)r.frame.tick,unsigned(r.valid),r.total);
        if(impl_->ab_passes)for(auto t:r.stages)std::printf(",%.6f",t);
        std::putchar('\n');
    }
}
void DekoRenderer::reset_gpu_profile() {
    ++impl_->profile_generation;
    impl_->gpu_profile = {};
}
const DekoGpuProfile& DekoRenderer::gpu_profile() const noexcept { return impl_->gpu_profile; }
std::uint64_t DekoRenderer::profile_storage_bytes() const noexcept {
    return impl_->profile_enabled ?
        impl_->query_memory.getSize() + sizeof(impl_->gpu_profile) +
        sizeof(impl_->query_frames) + sizeof(impl_->query_generations) : 0;
}
bool DekoRenderer::close(std::string& error) {
    error.clear();
    const bool ok = impl_->shutdown(error);
    // Return the window before a caller opens the diagnostic framebuffer.
    impl_->cmd = nullptr; impl_->swapchain = nullptr;
    return ok && impl_->healthy(error);
}
} // namespace nfsu
