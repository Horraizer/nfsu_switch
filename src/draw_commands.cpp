#include "nfsu/draw_commands.h"
#include "nfsu/track_reflections.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <utility>
#include <stdexcept>

namespace nfsu {
namespace {
namespace sm = shader_manifest;
thread_local DrawValidationAudit* validation_audit = nullptr;
static_assert(sizeof(DrawFrameUniform) == 112);
static_assert(sizeof(FrontendLighting)==160);
static_assert(sizeof(DrawInstanceUniform) == 64);
static_assert(sizeof(DrawMaterialUniform) == 208);

void track_uv_material(DrawMaterialUniform& material,const RenderTexture* texture,
                       const RenderOptions& options) noexcept {
    if(!texture || options.material_state!=MaterialStateMode::retail)return;
    const auto& a=texture->uv_animation;
    material.uv_animation[0]=a.mode==3?float(a.u_offset)*(-1.F/32768):float(a.u_rate)/32768;
    material.uv_animation[1]=a.mode==3?float(a.v_offset)*(-1.F/32768):float(a.v_rate)/32768;
    material.uv_animation[2]=float(a.period)/256;
    material.uv_animation[3]=float(a.mode);
}

bool frame_state(const RenderOptions& options, const RenderLimits& limits,
                 RecordedCommands& out, std::string& error) {
    if (!options.width || !options.height || options.width > limits.max_width ||
        options.height > limits.max_height ||
        std::uint64_t{options.width} * options.height > limits.max_pixels) {
        error = "draw commands: frame dimensions exceed render limits";
        return false;
    }
    if (options.texture_filter != TextureFilterMode::legacy &&
        options.texture_filter != TextureFilterMode::linear) {
        error = "draw commands: invalid texture filter policy"; return false;
    }
    CameraFrame camera;
    if(options.explicit_camera)camera=*options.explicit_camera;
    else if (!make_camera_frame(options.camera, options.width, options.height, camera, error)) {
        return false;
    }
    if (options.material_state == MaterialStateMode::retail &&
        !validate_material_coefficients(options.coefficients, error)) {
        return false;
    }
    const Vec3 vectors[] = {camera.eye, camera.right, camera.up, camera.forward};
    float* lanes[] = {out.frame.eye, out.frame.right, out.frame.up, out.frame.forward};
    for (std::size_t i = 0; i < 4; ++i) {
        lanes[i][0] = static_cast<float>(vectors[i].x);
        lanes[i][1] = static_cast<float>(vectors[i].y);
        lanes[i][2] = static_cast<float>(vectors[i].z);
    }
    out.frame.projection[0] = static_cast<float>(camera.focal_x);
    out.frame.projection[1] = static_cast<float>(camera.focal_y);
    out.frame.projection[2] = static_cast<float>(camera.near_plane);
    out.frame.projection[3] = static_cast<float>(camera.far_plane);
    const double length = std::sqrt(kLightX*kLightX + kLightY*kLightY + kLightZ*kLightZ);
    out.frame.light[0] = static_cast<float>(kLightX / length);
    out.frame.light[1] = static_cast<float>(kLightY / length);
    out.frame.light[2] = static_cast<float>(kLightZ / length);
    out.frame.light[3] = texture_world_seconds(options.world_ticks);
    out.frame.options[0] = options.flip_v ? 1 : 0;
    out.frame.options[1] = options.vertex_color ? 1 : 0;
    out.frame.options[2] = (options.shading == ShadingMode::flat ? 1U : 0U) |
                           (options.wet_road_reflections ? 2U : 0U);
    out.frame.options[3] = options.alpha_cutoff;
    out.width = options.width;
    out.height = options.height;
    std::copy(std::begin(options.background), std::end(options.background), out.clear_color);
    return true;
}

struct ResourceMap {
    std::vector<std::size_t> vertices;
    std::vector<std::size_t> indices;
    std::vector<std::size_t> textures;

    ResourceMap(const UploadTable& table, std::size_t meshes, std::size_t texture_count,
                const char* resource_prefix)
        : vertices(meshes, kNoHandle), indices(meshes, kNoHandle),
          textures(texture_count, kNoHandle) {
        for (std::size_t i = 0; i < table.resources.size(); ++i) {
            const auto& r = table.resources[i];
            // Source indices are local to each asset package. A combined
            // race table also contains cars/effects whose source zero must
            // never replace track mesh or texture zero in reflection draws.
            if (r.name.compare(0, std::strlen(resource_prefix), resource_prefix) != 0) continue;
            if (r.kind == UploadResourceKind::vertex_buffer) vertices[r.source] = i;
            else if (r.kind == UploadResourceKind::index_buffer) indices[r.source] = i;
            else textures[r.source] = i;
        }
    }
};

bool pipeline(RecordedDraw& draw, bool track, const RenderTexture* texture,
              std::uint32_t flags, std::uint32_t hash, const RenderOptions& options,
              std::string& error) {
    const bool linear = options.texture_filter == TextureFilterMode::linear;
    const char* name = track ? (texture ? (linear ? "track_linear_textured" : "track_textured") : "track_fallback")
                             : (texture ? (options.car_shading ? (linear ? "car_shaded_linear_textured" : "car_shaded_textured") : "car_textured") : "car_fallback");
    for (const auto& p : sm::kPrograms) {
        if (std::strcmp(p.name, name) == 0) draw.program = &p;
    }
    bool alpha = false;
    RenderBlendMode blend = RenderBlendMode::disabled;
    if (texture && options.material_state == MaterialStateMode::retail) {
        alpha = render_alpha_test_enabled(texture->alpha_test_mode);
        blend = render_blend_mode_of(texture->alpha_blend_mode);
        if (track) {
            // The world-effect diffuse alpha coefficient is not decoded.
            // Match the CPU reference's explicitly neutral approximation.
            draw.material.alpha[0] = 1.0F;
        } else {
            const auto gates = material_coefficient_gates(flags, options.coefficients.environment_enabled);
            const auto& c = options.coefficients;
            draw.material.alpha[0] = gates.diffuse ? static_cast<float>(c.alpha_min) : 0;
            draw.material.alpha[1] = gates.diffuse ? static_cast<float>(c.alpha_range) : 0;
            draw.material.alpha[2] = gates.diffuse ? 0.0F : 1.0F;
            if (gates.diffuse && gates.environment) {
                for (std::size_t i = 0; i < 3; ++i) {
                    draw.material.environment_min[i] = static_cast<float>(c.environment_min[i]);
                    draw.material.environment_range[i] = static_cast<float>(c.environment_range[i]);
                    draw.material.environment_color[i] = c.environment_color[i];
                }
                draw.material.environment_color[3] = static_cast<float>(c.environment_power);
            }
        }
    }
    const char* variant = blend == RenderBlendMode::source_over
        ? (alpha ? "alpha_tested_source_over" : "source_over")
        : blend == RenderBlendMode::additive
        ? (alpha ? "alpha_tested_additive" : "additive")
        : (alpha ? "alpha_tested" : "opaque");
    bool found = false;
    if (draw.program) {
        for (std::size_t i = 0; i < draw.program->variant_count; ++i) {
            if (std::strcmp(draw.program->variants[i].name, variant) == 0) {
                draw.pipeline = draw.program->variants[i];
                found = true;
                break;
            }
        }
    }
    if (!found) {
        error = draw.name + ": missing shader manifest variant " + name + "/" + variant;
        return false;
    }
    draw.pipeline.cull = options.cull == CullMode::back ? sm::Cull::back
        : options.cull == CullMode::front ? sm::Cull::front : sm::Cull::none;
    unsigned char color[4];
    fallback_color(hash, color);
    for (std::size_t i = 0; i < 3; ++i) draw.material.fallback[i] = color[i];
    draw.material.fallback[3] = 1;
    // environment_min.w is assigned from the track solid effect selector.
    return true;
}

template<class Mesh, class Draw>
bool buffers(const Mesh& mesh, const Draw& source, const ResourceMap& resources,
             RecordedDraw& draw, std::string& error) {
    draw.vertex_resource = resources.vertices[source.mesh];
    draw.index_resource = resources.indices[source.mesh];
    if (draw.vertex_resource == kNoHandle || draw.index_resource == kNoHandle ||
        mesh.vertices.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = draw.name + ": missing or oversized mesh buffers";
        return false;
    }
    draw.vertex_count = static_cast<std::uint32_t>(mesh.vertices.size());
    draw.first_index = source.first_index;
    draw.index_count = source.index_count;
    for (std::size_t i = source.first_index / 3;
         i < (std::uint64_t{source.first_index} + source.index_count) / 3; ++i) {
        const auto& t = mesh.triangles[i];
        if (t.a >= mesh.vertices.size() || t.b >= mesh.vertices.size() || t.c >= mesh.vertices.size()) {
            error = draw.name + ": triangle " + std::to_string(i) + " has an invalid vertex index";
            return false;
        }
    }
    if (source.binding == BindingKind::resolved) {
        draw.texture_resource = resources.textures[source.texture];
        if (draw.texture_resource == kNoHandle) {
            error = draw.name + ": missing texture upload";
            return false;
        }
    }
    return true;
}

bool triangle_limits(std::uint64_t source, std::uint64_t submitted,
                     const RenderLimits& limits, std::string& error) {
    if (source > limits.max_source_triangles || source >= kNoTriangle ||
        submitted > limits.max_submitted_triangles || submitted >= kNoTriangle) {
        error = "draw commands: source or submitted triangles exceed render limits";
        return false;
    }
    return true;
}
} // namespace

std::string RecordedDrawView::diagnostic_name() const {
    return track_instance ? "track group " + std::to_string(definition.group) + " copy " + std::to_string(instance)
                          : definition.name;
}
bool RecordedCommands::generation_valid() const {
    return !source_ || generation_ == source_->command_generation();
}
UploadTable& RecordedCommands::owning_uploads() {
    if (borrowed()) throw std::logic_error("borrowed frame has no owning upload table");
    return uploads;
}
const UploadTable& RecordedCommands::owning_uploads() const {
    if (borrowed()) throw std::logic_error("borrowed frame has no owning upload table");
    return uploads;
}
std::vector<RecordedDraw>& RecordedCommands::owning_draws() {
    if (borrowed()) throw std::logic_error("borrowed frame has no owning draws");
    return draws;
}
const std::vector<RecordedDraw>& RecordedCommands::owning_draws() const {
    if (borrowed()) throw std::logic_error("borrowed frame has no owning draws");
    return draws;
}
const UploadTable& RecordedCommands::resource_table() const {
    if (!generation_valid()) throw std::logic_error("expired command generation");
    return source_ ? source_->resource_table() : uploads;
}
std::size_t RecordedCommands::draw_count() const {
    if (!generation_valid()) throw std::logic_error("expired command generation");
    return source_ ? source_->selected_draw_count() : draws.size();
}
RecordedDrawView RecordedCommands::draw_view(std::size_t i) const {
    if (!generation_valid()) throw std::logic_error("expired command generation");
    if (source_) return source_->selected_draw(i);
    const auto& draw = draws.at(i);
    return {draw, draw.instance, draw.placement, draw.material, false};
}
std::size_t RecordedCommands::texture_alias_count() const {
    if(!generation_valid())throw std::logic_error("expired texture animation frame");
    return source_?source_->texture_alias_count():0;
}
DrawTextureAlias RecordedCommands::texture_alias(std::size_t i) const {
    if(!generation_valid()||!source_)throw std::logic_error("texture animation source unavailable");
    return source_->texture_alias(i);
}
std::size_t RecordedCommands::static_track_draw_count() const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->static_track_draw_count();
}
std::size_t RecordedCommands::static_track_instance_count() const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->static_track_instance_count();
}
const DrawInstanceUniform& RecordedCommands::static_track_instance(std::size_t i) const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->static_track_instance(i);
}
bool RecordedCommands::movable_track_instance(std::size_t i) const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->movable_track_instance(i);
}
std::size_t RecordedCommands::static_track_definition_count() const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->static_track_definition_count();
}
const RecordedDraw& RecordedCommands::static_track_definition(std::size_t i) const {
    if (!generation_valid() || !source_) throw std::logic_error("static package unavailable");
    return source_->static_track_definition(i);
}
bool record_frame_state(const RenderOptions& options, const RenderLimits& limits,
                        RecordedCommands& out, std::string& error) {
    return frame_state(options, limits, out, error);
}

DrawValidationAudit* set_draw_validation_audit(DrawValidationAudit* audit) noexcept {
    auto* previous = validation_audit; validation_audit = audit; return previous;
}

bool validate_recorded_commands(const RecordedCommands& commands, std::string& error) {
    error.clear();
    const auto fail = [&](const std::string& name, const char* reason) {
        error = name + ": " + reason; return false;
    };
    if (!commands.width || !commands.height || commands.width > 16384 || commands.height > 16384)
        return fail("draw commands", "invalid viewport");
    if (!commands.generation_valid()) return fail("draw commands", "expired command generation");
    const auto& resources = commands.resource_table().resources;
    // Buffer shapes bound both factors before multiplication, avoiding
    // division by zero and overflow even for malformed element sizes.
    for (const auto& r : resources) {
        if (!has_upload_source(r) || !r.bytes || r.bytes > kMaxUploadResourceBytes)
            return fail(r.name, "invalid upload payload");
        if (r.kind == UploadResourceKind::texture) {
            TextureUploadShape shape;
            if (!check_texture_upload_format(r.texture.format, r.texture.width,
                    r.texture.height, r.bytes, shape, error, r.texture.mip_count)) { error = r.name + ": " + error; return false; }
            if (r.texture.row_bytes != shape.row_bytes || r.texture.bytes != shape.bytes)
                return fail(r.name, "invalid texture shape");
        } else if ((r.kind != UploadResourceKind::vertex_buffer && r.kind != UploadResourceKind::index_buffer) ||
                   !r.element_bytes || r.element_bytes > kMaxUploadResourceBytes ||
                   r.elements > kMaxUploadResourceBytes ||
                   r.elements * r.element_bytes != r.bytes)
            return fail(r.name, "invalid buffer shape");
    }
    if(commands.frontend_light_enabled || commands.race_environment)for(const auto& vector:commands.frontend_light.harmonic)
        for(float value:vector)if(!std::isfinite(value))return fail("frontend light","nonfinite harmonic");
    if(commands.race_environment)for(const auto& rig:commands.actor_lights)
        for(const auto& vector:rig.harmonic)for(float value:vector)
            if(!std::isfinite(value))return fail("actor light","nonfinite harmonic");
    if(commands.frontend_cube_draws.size()>(commands.race_environment?kRaceCubeDrawLimit:256U))return fail("frontend cube","draw capacity exceeded");
    if (commands.reflection_draw_count() > 4096) return fail("reflection commands", "capacity exceeded");
    for (std::size_t draw_index = 0; draw_index < commands.draw_count()+commands.reflection_draw_count()+commands.frontend_cube_draws.size(); ++draw_index) {
        const auto& d = draw_index < commands.draw_count() ? commands.draw_view(draw_index).definition :
            draw_index < commands.draw_count()+commands.reflection_draw_count() ?
            commands.reflection_draw(draw_index-commands.draw_count()) :
            commands.frontend_cube_draws.at(draw_index-commands.draw_count()-commands.reflection_draw_count());
        bool known = false;
        for (const auto& program : sm::kPrograms) if (d.program == &program) known = true;
        if (!known) return fail(d.name, "unknown shader program");
        const bool shadow = std::strcmp(d.program->name,"car_shadow_textured")==0;
        const bool frontend = std::strcmp(d.program->name,"frontend_car_textured")==0;
        if(d.race_light_slot>=RecordedCommands::race_light_slots)return fail(d.name,"race light slot outside allocation");
        if(frontend && !commands.frontend_light_enabled)return fail(d.name,"missing frontend harmonic record");
        const bool shaded = frontend || std::strcmp(d.program->name,"car_shaded_textured")==0 ||
                            std::strcmp(d.program->name,"car_shaded_linear_textured")==0;
        const bool linear = shadow || frontend || std::strcmp(d.program->name,"track_linear_textured")==0 ||
                            std::strcmp(d.program->name,"car_shaded_linear_textured")==0;
        if (d.program->buffer_count != 1 || d.program->buffers[0].index != 0 ||
            d.program->attribute_count != (shaded && !frontend ? 4U : 3U) || d.program->texture_count > 3)
            return fail(d.name, "unsupported shader interface");
        unsigned locations = 0;
        for (std::size_t i = 0; i < d.program->attribute_count; ++i) {
            const auto& a = d.program->attributes[i];
            if (a.location >= (shaded ? 4U : 3U) || (locations & (1U << a.location)) || a.buffer != 0 ||
                (a.format != sm::VertexFormat::float32x2 && a.format != sm::VertexFormat::float32x3 &&
                 a.format != sm::VertexFormat::unorm8x4))
                return fail(d.name, "unsupported vertex attribute");
            locations |= 1U << a.location;
        }
        // These are the layouts of the compiled programs, held together
        // by the manifest tests; never accept an arbitrary interface pointer.
        const bool textured = d.program->texture_count != 0;
        const bool sky = std::strcmp(d.program->name, "sky_textured") == 0;
        const char* fragment = shadow ? "car_shadow.frag.glsl" : frontend ? "frontend_car.frag.glsl" : shaded ? "car_shaded.frag.glsl" : sky ? "sky.frag.glsl" :
            !textured ? "fallback.frag.glsl" :
            (std::strcmp(d.program->name, "track_textured") == 0 ||
             std::strcmp(d.program->name, "track_linear_textured") == 0) ?
                "textured_opaque.frag.glsl" : "textured.frag.glsl";
        if (std::strcmp(d.program->vertex_source, shadow ? "car_shadow.vert.glsl" : frontend ? "frontend_car.vert.glsl" : shaded ? "car_shaded.vert.glsl" :
                        sky ? "sky.vert.glsl" : textured ? "placed_headlight.vert.glsl" : "placed.vert.glsl") != 0 ||
            std::strcmp(d.program->fragment_source, fragment) != 0 ||
            (textured && (d.program->texture_count != (shadow || sky ? 1U : shaded ? 2U : 3U) ||
                          d.program->textures[0].filter !=
                              (linear || std::strcmp(d.program->name, "car_textured") == 0
                                   ? sm::Filter::linear : sm::Filter::nearest) ||
                          d.program->textures[0].wrap != sm::Wrap::repeat ||
                          ((!shadow && !sky) &&
                           (d.program->textures[1].filter != sm::Filter::linear ||
                            d.program->textures[1].wrap != sm::Wrap::clamp_to_edge)))))
            return fail(d.name, "unsupported shader or sampler");
        if(textured && !shadow && !sky && !shaded &&
            (d.program->textures[2].binding!=2 || d.program->textures[2].filter!=sm::Filter::linear ||
             d.program->textures[2].wrap!=sm::Wrap::clamp_to_edge))
            return fail(d.name,"unsupported headlight sampler");
        if (d.vertex_resource >= resources.size() || d.index_resource >= resources.size())
            return fail(d.name, "buffer resource out of range");
        const auto& v = resources[d.vertex_resource];
        const auto& idx = resources[d.index_resource];
        if (v.kind != UploadResourceKind::vertex_buffer || idx.kind != UploadResourceKind::index_buffer ||
            v.element_bytes != d.program->buffers[0].stride || idx.element_bytes != 2 ||
            d.first_vertex >= d.vertex_count || d.first_vertex > 0x7fffffffU || d.vertex_count != v.elements || !d.index_count ||
            d.first_index % 3 || d.index_count % 3 ||
            std::uint64_t{d.first_index} + d.index_count > idx.elements)
            return fail(d.name, "invalid vertex or index range");
        if (validation_audit) validation_audit->index_visits += d.index_count;
        for (std::uint64_t i = d.first_index; i < std::uint64_t{d.first_index} + d.index_count; ++i) {
            std::uint16_t index;
            std::memcpy(&index, idx.data + i*2, 2);
            if (std::uint64_t(index)+d.first_vertex >= d.vertex_count) return fail(d.name, "index references missing vertex");
        }
        if (textured != (d.texture_resource != kNoHandle) ||
            (textured && (d.texture_resource >= resources.size() ||
                          resources[d.texture_resource].kind != UploadResourceKind::texture)))
            return fail(d.name, "invalid texture binding");
        const auto& p = d.pipeline;
        if (static_cast<unsigned>(p.alpha_test) > static_cast<unsigned>(sm::CompareOp::always) ||
            static_cast<unsigned>(p.depth_test) > static_cast<unsigned>(sm::CompareOp::always) ||
            static_cast<unsigned>(p.blend_src) > static_cast<unsigned>(sm::BlendFactor::one_minus_dst_color) ||
            static_cast<unsigned>(p.blend_dst) > static_cast<unsigned>(sm::BlendFactor::one_minus_dst_color) ||
            static_cast<unsigned>(p.blend_op) > static_cast<unsigned>(sm::BlendOp::max) ||
            static_cast<unsigned>(p.color_write) > static_cast<unsigned>(sm::ColorWrite::rgba) ||
            static_cast<unsigned>(p.cull) > static_cast<unsigned>(sm::Cull::front) || p.alpha_ref > 255)
            return fail(d.name, "invalid pipeline state");
    }
    return true;
}

bool record_car_commands(const PreparedCarScene& scene, const RenderOptions& options,
                         const RenderLimits& limits, std::size_t generated_texture_source,
                         RecordedCommands& commands, std::string& error) {
    commands = RecordedCommands{};
    error.clear();
    try {
        RecordedCommands out;
        if (!frame_state(options, limits, out, error) ||
            !build_car_upload_table(scene, generated_texture_source, out.owning_uploads(), error)) return false;
        std::uint64_t triangles = 0;
        for (const auto& mesh : scene.meshes) triangles += mesh.triangles.size();
        if (!triangle_limits(triangles, prepared_draw_triangles(scene), limits, error)) return false;
        const ResourceMap resources(out.owning_uploads(), scene.meshes.size(), scene.textures.size(), "car ");
        PreparedMeshInstances copies;
        std::vector<std::uint32_t> order;
        if (!prepared_mesh_instances(scene, copies, error) ||
            !prepared_draw_order(scene, options.material_state == MaterialStateMode::retail,
                                 order, nullptr, error)) return false;
        for (const auto group : order) {
            const auto& source = scene.draws[group];
            if (!source.drawable || source.index_count == 0) continue;
            for (std::uint64_t c = 0; c < copies.copies(source.mesh); ++c) {
                RecordedDraw draw;
                draw.group = group;
                draw.window_slot=source.window_slot;
                draw.mesh = source.mesh;
                if (copies.instanced) {
                    draw.instance = copies.order[copies.first[source.mesh] + static_cast<std::size_t>(c)];
                    std::copy(std::begin(scene.instances[draw.instance].transform),
                              std::end(scene.instances[draw.instance].transform), draw.placement.rows);
                    const auto slot=scene.instances[draw.instance].part_slot;
                    draw.vehicle_window_layer=source.material_key_hash==0x02A05578U &&
                        (slot==20U || slot==21U);
                }
                draw.name = "car group " + std::to_string(group) + " copy " +
                    (draw.instance == kNoHandle ? "authored" : std::to_string(draw.instance));
                const std::size_t override_texture =
                    draw.instance != kNoHandle && source.texture_hash == kBrakeGlobalHash
                        ? scene.instances[draw.instance].brake_left_texture : kNoHandle;
                const auto* texture = override_texture != kNoHandle
                    ? &scene.textures[override_texture]
                    : source.binding == BindingKind::resolved
                        ? &scene.textures[source.texture] : nullptr;
                auto effective_options=options;
                effective_options.car_shading = options.car_shading && source.shading.gates[0]!=0;
                if (effective_options.car_shading) draw.material.surface=source.shading;
                if (!buffers(scene.meshes[source.mesh], source, resources, draw, error) ||
                    !pipeline(draw, false, texture, source.flags, source.texture_hash, effective_options, error)) return false;
                // WINDOWDEFROST and other authored images remain genuine
                // glass when the material is WINDSHIELD or WINDOWMASK.
                draw.vehicle_window_layer|=draw.pipeline.blend &&
                    (source.material_key_hash==0x471A1DCAU || source.material_key_hash==0x3ED70C43U);
                if (override_texture != kNoHandle) {
                    draw.texture_resource = resources.textures[override_texture];
                }
                if (draw.instance != kNoHandle)
                    draw.material.alpha[3] = static_cast<float>(scene.instances[draw.instance].lamp_mode);
                out.owning_draws().push_back(std::move(draw));
            }
        }
        commands = std::move(out);
        return true;
    } catch (const std::bad_alloc&) {
        error = "not enough memory for car draw commands";
        return false;
    }
}

bool record_track_commands(const PreparedTrackScene& scene, const TrackDrawList& list,
                           const RenderOptions& options, const RenderLimits& limits,
                           RecordedCommands& commands, std::string& error,
                           const std::vector<std::size_t>& model_meshes) {
    commands = RecordedCommands{};
    error.clear();
    try {
        RecordedCommands out;
        if (!frame_state(options, limits, out, error) ||
            !build_track_upload_table(scene, out.owning_uploads(), error) ||
            !validate_track_draw_list(scene, list, error)) return false;
        std::uint64_t triangles = 0;
        for (const auto& mesh : scene.region.meshes) triangles += mesh.triangles.size();
        std::uint64_t submitted = list.cost.triangles;
        if (options.sky && scene.sky_mesh != kNoHandle)
            for (const auto& draw : scene.region.draws)
                if (draw.mesh == scene.sky_mesh && draw.drawable &&
                    draw.binding == BindingKind::resolved) submitted += draw.index_count/3;
        if (!triangle_limits(triangles, submitted, limits, error)) return false;
        const ResourceMap resources(out.owning_uploads(), scene.region.meshes.size(), scene.region.textures.size(), "track ");
        if (options.sky && scene.sky_mesh != kNoHandle) {
            for (std::size_t group = 0; group < scene.region.draws.size(); ++group) {
                const auto& source = scene.region.draws[group];
                if (source.mesh != scene.sky_mesh || !source.drawable ||
                    source.binding != BindingKind::resolved) continue;
                RecordedDraw draw;
                // The sky is one placed copy, numbered one past the scenery
                // instances so a prepared package can hold its placement.
                draw.group = group; draw.mesh = source.mesh;
                draw.instance = scene.instances.size();
                draw.name = "track group " + std::to_string(group) + " copy " + std::to_string(draw.instance);
                const auto& t = scene.sky_transform;
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t j = 0; j < 3; ++j) draw.placement.rows[i*4+j] = t.linear[i*3+j];
                    draw.placement.rows[12+i] = t.translation[i];
                }
                auto sky_options = options;
                sky_options.material_state = MaterialStateMode::retail;
                sky_options.cull = CullMode::none;
                sky_options.texture_filter = TextureFilterMode::legacy;
                if (!pipeline(draw,true,&scene.region.textures[source.texture],0,source.texture_hash,sky_options,error)) return false;
                const char* variant = draw.pipeline.name;
                draw.program = nullptr;
                for (const auto& program : sm::kPrograms)
                    if (std::strcmp(program.name, "sky_textured") == 0) draw.program = &program;
                if (!draw.program) { error = "sky shader is missing"; return false; }
                if (!buffers(scene.region.meshes[source.mesh], source, resources, draw, error)) return false;
                bool found_variant = false;
                for (std::size_t i = 0; i < draw.program->variant_count; ++i)
                    if (std::strcmp(draw.program->variants[i].name,variant)==0) {
                        draw.pipeline=draw.program->variants[i];
                        found_variant = true;
                        break;
                    }
                if (!found_variant) {
                    error = std::string("sky shader variant missing: ") + variant;
                    return false;
                }
                out.owning_draws().push_back(std::move(draw));
            }
        }
        const auto sky_count = out.owning_draws().size();
        std::size_t sky_position = kNoHandle;
        for (const auto& entry : list.entries) {
            const auto& source = scene.region.draws[entry.draw];
            if (source.index_count == 0) continue;
            RecordedDraw draw;
            draw.group = entry.draw;
            draw.mesh = source.mesh;
            draw.instance = entry.instance;
            draw.name = "track group " + std::to_string(entry.draw) + " copy " + std::to_string(entry.instance);
            const auto& transform = scene.instances[entry.instance].transform;
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) draw.placement.rows[i*4+j] = transform.linear[i*3+j];
                draw.placement.rows[12+i] = transform.translation[i];
            }
            const auto* texture = source.binding == BindingKind::resolved ? &scene.region.textures[source.texture] : nullptr;
            auto surface_options=options;
            const bool wet_world=texture && options.material_state==MaterialStateMode::retail &&
                !options.reflection_pass && track_vertex_format(scene.region.meshes[source.mesh].vertex_format_flags).mask==0x40;
            const auto world_mask=track_vertex_format(scene.region.meshes[source.mesh].vertex_format_flags).mask;
            if(wet_world || (texture && texture->mip_count>1 &&
                options.material_state==MaterialStateMode::retail && (world_mask==0 || world_mask==0x40)))
                surface_options.texture_filter=TextureFilterMode::linear;
            if (!buffers(scene.region.meshes[source.mesh], source, resources, draw, error) ||
                !pipeline(draw, true, texture, 0, source.texture_hash, surface_options, error)) return false;
            track_uv_material(draw.material,texture,options);
            if(wet_world)draw.material.fallback[3]=7.0F;
            draw.material.environment_min[3] =
                track_vertex_format(scene.region.meshes[source.mesh].vertex_format_flags).mask == 0x40 ? 1.0F : 0.0F;
            // Native effect0 (0x40C890 selector), normal main-view base.
            // Marker6 bypasses generic directional shading and fast-effect
            // substitution. It does not select an alpha or sampler policy.
            if (texture && options.material_state == MaterialStateMode::retail &&
                !options.reflection_pass &&
                track_vertex_format(scene.region.meshes[source.mesh].vertex_format_flags).mask == 0)
                draw.material.fallback[3] = 6.0F;
            if (sky_position == kNoHandle && draw.pipeline.blend)
                sky_position = out.owning_draws().size();
            out.owning_draws().push_back(std::move(draw));
        }
        // WorldObject models have no scenery instance. Prepare their immutable
        // resources once; the owner supplies the animation-node placement.
        for(auto mesh:model_meshes) {
            if(mesh>=scene.region.meshes.size()){error="world model mesh outside scene";return false;}
            for(std::size_t group=0;group<scene.region.draws.size();++group) {
                const auto& source=scene.region.draws[group];
                if(source.mesh!=mesh||!source.drawable||!source.index_count)continue;
                RecordedDraw draw;draw.group=group;draw.mesh=mesh;draw.instance=kNoHandle;
                draw.name="world model group "+std::to_string(group);
                const auto* texture=source.binding==BindingKind::resolved?&scene.region.textures[source.texture]:nullptr;
                if(!buffers(scene.region.meshes[mesh],source,resources,draw,error)||
                   !pipeline(draw,true,texture,0,source.texture_hash,options,error))return false;
                track_uv_material(draw.material,texture,options);
                if(texture&&options.material_state==MaterialStateMode::retail&&
                   track_vertex_format(scene.region.meshes[mesh].vertex_format_flags).mask==0)
                    draw.material.fallback[3]=6.F;
                out.owning_draws().push_back(std::move(draw));
            }
        }
        if (sky_position == kNoHandle) sky_position = out.owning_draws().size();
        std::rotate(out.owning_draws().begin(), out.owning_draws().begin()+sky_count,
                    out.owning_draws().begin()+sky_position);
        if (options.wet_road_reflections && options.wet_lamps &&
            !append_wet_lamp_uploads(*options.wet_lamps, out.owning_uploads(), error)) return false;
        if (options.wet_road_reflections &&
            !record_track_reflections(scene, options, out.owning_uploads(), out.reflections, error)) return false;
        commands = std::move(out);
        return true;
    } catch (const std::bad_alloc&) {
        error = "not enough memory for track draw commands";
        return false;
    }
}

std::size_t RecordedCommands::reflection_draw_count() const {
    if (!generation_valid()) throw std::logic_error("expired command generation");
    return source_ ? source_->reflection_draw_count() : reflections.size();
}
const RecordedDraw& RecordedCommands::reflection_draw(std::size_t i) const {
    if (!generation_valid()) throw std::logic_error("expired command generation");
    return source_ ? source_->reflection_draw(i) : reflections.at(i);
}
bool record_track_reflections(const PreparedTrackScene& scene, const RenderOptions& supplied_options,
                              const UploadTable& uploads, std::vector<RecordedDraw>& draws,
                              std::string& error, bool cull, const TrackResidency* residency,
                              const TrackReflectionCache* cache) {
    draws.clear();
    auto options = supplied_options;
    options.texture_filter = TextureFilterMode::legacy;
    std::vector<TrackDrawListEntry> entries;
    if (!track_reflection_entries(scene, options, entries, error, cache, cull, residency)) return false;
    const ResourceMap resources(uploads, scene.region.meshes.size(), scene.region.textures.size(), "track ");
    for (const auto& entry : entries) {
        const auto& source = scene.region.draws[entry.draw];
        const auto& instance = scene.instances[entry.instance];
        RecordedDraw draw;
        draw.group = entry.draw; draw.mesh = source.mesh; draw.instance = entry.instance;
        draw.name = "reflection group " + std::to_string(entry.draw) + " copy " + std::to_string(entry.instance);
        const auto transform = track_reflection_transform(instance);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) draw.placement.rows[i*4+j] = transform.linear[i*3+j];
            draw.placement.rows[12+i] = transform.translation[i];
        }
        const auto* texture = source.binding == BindingKind::resolved ? &scene.region.textures[source.texture] : nullptr;
        auto surface_options = options;
        const bool native_world = texture && options.material_state == MaterialStateMode::retail &&
            track_vertex_format(scene.region.meshes[source.mesh].vertex_format_flags).mask == 0;
        if (native_world) surface_options.texture_filter = TextureFilterMode::linear;
        if (!buffers(scene.region.meshes[source.mesh], source, resources, draw, error) ||
            !pipeline(draw, true, texture, 0, source.texture_hash, surface_options, error)) return false;
        track_uv_material(draw.material,texture,options);
        // Native world.efx in the reflection target, including doubled alpha.
        // Distinct from the main-world marker and the wet receiver marker.
        if (native_world) draw.material.fallback[3] = 8.0F;
        draws.push_back(std::move(draw));
    }
    return record_lamp_reflections(options, uploads, draws, error);
}
bool record_lamp_reflections(const RenderOptions& options, const UploadTable& uploads,
                             std::vector<RecordedDraw>& draws, std::string& error,
                             const CameraFrame* camera) {
    if (options.wet_lamps) {
        const auto& lamps = *options.wet_lamps;
        std::size_t resource = kNoHandle;
        // The lamp block is appended to the upload table. Reverse lookup
        // preserves the old last-match rule without scanning every car/track
        // resource on every frame.
        for (std::size_t i = uploads.resources.size(); i > 0; --i)
            if (uploads.resources[i-1].name == "wet lamp vertices") { resource = i-1; break; }
        if (resource == kNoHandle) { error = "lamp uploads missing"; return false; }
        CameraFrame local_camera;
        if (!camera) {
            if (!make_camera_frame(options.camera, options.width, options.height, local_camera, error)) return false;
            camera = &local_camera;
        }
        RecordedDraw prototype;
        bool prepared=false;
        for (std::size_t n = 0; n < lamps.lights.size(); ++n) {
            TrackTransform placement;
            std::uint8_t alpha;
            if (!wet_road_lamp_placement(lamps.lights[n],*camera,options.width,placement,alpha)) continue;
            if (!prepared) {
                prototype.vertex_resource = resource; prototype.index_resource = resource+1; prototype.texture_resource = resource+2;
                prototype.vertex_count = 4; prototype.index_count = 6;
                auto unlit = options; unlit.cull = CullMode::none;
                unlit.texture_filter = TextureFilterMode::legacy;
                if (!pipeline(prototype, true, &lamps.texture, 0, lamps.texture.hash, unlit, error)) return false;
                for (std::size_t i = 0; i < prototype.program->variant_count; ++i)
                    if (std::strcmp(prototype.program->variants[i].name, "additive") == 0) prototype.pipeline = prototype.program->variants[i];
                prototype.material.alpha[3]=5; // Same world.efx RGBA sprite as the direct light.
                for(unsigned k=0;k<3;++k)prototype.material.environment_color[k]=lamps.vertices[0].color[k];
                prototype.material.environment_range[3] = 1; // Unlit effect sprite.
                prepared=true;
            }
            RecordedDraw draw=prototype;draw.name="wet lamp "+std::to_string(n);
            draw.material.alpha[0]=float(alpha)/255;
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) draw.placement.rows[i*4+j] = placement.linear[i*3+j];
                draw.placement.rows[12+i] = placement.translation[i];
            }
            if (draws.size() >= 4096) { error = "lamp reflection capacity exceeded"; return false; }
            draws.push_back(std::move(draw));
        }
    }
    return true;
}

bool reserve_draw_uniforms(const RecordedCommands& commands, MemoryArena& arena,
                           ArenaAllocation& allocation, std::string& error) {
    if (!commands.generation_valid()) { error = "expired command generation"; return false; }
    if (commands.draw_count() > (kMaxUploadResourceBytes / kDekoUniformBufferAlignment - 1) / 2) {
        error = "draw uniforms exceed one GPU memory block";
        return false;
    }
    const auto bytes = (1 + 2 * static_cast<std::uint64_t>(commands.draw_count())) * kDekoUniformBufferAlignment;
    const auto refusal = arena.allocate(bytes, kDekoUniformBufferAlignment, allocation);
    if (refusal != ArenaRefusal::none) {
        error = std::string("draw uniforms: ") + arena_refusal_name(refusal);
        return false;
    }
    error.clear();
    return true;
}
bool validate_prepared_dynamic_prefix(const std::vector<const RecordedDraw*>& definitions,
                                      const RecordedCommands& next, std::string& error) {
    const auto track=next.static_track_draw_count(),total=next.draw_count();
    if(track>total || total-track>definitions.size()) {
        error="prepared dynamic prefix exceeded capacity";return false;
    }
    // A disappearing start crowd retires a suffix. Every remaining slot must
    // keep its original identity; insertion/reordering is still refused.
    for(std::size_t i=track;i<total;++i) {
        const auto view=next.draw_view(i);
        if(view.track_instance || &view.definition!=definitions[i-track]) {
            error="prepared dynamic definition changed";return false;
        }
    }
    return true;
}

} // namespace nfsu
