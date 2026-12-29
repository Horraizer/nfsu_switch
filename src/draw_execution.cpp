#include "nfsu/draw_execution.h"
#include "nfsu/deko_gpfifo_budget.h"
#include "nfsu/memory_budget.h"

#include <cstring>

namespace nfsu {

bool plan_texture_copy(const UploadResource& r, TextureCopyPlan& plan, std::string& error, std::uint32_t mip_level) {
    plan = {}; error.clear();
    if (r.kind != UploadResourceKind::texture || !has_upload_source(r)) {
        error = r.name + ": texture copy requires a texture payload"; return false;
    }
    TextureUploadShape chain,shape;
    if (!check_texture_upload_format(r.texture.format, r.texture.width,
            r.texture.height, r.bytes, chain, error,r.texture.mip_count)) return false;
    if (r.texture.row_bytes != chain.row_bytes || r.texture.bytes != chain.bytes) {
        error = r.name + ": invalid texture shape"; return false;
    }
    std::uint64_t source_offset=0;
    if(!texture_upload_mip(chain,mip_level,shape,source_offset,error))return false;
    // Shape validation bounds the product to kMaxUploadResourceBytes.
    // Adding at most 31 bytes per row remains safe in uint64_t.
    const auto pitch = (shape.row_bytes + 31) & ~std::uint64_t{31};
    const auto bytes = pitch * shape.rows();
    if (pitch > kMaxUploadResourceBytes || bytes > kMaxUploadResourceBytes) {
        error = r.name + ": padded texture copy exceeds block limit"; return false;
    }
    plan.row_pitch_bytes = static_cast<std::uint32_t>(pitch);
    plan.layer_stride_bytes = 0;
    plan.staging_bytes = bytes;
    plan.padded = pitch != shape.row_bytes || source_offset%32!=0;
    plan.source_offset=source_offset;plan.source_row_bytes=shape.row_bytes;
    plan.width=shape.width;plan.height=shape.height;plan.rows=static_cast<std::uint32_t>(shape.rows());
    return true;
}

bool copy_texture_packet(const UploadResource& r, std::uint32_t level,
                         unsigned char* destination, std::uint64_t capacity,
                         TextureCopyPlan& plan, std::string& error) {
    if (!plan_texture_copy(r, plan, error, level)) return false;
    if (!destination || capacity < plan.staging_bytes || plan.source_offset > r.bytes ||
        plan.source_row_bytes * plan.rows > r.bytes - plan.source_offset) {
        error = r.name + ": texture packet exceeds staging or source range";
        return false;
    }
    if (r.indexed_source) {
        // The source offset belongs to the expanded RGBA8 chain. One
        // byte per pixel follows the common palette in the CPU record.
        const auto* palette = r.indexed_source->blocks.data();
        const auto* indices = palette + RenderTexture::palette_bytes + plan.source_offset / 4;
        for (std::uint32_t y = 0; y < plan.rows; ++y) {
            auto* dst = destination + std::uint64_t{y} * plan.row_pitch_bytes;
            for (std::uint32_t x = 0; x < plan.width; ++x) {
                const auto* bgra = palette + 4U * *indices++;
                dst[0] = bgra[2];
                dst[1] = bgra[1];
                dst[2] = bgra[0];
                dst[3] = bgra[3];
                dst += 4;
            }
        }
    } else {
        for (std::uint32_t y = 0; y < plan.rows; ++y)
            std::memcpy(destination + std::uint64_t{y} * plan.row_pitch_bytes,
                        r.data + plan.source_offset + y * plan.source_row_bytes,
                        static_cast<std::size_t>(plan.source_row_bytes));
    }
    return true;
}

bool plan_draw_execution(const RecordedCommands& c, DrawExecutionPlan& plan, std::string& error) {
    plan = {}; error.clear();
    if (!c.generation_valid()) { error = "expired command generation"; return false; }
    if (c.clear_color[3] != 255) {
        error = "deko3d executor requires opaque background alpha (255)"; return false;
    }
    if (c.width != 1280 || c.height != 720 || c.draw_count() > (c.package_identity() ? kDekoPreparedDrawCapacity : 4096) ||
        c.resource_table().resources.size() > kDrawResourceCapacity) {
        error = "deko3d stock executor: requires 1280x720, at most 4096 immediate or 8192 prepared draws and 16384 resources";
        return false;
    }
    // Prepared scenery constants live in the persistent static package.
    // Only the animated tail consumes the per-frame transient uniform arena.
    const auto static_draws = c.package_identity() ? c.static_track_draw_count() : 0;
    if (static_draws > c.draw_count()) {
        error = "prepared track count exceeds selected commands"; return false;
    }
    const std::uint64_t uniform_bytes =
        (1 + 2 * (c.draw_count() - static_draws)) * kDekoUniformBufferAlignment;
    if (uniform_bytes > kTransientBudgetPlaceholder) {
        error = "draw uniforms exceed the transient budget placeholder"; return false;
    }
    if (!validate_recorded_commands(c, error)) return false;
    DrawExecutionPlan out;
    out.uniform_bytes = static_cast<std::uint32_t>(uniform_bytes);
    out.descriptor_bytes = static_cast<std::uint32_t>((c.resource_table().resources.size() + 2) * kDrawDescriptorBytes);
    out.sampler_offset = static_cast<std::uint32_t>(c.resource_table().resources.size() * kDrawDescriptorBytes);
    out.command_bytes = static_cast<std::uint32_t>(65536 +
        (c.draw_count() - static_draws + deko_track_list_calls(static_cast<std::uint32_t>(static_draws)) + c.resource_table().resources.size()) * kDekoMemBlockAlignment);
    // Ledger's tight copies, optional padded copies, and at most 31 bytes
    // of alignment slack per allocation. Keep the original conservative
    // allowance of 32 bytes per resource, including non-textures.
    out.staging_bytes = c.resource_table().resources.size() * 32;
    for (const auto& r : c.resource_table().resources) {
        if (r.kind != UploadResourceKind::texture) { ++out.buffer_allocations; continue; }
        out.staging_bytes += r.bytes;
        ++out.staging_allocations;
        for(std::uint32_t level=0;level<r.texture.mip_count;++level) {
            TextureCopyPlan copy;
            if (!plan_texture_copy(r, copy, error,level)) return false;
            if (copy.padded) {out.staging_bytes += copy.staging_bytes + 31;++out.staging_allocations;}
        }
    }
    if (out.staging_bytes > kMaxUploadResourceBytes) {
        error = "texture staging exceeds block limit"; return false;
    }
    if (!out.buffer_allocations) out.buffer_allocations = 1;
    plan = out;
    return true;
}

bool prepare_static_group_slots(const RecordedCommands& commands,
                                std::vector<std::size_t>& slots, std::string& error) {
    slots.clear();
    error.clear();
    for (std::size_t i = 0; i < commands.static_track_definition_count(); ++i) {
        const auto group = commands.static_track_definition(i).group;
        if (group >= kDekoStaticGroupCapacity) {
            error = "prepared group ID exceeds capacity"; return false;
        }
        if (group >= slots.size()) slots.resize(group + 1, kNoHandle);
        if (slots[group] != kNoHandle) {
            error = "duplicate prepared group ID"; return false;
        }
        slots[group] = i;
    }
    return true;
}

bool validate_draw_update(const UploadTable& uploaded, const RecordedCommands& next,
                          std::size_t draw_capacity, std::string& error) {
    error.clear();
    if (!next.generation_valid()) { error = "expired command generation"; return false; }
    if (next.draw_count() > draw_capacity) { error = "updated draws exceed reserved capacity"; return false; }
    if (uploaded.resources.size() != next.resource_table().resources.size()) {
        error = "updated upload table changed size"; return false;
    }
    for (std::size_t i = 0; i < uploaded.resources.size(); ++i) {
        const auto& a = uploaded.resources[i]; const auto& b = next.resource_table().resources[i];
        if (a.kind != b.kind || a.data != b.data || a.indexed_source != b.indexed_source ||
            a.bytes != b.bytes || a.streamed_vertices != b.streamed_vertices ||
            a.streamed_elements != b.streamed_elements ||
            a.element_bytes != b.element_bytes || a.elements != b.elements ||
            a.texture.format != b.texture.format || a.texture.width != b.texture.width ||
            a.texture.height != b.texture.height || a.texture.mip_count != b.texture.mip_count || a.texture.row_bytes != b.texture.row_bytes) {
            error = "updated payload differs from uploaded resource " + std::to_string(i); return false;
        }
    }
    DrawExecutionPlan plan;
    return plan_draw_execution(next, plan, error);
}

} // namespace nfsu
