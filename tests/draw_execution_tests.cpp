#include "nfsu/draw_execution.h"
#include "nfsu/track_reflections.h"
#include "nfsu/deko_texture_layout.h"
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

int main() {
    using namespace nfsu;
    namespace sm = shader_manifest;
    MeshVertex vertices[4]{};
    std::uint16_t indices[] = {0, 1, 2, 0, 1, 2};
    RecordedCommands good;
    good.width = 1280; good.height = 720; good.clear_color[3] = 255;
    UploadResource v;
    v.name = "fixture vertices"; v.kind = UploadResourceKind::vertex_buffer;
    v.data = reinterpret_cast<const unsigned char*>(vertices);
    v.bytes = 3 * sizeof(MeshVertex); v.element_bytes = sizeof(MeshVertex); v.elements = 3;
    UploadResource idx;
    idx.name = "fixture indices"; idx.kind = UploadResourceKind::index_buffer;
    idx.data = reinterpret_cast<const unsigned char*>(indices);
    idx.bytes = sizeof indices; idx.element_bytes = 2; idx.elements = 6;
    good.owning_uploads().resources = {v, idx};
    RecordedDraw d;
    d.name = "fixture draw"; d.vertex_resource = 0; d.index_resource = 1;
    d.vertex_count = 3; d.index_count = 3;
    for (const auto& p : sm::kPrograms)
        if (std::string(p.name) == "car_fallback") { d.program = &p; d.pipeline = p.variants[0]; }
    good.owning_draws().push_back(d);
    int failures = 0;
    std::string error;
    const auto check = [&](bool ok, const char* name) {
        if (!ok) { std::printf("FAIL: %s (%s)\n", name, error.c_str()); ++failures; }
    };
    check(validate_recorded_commands(good, error), "valid fixture");
    {
        unsigned char authored[40]{};
        UploadResource mip;mip.kind=UploadResourceKind::texture;mip.name="authored BC mips";
        mip.data=authored;mip.bytes=sizeof authored;
        check(check_texture_upload_format(TextureUploadFormat::dxt1,8,4,40,mip.texture,error,4),
              "BC8x4 chain is16+8+8+8 bytes");
        const unsigned widths[]={8,4,2,1},heights[]={4,2,1,1},offsets[]={0,16,24,32};
        for(unsigned level=0;level<4;++level) {
            TextureCopyPlan copy;
            check(plan_texture_copy(mip,copy,error,level) && copy.width==widths[level] &&
                  copy.height==heights[level] && copy.source_offset==offsets[level] &&
                  copy.rows==1 && copy.row_pitch_bytes==32 && copy.staging_bytes==32 && copy.padded,
                  "each tiny BC mip has exact source span and aligned copy");
        }
        TextureCopyPlan copy;
        check(!plan_texture_copy(mip,copy,error,4),"refuse out-of-range mip copy");
        auto malformed=mip;malformed.bytes=39;
        check(!plan_texture_copy(malformed,copy,error,0),"refuse truncated mip chain before copying");
        TextureUploadShape bad;
        check(!check_texture_upload_format(TextureUploadFormat::dxt1,8,4,48,bad,error,5),
              "refuse levels beyond1x1");
        check(deko_texture_needs_one_gob(mip.texture),"mip tail uses safe one-GOB layout");
        auto c=good;c.owning_uploads().resources.push_back(mip);DrawExecutionPlan plan;
        check(plan_draw_execution(c,plan,error) && plan.staging_bytes==3*32+40+4*(32+31) && plan.staging_allocations==5,
              "staging includes the whole chain and every padded tail allocation");
    }
    const auto refuse = [&](const char* name, const char* expected,
                            const std::function<void(RecordedCommands&)>& mutate) {
        auto c = good; mutate(c);
        check(!validate_recorded_commands(c, error) && error.find(expected) != std::string::npos, name);
    };
    refuse("zero width", "invalid viewport", [](auto& c) { c.width = 0; });
    refuse("zero height", "invalid viewport", [](auto& c) { c.height = 0; });
    refuse("width 16385", "invalid viewport", [](auto& c) { c.width = 16385; });
    refuse("height 16385", "invalid viewport", [](auto& c) { c.height = 16385; });
    auto boundary = good; boundary.width = boundary.height = 16384;
    check(validate_recorded_commands(boundary, error), "viewport 16384 accepted");
    refuse("null program", "unknown shader", [](auto& c) { c.owning_draws()[0].program = nullptr; });
    refuse("vertex resource missing", "buffer resource", [](auto& c) { c.owning_draws()[0].vertex_resource = 20; });
    refuse("index resource missing", "buffer resource", [](auto& c) { c.owning_draws()[0].index_resource = 20; });
    refuse("index range past end", "vertex or index range", [](auto& c) { c.owning_draws()[0].index_count = 9; });
    refuse("vertex count mismatch", "vertex or index range", [](auto& c) { c.owning_draws()[0].vertex_count = 2; });
    refuse("zero indices", "vertex or index range", [](auto& c) { c.owning_draws()[0].index_count = 0; });
    // Six available indices keep this inside the buffer: only the triangle
    // boundary check rejects first_index=1 (the old test masked that guard).
    refuse("first index unaligned", "vertex or index range", [](auto& c) { c.owning_draws()[0].first_index = 1; });
    refuse("index count unaligned", "vertex or index range", [](auto& c) { c.owning_draws()[0].index_count = 2; });
    refuse("base vertex outside buffer", "index references missing vertex", [](auto& c) { c.owning_draws()[0].first_vertex = 1; });
    boundary=good;
    boundary.owning_uploads().resources[0].elements=4;
    boundary.owning_uploads().resources[0].bytes=4*sizeof(MeshVertex);
    boundary.owning_draws()[0].vertex_count=4;boundary.owning_draws()[0].first_vertex=1;
    check(validate_recorded_commands(boundary,error),"shared indices address a later pose exactly to buffer end");
    boundary.owning_draws()[0].first_vertex=0xffffffffU;
    check(!validate_recorded_commands(boundary,error),"base vertex cannot wrap signed GPU offset");
    boundary = good; boundary.owning_draws()[0].first_index = 3;
    check(validate_recorded_commands(boundary, error), "index range ending exactly at buffer end");
    refuse("swapped buffer kinds", "vertex or index range", [](auto& c) {
        c.owning_uploads().resources[0].kind = UploadResourceKind::index_buffer;
        c.owning_uploads().resources[1].kind = UploadResourceKind::vertex_buffer;
    });
    refuse("vertex stride mismatch", "vertex or index range", [](auto& c) {
        c.owning_uploads().resources[0].element_bytes = 40; c.owning_uploads().resources[0].bytes = 120;
    });
    refuse("index stride mismatch", "vertex or index range", [](auto& c) {
        c.owning_uploads().resources[1].element_bytes = 4; c.owning_uploads().resources[1].elements = 3;
    });
    refuse("fallback texture binding", "texture binding", [](auto& c) { c.owning_draws()[0].texture_resource = 0; });
    refuse("null payload", "invalid upload", [](auto& c) { c.owning_uploads().resources[0].data = nullptr; });
    refuse("zero upload bytes", "invalid upload", [](auto& c) {
        auto unused = c.owning_uploads().resources[0]; unused.bytes = unused.elements = 0;
        c.owning_uploads().resources.push_back(unused);
    });
    refuse("invalid resource kind", "invalid buffer", [](auto& c) {
        auto unused = c.owning_uploads().resources[0];
        unused.kind = static_cast<UploadResourceKind>(255); c.owning_uploads().resources.push_back(unused);
    });
    refuse("zero element size", "invalid buffer", [](auto& c) { c.owning_uploads().resources[0].element_bytes = 0; });
    refuse("buffer shape mismatch", "invalid buffer", [](auto& c) { c.owning_uploads().resources[0].bytes = 1; });
    refuse("oversized payload", "invalid upload", [](auto& c) { c.owning_uploads().resources[0].bytes = kMaxUploadResourceBytes + 1; });
    refuse("oversized elements", "invalid buffer", [](auto& c) { c.owning_uploads().resources[0].elements = kMaxUploadResourceBytes; });
    for (std::size_t i : {std::size_t{0}, std::size_t{2}}) {
        indices[i] = 3;
        check(!validate_recorded_commands(good, error) && error.find("missing vertex") != std::string::npos,
              i == 0 ? "first index value checked" : "last index value checked");
        indices[i] = static_cast<std::uint16_t>(i);
    }
    const auto state = [&](const char* name, const std::function<void(sm::Variant&)>& mutate) {
        refuse(name, "invalid pipeline", [&](auto& c) { mutate(c.owning_draws()[0].pipeline); });
    };
    state("alpha comparison bound", [](auto& p) { p.alpha_test = static_cast<sm::CompareOp>(255); });
    state("depth comparison bound", [](auto& p) { p.depth_test = static_cast<sm::CompareOp>(255); });
    state("blend source bound", [](auto& p) { p.blend_src = static_cast<sm::BlendFactor>(255); });
    state("blend destination bound", [](auto& p) { p.blend_dst = static_cast<sm::BlendFactor>(255); });
    state("blend operation bound", [](auto& p) { p.blend_op = static_cast<sm::BlendOp>(255); });
    state("color write bound", [](auto& p) { p.color_write = static_cast<sm::ColorWrite>(255); });
    state("cull bound", [](auto& p) { p.cull = static_cast<sm::Cull>(255); });
    state("alpha reference bound", [](auto& p) { p.alpha_ref = 256; });

    std::vector<unsigned char> pixels(512 * 512 * 4);
    const auto texture = [&](std::uint32_t w, std::uint32_t h) {
        UploadResource r; r.name = "fixture texture"; r.kind = UploadResourceKind::texture;
        r.data = pixels.data(); r.bytes = std::uint64_t{w} * h * 4;
        check(check_texture_upload_format(TextureUploadFormat::rgba8, w, h, r.bytes, r.texture, error),
              "texture fixture shape");
        return r;
    };
    auto textured = good;
    textured.owning_uploads().resources.push_back(texture(8, 2));
    for (const auto& p : sm::kPrograms)
        if (std::string(p.name) == "car_textured") {
            textured.owning_draws()[0].program = &p; textured.owning_draws()[0].pipeline = p.variants[0];
        }
    textured.owning_draws()[0].texture_resource = 2;
    check(validate_recorded_commands(textured, error), "valid textured fixture");
    const auto bad_texture = [&](const char* name, const char* expected,
                                const std::function<void(RecordedCommands&)>& mutate) {
        auto c = textured; mutate(c);
        check(!validate_recorded_commands(c, error) && error.find(expected) != std::string::npos, name);
    };
    bad_texture("texture row mismatch", "texture shape", [](auto& c) { c.owning_uploads().resources[2].texture.row_bytes = 1; });
    bad_texture("texture bytes mismatch", "texture shape", [](auto& c) { c.owning_uploads().resources[2].texture.bytes = 1; });
    bad_texture("texture binding to vertex buffer", "texture binding", [](auto& c) { c.owning_draws()[0].texture_resource = 0; });
    bad_texture("texture binding missing", "texture binding", [](auto& c) { c.owning_draws()[0].texture_resource = kNoHandle; });
    bad_texture("texture binding out of range", "texture binding", [](auto& c) { c.owning_draws()[0].texture_resource = 3; });

    TextureCopyPlan copy;
    auto r = texture(512, 512);
    check(plan_texture_copy(r, copy, error) && copy.row_pitch_bytes == 2048 &&
          copy.layer_stride_bytes == 0 && copy.staging_bytes == 1048576 && !copy.padded,
          "body copy pitch is 2048 BYTES and layer stride is zero");
    r = texture(128, 64);
    check(plan_texture_copy(r, copy, error) && copy.row_pitch_bytes == 512 &&
          copy.layer_stride_bytes == 0 && copy.staging_bytes == 32768 && !copy.padded,
          "128x64 copy pitch is 512 BYTES");
    r = texture(3, 2);
    check(plan_texture_copy(r, copy, error) && copy.row_pitch_bytes == 32 &&
          copy.layer_stride_bytes == 0 && copy.staging_bytes == 64 && copy.padded,
          "narrow copy has padded byte pitch");
    // Model the copy engine's source address calculation with visibly
    // different rows. A pitch/4 regression reads padding/the wrong row.
    std::vector<unsigned char> staged(64, 0);
    for (unsigned y = 0; y < 2; ++y) {
        std::memset(pixels.data() + y*12, 17 + y*36, 12);
        std::memcpy(staged.data() + y*32, pixels.data() + y*12, 12);
    }
    check(copy.row_pitch_bytes <= 52 &&
          std::memcmp(staged.data() + copy.row_pitch_bytes, pixels.data() + 12, 12) == 0,
          "copy engine reads second padded row intact");
    for (const auto format : {TextureUploadFormat::dxt1, TextureUploadFormat::dxt3}) {
        auto native = r;
        native.bytes = format == TextureUploadFormat::dxt1 ? 32 : 64;
        check(check_texture_upload_format(format, 5, 7, native.bytes, native.texture, error),
              "partial DXT edge blocks are accepted");
        check(plan_texture_copy(native, copy, error) && copy.row_pitch_bytes == 32 &&
              copy.staging_bytes == 64, "DXT copy counts block rows, not pixel rows");
        native.bytes -= 1;
        check(!plan_texture_copy(native, copy, error), "truncated DXT block is refused");
    }
    // One GOB is 64 bytes wide and eight physical rows high. Model the
    // inter-GOB address (the intra-GOB permutation is identical on both
    // sides). Give every byte a unique source index, including partial rows.
    // The original base-level two-GOB transfer skips alternate columns and
    // writes beyond the allocated image; it must fail this round trip.
    error.clear();
    const auto gob_address = [](std::uint64_t x, std::uint64_t y,
                                std::uint64_t width_gobs, std::uint64_t tile_gobs) {
        return ((y/(8*tile_gobs)*width_gobs+x/64)*tile_gobs+y/8%tile_gobs)*512
            + y%8*64+x%64;
    };
    TextureUploadShape banner;
    check(check_texture_upload_format(TextureUploadFormat::dxt1,128,32,2048,banner,error)
          && deko_texture_needs_one_gob(banner),"retail banner eight-block-row layout");
    for (const auto format : {TextureUploadFormat::rgba8, TextureUploadFormat::dxt1,
                             TextureUploadFormat::dxt3}) {
        for (const auto rows : {1U, 5U, 6U, 7U, 8U, 9U, 16U, 32U, 128U}) {
            for (const auto width : {1U, 32U, 128U}) {
                const auto compressed = format != TextureUploadFormat::rgba8;
                const auto height = compressed ? rows*4-1 : rows;
                const auto block_bytes = format == TextureUploadFormat::rgba8 ? 4U :
                    format == TextureUploadFormat::dxt1 ? 8U : 16U;
                const auto row_bytes = std::uint64_t{compressed ? (width+3)/4 : width}*block_bytes;
                TextureUploadShape shape;
                check(check_texture_upload_format(format,width,height,row_bytes*rows,shape,error),
                      "block-linear model fixture shape");
                // deko3d 0.5.0 automatic height, independently modeled in GOBs.
                const auto desired_gobs = (rows+rows/2+7)/8;
                unsigned automatic_gobs = 1;
                while (automatic_gobs < 16 && automatic_gobs*2 <= desired_gobs)
                    automatic_gobs *= 2;
                unsigned level_gobs = automatic_gobs;
                while (level_gobs > 1 && rows <= 8*(level_gobs/2)) level_gobs /= 2;
                const auto width_gobs = (row_bytes+63)/64;
                const auto image_bytes = width_gobs*((rows+8*level_gobs-1)/(8*level_gobs))
                    *level_gobs*512;
                const auto round_trip = [&](unsigned transfer_gobs) {
                    std::vector<std::uint64_t> image(static_cast<std::size_t>(image_bytes),~std::uint64_t{0});
                    for (unsigned y=0;y<rows;++y) for (std::uint64_t x=0;x<row_bytes;++x) {
                        const auto at = gob_address(x,y,width_gobs,transfer_gobs);
                        if (at >= image.size()) return false;
                        image[static_cast<std::size_t>(at)] = y*row_bytes+x;
                    }
                    for (unsigned y=0;y<rows;++y) for (std::uint64_t x=0;x<row_bytes;++x)
                        if (image[static_cast<std::size_t>(gob_address(x,y,width_gobs,level_gobs))]
                            != y*row_bytes+x) return false;
                    return true;
                };
                const auto custom = deko_texture_needs_one_gob(shape);
                check(round_trip(custom ? 1U : automatic_gobs),
                      "explicit small-height layout transfers every block byte inside its image");
                if (width_gobs > 1 && rows >= 6 && rows <= 8)
                    check(!round_trip(automatic_gobs),
                          "original automatic layout reproduces skipped columns or out-of-image writes");
                if (rows < 6 || rows > 8)
                    check(!custom,"unaffected physical heights retain automatic layout");
            }
        }
    }
    // A complete32x32 RGBA mip chain occupies14 GOBs, not one128-row
    // allocation per level. This regression reproduces the campaign estimate
    // which demanded a larger cap despite the backend using one-GOB tails.
    UploadResource mip_bound; mip_bound.kind=UploadResourceKind::texture;
    mip_bound.name="one-GOB chain";mip_bound.bytes=5460;
    check(check_texture_upload_format(TextureUploadFormat::rgba8,32,32,5460,
        mip_bound.texture,error,6),"known mip chain shape");
    std::uint64_t tight=0,loose=0,tight_alignment=0,loose_alignment=0;
    check(deko_texture_image_bound(mip_bound,tight,tight_alignment,error) &&
        bounded_image_layout(mip_bound,loose,loose_alignment,error) &&
        tight==7168 && tight_alignment==loose_alignment && loose>tight,
        "one-GOB mip bound loses the known layout or retains per-level128-row padding");
    mip_bound.bytes--;
    check(!deko_texture_image_bound(mip_bound,tight,tight_alignment,error) && !tight && !tight_alignment,
        "specialized image bound accepted an invalid chain");
    error.clear();
    r.texture.row_bytes = 1;
    copy.row_pitch_bytes = 99;
    check(!plan_texture_copy(r, copy, error) && copy.row_pitch_bytes == 0, "copy refusal resets plan");
    r = texture(1, 150000000); // Size-only fixture; planner never reads pixels.
    check(!plan_texture_copy(r, copy, error) && error.find("block limit") != std::string::npos,
          "padded byte product exceeds block limit");

    DrawExecutionPlan plan;
    check(plan_draw_execution(good, plan, error) && plan.uniform_bytes == 768 &&
          plan.staging_bytes == 64 && plan.descriptor_bytes == 128 && plan.sampler_offset == 64 &&
          plan.command_bytes == 77824, "executor size arithmetic");
    auto padded = textured; padded.owning_uploads().resources[2] = texture(3, 2);
    check(plan_draw_execution(padded, plan, error) && plan.staging_bytes == 215,
          "tight plus padded staging with alignment slack");
    check(plan_draw_execution(textured, plan, error) && plan.staging_bytes == 160,
          "aligned texture needs only tight staging");
    const auto execution_refuse = [&](const char* name, const char* expected,
                                     const std::function<void(RecordedCommands&)>& mutate) {
        auto c = good; mutate(c); plan.uniform_bytes = 99;
        check(!plan_draw_execution(c, plan, error) && error.find(expected) != std::string::npos &&
              plan.uniform_bytes == 0 && plan.command_bytes == 0 && plan.staging_bytes == 0, name);
    };
    execution_refuse("nonopaque clear", "opaque", [](auto& c) { c.clear_color[3] = 19; });
    execution_refuse("executor width", "1280x720", [](auto& c) { c.width = 1279; });
    execution_refuse("executor height", "1280x720", [](auto& c) { c.height = 721; });
    execution_refuse("4097 draws", "4096", [](auto& c) { c.owning_draws().resize(4097, c.owning_draws()[0]); });
    execution_refuse("16385 resources", "16384", [](auto& c) { c.owning_uploads().resources.resize(kDrawResourceCapacity+1, c.owning_uploads().resources[0]); });
    execution_refuse("2048 uniforms exceed budget", "transient", [](auto& c) { c.owning_draws().resize(2048, c.owning_draws()[0]); });
    auto many = good; many.owning_draws().resize(2047, many.owning_draws()[0]);
    check(plan_draw_execution(many, plan, error) && plan.uniform_bytes == 1048320,
          "2047 draws fit transient budget");
    many = good; many.owning_uploads().resources.resize(4096, many.owning_uploads().resources[0]);
    check(plan_draw_execution(many, plan, error) && plan.descriptor_bytes == 131136 &&
          plan.sampler_offset == 131072 && plan.command_bytes == 16846848,
          "4096 resources fit with separate sampler descriptor");
    check(validate_draw_update(good.owning_uploads(), good, 1, error), "same uploads can update draws");
    check(!validate_draw_update(good.owning_uploads(), good, 0, error), "update capacity refused");
    auto updated = good; updated.owning_uploads().resources[0].data = reinterpret_cast<const unsigned char*>(indices);
    check(!validate_draw_update(good.owning_uploads(), updated, 1, error), "changed borrowed payload refused");
    updated = good;
    updated.owning_uploads().resources[1].data = reinterpret_cast<const unsigned char*>(std::uintptr_t{1});
    check(!validate_draw_update(good.owning_uploads(), updated, 1, error), "changed index pointer refused before validation reads it");
    updated = good; updated.owning_uploads().resources.push_back(updated.owning_uploads().resources[0]);
    check(!validate_draw_update(good.owning_uploads(), updated, 1, error), "changed resource count refused");
    many = good; many.owning_uploads().resources.resize(8192, many.owning_uploads().resources[0]);
    check(plan_draw_execution(many, plan, error) && plan.descriptor_bytes == 262208,
          "8192 resources fit the track descriptor bound");
    many = good;many.owning_uploads().resources.resize(kDrawResourceCapacity,many.owning_uploads().resources[0]);
    check(plan_draw_execution(many,plan,error)&&plan.descriptor_bytes==524352&&plan.sampler_offset==524288,
          "complete zone backing keeps separate image and sampler descriptor ranges");
    // Two individually valid large textures must not overflow the staging
    // block together. The plan checks sizes without dereferencing payloads.
    many = good; many.owning_uploads().resources.push_back(texture(16384, 32768));
    many.owning_uploads().resources.push_back(many.owning_uploads().resources.back());
    check(!plan_draw_execution(many, plan, error) && error.find("staging exceeds") != std::string::npos,
          "aggregate staging block limit");
    // Exercise the actual recorder consumed by the Switch renderer. A
    // nonempty scenery reflection list cannot stand in for a lamp draw.
    error.clear();
    WetRoadLamps lamps;
    lamps.texture.hash = 0x3394FE62U;
    lamps.texture.width = lamps.texture.height = 1;
    lamps.texture.rgba = {255, 255, 255, 255};
    lamps.vertices[0].color[0]=110;lamps.vertices[0].color[1]=100;lamps.vertices[0].color[2]=75;
    // A reflected lamp 6 below and 8 ahead has facing 0.6. The type-9
    // sprite moves 4 towards the eye and interpolates opacity 110..150.
    CameraFrame lamp_camera;
    lamp_camera.eye={0,4,8};lamp_camera.right={1,0,0};
    lamp_camera.up={0,.8,-.6};lamp_camera.forward={0,-.6,-.8};
    WetRoadLamp lamp;
    lamp.position[2] = 2; lamp.reflected_height = -2; lamp.direction[2] = -1;
    lamps.lights.push_back(lamp);
    UploadTable lamp_uploads;
    check(append_wet_lamp_uploads(lamps, lamp_uploads, error), "lamp uploads prepare");
    RenderOptions lamp_options;
    lamp_options.wet_road_reflections = true;
    lamp_options.wet_lamps = &lamps;
    std::vector<RecordedDraw> lamp_draws;
    check(record_lamp_reflections(lamp_options, lamp_uploads, lamp_draws, error,&lamp_camera),
          "Switch lamp commands record");
    check(lamp_draws.size() == 1, "Switch recorder emits the visible lamp");
    if (lamp_draws.size() == 1) {
        const auto& draw = lamp_draws.front();
        check(draw.vertex_resource == 0 && draw.index_resource == 1 && draw.texture_resource == 2 &&
              draw.vertex_count == 4 && draw.index_count == 6,
              "Switch lamp binds its shared quad and flare texture");
        check(draw.material.environment_range[3] == 1 && draw.material.alpha[0] == 134.F/255 &&
              draw.material.alpha[3]==5 && draw.material.environment_color[0]==110 &&
              draw.material.environment_color[1]==100 && draw.material.environment_color[2]==75,
              "Switch lamp is unlit with the effect alpha");
        check(draw.pipeline.blend && draw.pipeline.blend_src == sm::BlendFactor::src_alpha &&
              draw.pipeline.blend_dst == sm::BlendFactor::one &&
              !draw.pipeline.depth_write && draw.pipeline.depth_test == sm::CompareOp::less_equal &&
              draw.pipeline.cull == sm::Cull::none,
              "Switch lamp uses additive blending, depth test and no depth writes");
        check(draw.placement.rows[14] == .4F && draw.placement.rows[13] == -3.2F,
              "Switch lamp uses the reflected height and type-9 eye offset");
    }
    // Resource lookup keeps the last matching upload, and shared lamp state
    // must not accidentally share the per-light placement or draw name.
    check(append_wet_lamp_uploads(lamps, lamp_uploads, error), "duplicate lamp uploads prepare");
    lamp.position[0] += 0.25F;
    lamps.lights.push_back(lamp);
    lamp_draws.clear();
    check(record_lamp_reflections(lamp_options, lamp_uploads, lamp_draws, error,&lamp_camera) &&
          lamp_draws.size() == 2, "two visible lamps record");
    if (lamp_draws.size() == 2) {
        const auto& a = lamp_draws[0]; const auto& b = lamp_draws[1];
        check(a.vertex_resource == 3 && b.vertex_resource == 3 &&
              a.index_resource == 4 && b.index_resource == 4 &&
              a.texture_resource == 5 && b.texture_resource == 5,
              "lamp lookup preserves last matching resource");
        check(a.name != b.name && a.placement.rows[12] != b.placement.rows[12],
              "lamp prototype preserves distinct placement and identity");
        check(a.material.alpha[0]==134.F/255 && b.material.alpha[0]==133.F/255 &&
              a.material.alpha[3]==5 && b.material.alpha[3]==5 &&
              a.material.environment_range[3] == b.material.environment_range[3],
              "lamp prototype shares the sprite but preserves each facing alpha");
    }
    lamps.lights.clear(); lamp_draws.clear();
    check(record_lamp_reflections(lamp_options, lamp_uploads, lamp_draws, error,&lamp_camera) && lamp_draws.empty(),
          "removing lamps removes Switch lamp draws");
    std::printf("draw execution validation: %d failures\n", failures);
    return failures ? 1 : 0;
}
