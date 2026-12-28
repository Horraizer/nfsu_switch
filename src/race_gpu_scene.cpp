#include "nfsu/stable_draw_order.h"
#include "nfsu/car_collision_hull.h"
#include "nfsu/m3_handling.h"
#include "nfsu/m3_gtr.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/memory_budget.h"
#include "grid_car_bank.h"
#include "nfsu/draw_execution.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>

namespace nfsu {
namespace {
bool add_car_state(UploadTable& table,const RenderTexture& texture,const char* prefix,std::string& error) {
    TextureUploadShape shape;
    if(!check_texture_upload_format(TextureUploadFormat::rgba8,texture.width,texture.height,
        texture.rgba.size(),shape,error,texture.mip_count))return false;
    UploadResource upload;
    upload.kind=UploadResourceKind::texture;
    upload.memory=UploadMemory::image;
    upload.name=prefix+std::to_string(texture.hash);
    upload.data=texture.rgba.data();upload.bytes=shape.bytes;
    upload.alignment=kTextureStagingAlignment;
    upload.element_bytes=shape.texel_bytes;upload.elements=shape.bytes/shape.texel_bytes;
    upload.texture_hash=texture.hash;upload.texture=shape;
    table.resources.push_back(std::move(upload));
    auto& totals=table.totals;
    ++totals.resources;++totals.textures;
    totals.texture_bytes+=shape.bytes;
    totals.largest_texture_bytes=std::max(totals.largest_texture_bytes,shape.bytes);
    return true;
}

std::uint8_t race_track_mask(const RaceSession& session,unsigned view,std::uint32_t pass) {
    const auto kind=session.is_drift()?3U:session.is_time_trial()?4U:0U;
    return static_cast<std::uint8_t>(track_view_context_mask(pass,view,kind,
        session.course().route.reverse?1U:0U));
}
RenderOptions race_render_options(bool sky) {
    RenderOptions options;
    options.sky = sky;
    options.width = 1280; options.height = 720;
    options.material_state = MaterialStateMode::retail;
    return options;
}

VehicleVec3 race_shadow_light(const std::vector<unsigned char>& globals, std::int16_t track_number) {
    constexpr VehicleVec3 fallback{-16384, 0, 7000};
    const auto tracks = parse_track_info_table(globals.data(),globals.size());
    const auto* track = tracks.ok() ? find_track_info(tracks,track_number) : nullptr;
    if (!track) return fallback;
    // 546598 selects by TrackInfo+70. 5462D0 aligns the 34202 payload,
    // 546310 takes the last matching key and admits type 2 only.
    const auto key = hull_u32(globals.data()+track->offset+0x70);
    RaceChunkPayload lights;
    std::vector<RaceTableIssue> issues;
    if (!key || !find_race_chunk(globals.data(),globals.size(),0x34202,lights,issues)) return fallback;
    const unsigned char* record = nullptr;
    for (auto at = (lights.begin+15)&~UINT64_C(15); at+0x110 <= lights.end; at+=0x110) {
        const auto* candidate = globals.data()+at;
        if (hull_u32(candidate+4) == key) record = candidate;
    }
    if (!record || hull_u32(record) != 2) return fallback;
    float position[3];
    std::memcpy(position,record+0x2c,sizeof position);
    for (const auto axis : position) if (!std::isfinite(axis)) return fallback;
    return {position[0],position[1],position[2]};
}
void append_car_resources(UploadTable& track, const UploadTable& car,
                          const char* prefix = "race-car/") {
    for (auto resource : car.resources) {
        resource.name = prefix + resource.name;
        track.resources.push_back(std::move(resource));
    }
    auto& a = track.totals; const auto& b = car.totals;
    a.resources += b.resources; a.vertex_buffers += b.vertex_buffers;
    a.index_buffers += b.index_buffers; a.textures += b.textures;
    a.generated_textures += b.generated_textures; a.vertex_bytes += b.vertex_bytes;
    a.index_bytes += b.index_bytes; a.texture_bytes += b.texture_bytes;
    a.generated_texture_bytes += b.generated_texture_bytes; a.empty_buffers += b.empty_buffers;
    a.largest_texture_bytes = std::max(a.largest_texture_bytes, b.largest_texture_bytes);
}
void rebase_car_draw(RecordedDraw& draw, std::size_t offset,
                     const char* prefix = "race-car/") {
    draw.name = prefix + draw.name;
    draw.vertex_resource += offset; draw.index_resource += offset;
    if (draw.texture_resource != kNoHandle) draw.texture_resource += offset;
}
void append_car_commands(RecordedCommands& track, const RecordedCommands& car) {
    const auto offset = track.owning_uploads().resources.size();
    append_car_resources(track.owning_uploads(), car.owning_uploads());
    for (auto draw : car.owning_draws()) {
        rebase_car_draw(draw, offset);
        track.owning_draws().push_back(std::move(draw));
    }
}
void append_shadow_commands(RecordedCommands& track, const RecordedCommands& shadow) {
    const auto offset = track.owning_uploads().resources.size();
    append_car_resources(track.owning_uploads(), shadow.owning_uploads(), "race-shadow/");
    for (auto draw : shadow.owning_draws()) {
        rebase_car_draw(draw, offset, "race-shadow/");
        track.owning_draws().push_back(std::move(draw));
    }
}

const std::array<MeshVertex,4*kRaceParticleAtlasCells>& particle_vertices() {
    static const auto vertices = [] {
        std::array<MeshVertex,4*kRaceParticleAtlasCells> result{};
        constexpr float x[4] = {-0.5F,0.5F,0.5F,-0.5F};
        constexpr float y[4] = {0.5F,0.5F,-0.5F,-0.5F};
        const auto fill=[&](const auto& layout) {
            for (unsigned frame=0; frame<layout.columns*layout.rows; ++frame) {
                for (unsigned i=0; i<4; ++i) {
                    auto& v = result[(layout.first_cell+frame)*4+i];
                    v.px=x[i]; v.py=y[i];
                    const bool left=x[i]<0, top=y[i]>0;
                    v.u=float(frame%layout.columns+!left)/layout.columns+
                        (left ? 0.5F : -0.5F)/layout.width;
                    v.v=float(frame/layout.columns+!top)/layout.rows+
                        (top ? 0.5F : -0.5F)/layout.height;
                    std::fill(std::begin(v.color),std::end(v.color),255);
                }
            }
        };
        for(const auto& layout:kRaceParticleAtlases)fill(layout);
        fill(kGrassWheelLayout);
        return result;
    }();
    return vertices;
}

const std::array<std::uint16_t,6*kRaceParticleAtlasCells>& particle_indices() {
    static const auto indices = [] {
        std::array<std::uint16_t,6*kRaceParticleAtlasCells> result{};
        constexpr std::array<unsigned,6> quad{0,1,2,0,2,3};
        for (unsigned cell = 0; cell < kRaceParticleAtlasCells; ++cell)
            for (unsigned i = 0; i < quad.size(); ++i)
                result[cell * quad.size() + i] = static_cast<std::uint16_t>(4 * cell + quad[i]);
        return result;
    }();
    return indices;
}

// All original cells retain their texel centers. Alpha and additive draws
// can each span multiple textures without changing their particle order.
// Keep water and smoke in their original texel rectangles. The last
// strip contains only debris and never enters the 64x64 water stamp cache.
constexpr unsigned kParticleSheetWidth=512, kParticleSheetHeight=576;
constexpr std::array<std::array<unsigned,2>,kRaceParticleAtlases.size()> kSheetOrigin{{
    {0,128},{0,256},{256,0},{0,384},{0,0},{128,384},
    {0,512},{128,512},{256,512},{256,384},{64,384},{128,128},{256,256}
}};
constexpr bool particle_sheet_fits() {
    for(unsigned i=0;i<kSheetOrigin.size();++i) {
        auto a=kSheetOrigin[i];auto x=kRaceParticleAtlases[i];
        if(a[0]+x.width>kParticleSheetWidth||a[1]+x.height>kParticleSheetHeight)return false;
        for(unsigned j=0;j<i;++j) {
            auto b=kSheetOrigin[j];auto y=kRaceParticleAtlases[j];
            if(a[0]<b[0]+y.width&&b[0]<a[0]+x.width&&a[1]<b[1]+y.height&&b[1]<a[1]+x.height)return false;
        }
    }
    return true;
}
static_assert(particle_sheet_fits());
void pack_particle_sheet(const RaceParticleTextures& textures,std::vector<unsigned char>& image) {
    image.resize(kParticleSheetWidth*kParticleSheetHeight*4);
    for(std::size_t i=0;i<textures.size();++i) {
        const auto& t=textures[i];
        const auto origin=kSheetOrigin[i];
        for(unsigned y=0;y<t.height;++y)
            std::copy_n(t.rgba.data()+y*t.width*4,t.width*4,
                        image.data()+((origin[1]+y)*kParticleSheetWidth+origin[0])*4);
    }
}

const auto& water_indices() {
    static const auto indices=[] {
        std::array<std::uint16_t,kRaceWaterPool*6> out{};
        for(std::size_t i=0;i<kRaceWaterPool;++i)
            for(unsigned j=0;j<6;++j)out[i*6+j]=std::uint16_t(i*4+particle_indices()[j]);
        return out;
    }();
    return indices;
}

bool append_particle_commands(RecordedCommands& commands, const RaceParticleTextures& textures,
                              std::size_t environment_draws, std::string& error,
                              std::size_t reuse_resources,const RaceParticleStreams& streams,
                              const std::vector<unsigned char>& sheet) {
    auto& table=commands.owning_uploads();
    const auto first=reuse_resources==kNoHandle?table.resources.size():reuse_resources;
    const auto& vertices=particle_vertices();
    const auto& indices=particle_indices();
    if(reuse_resources==kNoHandle) {
        UploadResource vertex;
        vertex.kind=UploadResourceKind::vertex_buffer;
        vertex.name="particle/quad-vertices";
        vertex.data=reinterpret_cast<const unsigned char*>(vertices.data());
        vertex.bytes=sizeof vertices; vertex.alignment=kCarVertexAlignment;
        vertex.element_bytes=sizeof(MeshVertex); vertex.elements=vertices.size();
        table.resources.push_back(vertex);
        UploadResource index;
        index.kind=UploadResourceKind::index_buffer;
        index.name="particle/quad-indices";
        index.data=reinterpret_cast<const unsigned char*>(indices.data());
        index.bytes=sizeof indices; index.alignment=kIndexAlignment;
        index.element_bytes=sizeof(std::uint16_t); index.elements=indices.size();
        table.resources.push_back(index);
        auto& totals=table.totals;
        const auto atlas_count=environment_draws?textures.size():kRaceVehicleAtlasCount;
        totals.resources+=2+atlas_count; totals.vertex_buffers+=1; totals.index_buffers+=1;
        totals.textures+=atlas_count;
        totals.vertex_bytes+=sizeof vertices; totals.index_bytes+=sizeof indices;
        for (std::size_t i=0; i<atlas_count; ++i) {
            const auto* atlas = &textures[i];
            UploadResource texture;
            texture.kind=UploadResourceKind::texture;
            texture.memory=UploadMemory::image;
            texture.name=std::string("particle/")+kRaceParticleAtlases[i].name;
            texture.data=atlas->rgba.data();
            texture.bytes=atlas->rgba.size();
            texture.texture_hash=atlas->hash;
            texture.alignment=kTextureStagingAlignment;
            if (!check_texture_upload_format(TextureUploadFormat::rgba8,atlas->width,atlas->height,
                                             texture.bytes,texture.texture,error)) return false;
            texture.element_bytes=texture.texture.texel_bytes;
            texture.elements=texture.bytes / texture.element_bytes;
            totals.texture_bytes+=texture.bytes;
            totals.largest_texture_bytes=std::max(totals.largest_texture_bytes,texture.bytes);
            table.resources.push_back(std::move(texture));
        }
    }
    const shader_manifest::Program* program=nullptr;
    for (const auto& candidate : shader_manifest::kPrograms)
        if (std::strcmp(candidate.name,"car_textured")==0) program=&candidate;
    if (!program) { error="particle shader program missing"; return false; }
    std::size_t batch_indices=kNoHandle;
    std::array<std::size_t,4> stream_handles;stream_handles.fill(kNoHandle);
    const auto water_first=kRaceVehicleParticleDraws+environment_draws;
    for (std::size_t slot=0; slot<water_first+!streams[2].vertices.empty(); ++slot) {
        const bool water=slot==water_first;
        const bool environment=!water && slot>=kRaceVehicleParticleDraws;
        const bool spark=environment?(slot-kRaceVehicleParticleDraws)%2!=0:!water && slot==1;
        RecordedDraw draw;
        draw.name="particle/"+std::string(water?"water/":environment?"environment/":spark?"spark/":"smoke/")+std::to_string(slot);
        draw.group=(reuse_resources==kNoHandle?0x186000:0x188000)+slot;
        if(reuse_resources!=kNoHandle)draw.name="second/"+draw.name;
        draw.vertex_resource=first; draw.index_resource=first+1;
        draw.texture_resource=first+(spark?3:2);
        draw.vertex_count=vertices.size(); draw.index_count=6;
        draw.program=program;
        const char* variant=spark?"additive":"source_over";
        bool found=false;
        for (std::size_t i=0; i<program->variant_count; ++i)
            if (std::strcmp(program->variants[i].name,variant)==0) {
                draw.pipeline=program->variants[i]; found=true; break;
            }
        if (!found) { error="particle blend variant missing"; return false; }
        draw.pipeline.depth_test=shader_manifest::CompareOp::less_equal;
        draw.pipeline.depth_write=false;
        // Textured shaders use fallback.w == 2 for an unlit particle draw.
        draw.material.fallback[3]=2.0F;
        draw.material.alpha[0]=0;
        {
            const std::size_t batch=water?2:environment?static_cast<std::size_t>(spark):3;
            const auto& stream=streams[batch];
            auto& buffer=stream_handles[batch];
            if(buffer==kNoHandle) {
                buffer=table.resources.size();
                UploadResource v=table.resources[first];
                v.name=draw.name+"/vertices";v.streamed_vertices=true;v.streamed_elements=&stream.used;
                v.data=reinterpret_cast<const unsigned char*>(stream.vertices.data());
                v.elements=stream.vertices.size();v.bytes=v.elements*sizeof(MeshVertex);
                table.resources.push_back(v);
                ++table.totals.resources;++table.totals.vertex_buffers;table.totals.vertex_bytes+=v.bytes;
            }
            if(reuse_resources==kNoHandle && batch_indices==kNoHandle) {
                batch_indices=table.resources.size();
                UploadResource ix=table.resources[first+1];
                ix.name="particle/batch-indices";
                ix.data=reinterpret_cast<const unsigned char*>(water_indices().data());
                ix.elements=water_indices().size();ix.bytes=sizeof(water_indices());
                table.resources.push_back(ix);
                UploadResource tex;
                tex.name="particle/batch-atlas";tex.kind=UploadResourceKind::texture;tex.memory=UploadMemory::image;
                tex.data=sheet.data();tex.bytes=sheet.size();tex.alignment=kTextureStagingAlignment;
                tex.element_bytes=4;tex.elements=tex.bytes/4;
                if(!check_texture_upload_format(TextureUploadFormat::rgba8,kParticleSheetWidth,kParticleSheetHeight,
                                                tex.bytes,tex.texture,error))return false;
                table.resources.push_back(tex);
                table.totals.resources+=2;++table.totals.index_buffers;++table.totals.textures;
                table.totals.index_bytes+=ix.bytes;table.totals.texture_bytes+=tex.bytes;
                table.totals.largest_texture_bytes=std::max(table.totals.largest_texture_bytes,tex.bytes);
            }
            draw.vertex_resource=buffer;
            // The second player shares the first player's immutable indices and atlas.
            draw.index_resource=batch_indices;
            if(reuse_resources!=kNoHandle) {
                const auto it=std::find_if(table.resources.begin()+first,table.resources.end(),
                    [](const auto& r){return r.name=="particle/batch-indices";});
                if(it==table.resources.end()){error="missing water batch index buffer";return false;}
                draw.index_resource=std::size_t(it-table.resources.begin());
            }
            draw.texture_resource=draw.index_resource+1;draw.vertex_count=stream.vertices.size();
            draw.material.fallback[3]=9; // world.efx with packed vertex RGBA.
            draw.placement.rows[0]=draw.placement.rows[5]=draw.placement.rows[10]=draw.placement.rows[15]=1;
        }
        commands.owning_draws().push_back(std::move(draw));
    }
    return true;
}

void place_particle_commands(RecordedCommands& commands, std::size_t first,
                             const RaceParticles& particles, const CameraFrame& camera,RaceParticleStreams& streams) {
    const auto first_batch=first+kRaceVehicleParticleDraws;
    auto& draws=commands.owning_draws();
    for(auto& stream:streams)stream.used=0;
    const auto emit_quad=[&](const RaceParticle& p,RaceParticleStream& stream) {
        VehicleVec3 at;double diameter=0,opacity=0;std::array<unsigned,3> tint{};
        if(stream.used+4>stream.vertices.size())return false;
        if(!particles.visual(p,at,diameter,opacity,tint) || opacity<=0)return false;
        const auto clip=project_point(camera,{at.x,at.z,-at.y});
        if(clip.w<=camera.near_plane || clip.w>camera.far_plane ||
           std::abs(clip.x)>clip.w+.5*diameter*camera.focal_x ||
           std::abs(clip.y)>clip.w+.5*diameter*camera.focal_y)return false;
        const auto atlas=static_cast<unsigned>(p.atlas);
        const auto& layout=kRaceParticleAtlases[atlas];
        const auto origin=kSheetOrigin[atlas];
        const unsigned cell=race_particle_atlas_cell(p,particles.step());
        for(unsigned c=0;c<4;++c) {
            const auto& src=particle_vertices()[cell*4+c];
            const double x=src.px*diameter,y=src.py*diameter;
            auto& v=stream.vertices[stream.used++];
            v.px=float(at.x+camera.right.x*x+camera.up.x*y);
            v.pz=float(at.y-camera.right.z*x-camera.up.z*y);
            v.py=float(at.z+camera.right.y*x+camera.up.y*y);
            v.u=(origin[0]+src.u*layout.width)/kParticleSheetWidth;
            v.v=(origin[1]+src.v*layout.height)/kParticleSheetHeight;
            std::copy_n(tint.begin(),3,v.color);
            v.color[3]=std::uint8_t(std::lround(opacity*255));
        }
        return true;
    };
    const auto environment_slots=particles.environment_draw_limit();
    for(std::size_t slot=0;slot<environment_slots;++slot) {
        auto& draw=draws[first_batch+slot];
        draw.material.alpha[0]=0;
        draw.first_index=0;
        draw.index_count=6;
    }
    // Commands alternate fixed blend modes, and successive runs refer to
    // disjoint ranges of the same two vertex buffers. Culled children do
    // not split a run or require uploads.
    std::size_t run=0;
    particles.visit_environment([&](const RaceParticle& p) {
        const bool additive=p.kind==RaceParticleKind::spark;
        auto& stream=streams[additive];
        const auto first_quad=stream.used/4;
        if(!emit_quad(p,stream))return;
        if((run%2!=0)!=additive)++run;
        auto& draw=draws.at(first_batch+run);
        if(draw.material.alpha[0]==0) {
            draw.first_index=static_cast<std::uint32_t>(6*first_quad);
            draw.index_count=0;
            draw.material.alpha[0]=1;
        }
        draw.index_count+=6;
    });
    auto& water=streams[2];
    if(!water.vertices.empty()) {
        for(std::size_t i=0;i<particles.water_count();++i)emit_quad(particles.water(i),water);
        auto& draw=draws[first_batch+environment_slots];
        draw.index_count=static_cast<std::uint32_t>(6*std::max<std::size_t>(water.used/4,1));
        draw.material.alpha[0]=water.used?1.F:0.F;
    }
    auto& vehicle=streams[3];
    for(unsigned kind=0;kind<2;++kind) {
        auto& draw=draws[first+kind];
        const auto begin=vehicle.used/4;
        const auto count=kind?particles.spark_count():particles.smoke_count();
        for(std::size_t i=0;i<count;++i)
            emit_quad(kind?particles.spark(i):particles.smoke(i),vehicle);
        const auto quads=vehicle.used/4-begin;
        draw.first_index=quads?static_cast<std::uint32_t>(6*begin):0;
        draw.index_count=static_cast<std::uint32_t>(6*std::max<std::size_t>(quads,1));
        draw.material.alpha[0]=quads?1.F:0.F;
    }
}

// The car marker is part-local. Cache its body-space location so skipped
// renders and split cameras cannot change when or where a burst is born.
void bind_exhaust(RaceParticles& particles,unsigned owner,const CarExhaustAnchors& anchors,
                  const std::vector<PreparedInstance>& base) {
    for(unsigned i=0;i<anchors.size();++i) {
        const auto& anchor=anchors[i];
        if(!anchor.marker.present)continue;
        for(const auto& part:base)if(part.part_slot==anchor.slot) {
            const auto& p=anchor.marker.slot;
            const auto* m=part.transform;
            const auto component=[&](unsigned j){return p.x*m[j]+p.y*m[4+j]+p.z*m[8+j]+m[12+j];};
            const auto& n=anchor.marker.normal;
            const auto axis=[&](unsigned j){return n.x*m[j]+n.y*m[4+j]+n.z*m[8+j];};
            particles.set_exhaust(owner,i,{component(0),component(1),component(2)},
                                  {axis(0),axis(1),axis(2)});
            break;
        }
    }
}

void stream_exhaust(const RaceParticles& particles,unsigned owner,unsigned pipe,
                    const CameraFrame& camera,RaceParticleStream& stream) {
    for(std::size_t i=0;i<particles.exhaust_count();++i) {
        const auto& p=particles.exhaust(i);
        if(p.water_owner!=owner || p.water_node!=pipe)continue;
        VehicleVec3 at;double diameter=0,opacity=0;std::array<unsigned,3> tint{};
        if(!particles.visual(p,at,diameter,opacity,tint) || opacity<=0)continue;
        // 404110 faces the main view, including when looking straight into
        // the exhaust. The original SFX_FIREB cells have no animated flipbook.
        const auto cell=p.initial_cell;
        for(unsigned c=0;c<4;++c) {
            const auto& corner=particle_vertices()[c];
            const double x=corner.px*diameter,y=corner.py*diameter;
            auto& v=stream.vertices[stream.used++];
            v.px=float(at.x+camera.right.x*x+camera.up.x*y);
            v.pz=float(at.y-camera.right.z*x-camera.up.z*y);
            v.py=float(at.z+camera.right.y*x+camera.up.y*y);
            v.u=0.5F*float(cell%2+(corner.px>0));
            v.v=0.5F*float(cell/2+(corner.py<0));
            std::copy_n(tint.begin(),3,v.color);
            v.color[3]=std::uint8_t(std::lround(opacity*255));
        }
    }
}

void append_glow_resources(UploadTable& into, const UploadTable& prepared,
                           std::size_t first) {
    auto& totals = into.totals;
    for (std::size_t i = first; i < prepared.resources.size(); ++i) {
        const auto& resource = prepared.resources[i];
        into.resources.push_back(resource);
        ++totals.resources;
        if (resource.kind == UploadResourceKind::vertex_buffer) {
            ++totals.vertex_buffers; totals.vertex_bytes += resource.bytes;
        } else if (resource.kind == UploadResourceKind::index_buffer) {
            ++totals.index_buffers; totals.index_bytes += resource.bytes;
        } else if (resource.kind == UploadResourceKind::texture) {
            ++totals.textures; totals.texture_bytes += resource.bytes;
            totals.largest_texture_bytes = std::max(totals.largest_texture_bytes,
                                                    resource.bytes);
        }
    }
}
}
bool combine_race_commands(RecordedCommands track, const RecordedCommands& car,
                           RecordedCommands& out, std::string& error,std::size_t resource_limit) {
    out = {}; error.clear();
    if (track.borrowed() || car.borrowed()) {
        error = "cannot append to an already combined borrowed frame"; return false;
    }
    if (!validate_recorded_commands(track, error) || !validate_recorded_commands(car, error)) return false;
    if (track.width != car.width || track.height != car.height ||
        std::memcmp(&track.frame, &car.frame, sizeof track.frame) != 0) {
        error = "track/car frame camera differs"; return false;
    }
    if (track.owning_draws().size() + car.owning_draws().size() > 4096 ||
        !resource_limit || resource_limit>kTrackZoneBackingResourceLimit ||
        track.owning_uploads().resources.size() + car.owning_uploads().resources.size() > resource_limit) {
        error = "combined race exceeds draw/resource capacity"; return false;
    }
    append_car_commands(track,car);
    DrawExecutionPlan plan;
    if (!plan_draw_execution(track, plan, error)) return false;
    out = std::move(track); return true;
}
bool RaceGpuScene::load(FileSystemService& files, const std::filesystem::path& root,
                        std::string& error, AssetCheckObserver* observer,
                        TrackSliceLoadObserver* loading, bool tuned, bool glows,
                        bool car_shading, const CarAssets* car, const RaceCarDress* dress,
                        std::uint32_t event_number, bool world_mips,unsigned race_index) {
    if (ready_) { error = "race scene is already loaded"; return false; }
    // The misuse refusals run before any file is read, so a caller that
    // cannot reach retail data still sees the sentence.
    if (tuned && dress != nullptr) {
        error = "the tuned preset and an explicit dress are exclusive; pass one";
        return false;
    }
    if (dress != nullptr && (dress->request == nullptr || dress->skin == nullptr)) {
        error = "a dress needs both a request and a skin";
        return false;
    }
    if (dress != nullptr && dress->request->car_type_name.empty()) {
        error = "a dress request needs the car type it was authored for";
        return false;
    }
    tuned_ = tuned;
    dressed_ = dress != nullptr;
    glows_enabled_ = glows;
    car_shading_=car_shading;
    CarAssets selection;
    if (car != nullptr) {
        selection = *car;
    } else if (!load_car_assets(root / "Global/GLOBALB.BUN",
                                dress != nullptr ? dress->request->car_type_name : "240SX",
                                selection, error)) {
        return false;
    }
    if (tuned && selection.car_type_name != "240SX") {
        error = "the tuned preset is the 240SX's own part set; it cannot dress car type " +
                selection.car_type_name;
        return false;
    }
    if (dress != nullptr && dress->request->car_type_name != selection.car_type_name) {
        error = "the dress was authored for car type " + dress->request->car_type_name +
                " and cannot dress car type " + selection.car_type_name;
        return false;
    }
    // Car source files and their decoded preparation are temporary. Complete
    // that work before streaming the track so neither source set overlaps the
    // other's allocation peak. Only the prepared car scene survives this scope.
    if (loading) loading->checkpoint("car input");
    {
        StockFrameInputs inputs;
        if (!read_race_car_inputs(root, selection, inputs, tuned, dressed_, error)) return false;
        VehicleHull shadow_hull;
        // Dressed car preparation releases the source geometry once decoded.
        if (silhouette_shadows_ && !decode_car_collision_hull(
                inputs.file(StockFrameFile::car_geometry).bytes,
                bin_hash(selection.car_type_name+"_CV"), shadow_hull)) {
            error = "player collision hull unavailable for shadow silhouette";
            return false;
        }
        if (loading) loading->checkpoint("car preparation");
        StockFrame stock;
        if (dress != nullptr) {
            if (!prepare_race_car_frame(inputs, root, *dress->request, *dress->skin,
                                        stock, error, car_shading_)) return false;
            if (dress->bind != nullptr &&
                !dress->bind(stock, inputs, *dress->request, error, dress->user)) return false;
        } else if (!prepare_race_car_frame(inputs, root,
                tuned ? tuned_240sx_request() : stock_car_request(selection.car_type_name),
                tuned ? tuned_240sx_skin() : stock_car_skin(selection.car_type_name),
                stock, error, car_shading_)) return false;
        if (!prepare_car_shadow(selection.car_type_name, inputs, stock.car_pack,
                                shadow_asset_, error)) return false;
        if (!prepare_car_shadow_bounds(inputs,stock,shadow_asset_,error)) return false;
        if (silhouette_shadows_) {
            if(shadow_asset_.texture_name=="BMWM3GTRE46_SHADOWIG")fit_m3_hull(shadow_hull);
            shadow_silhouette_ = std::make_unique<CarShadowSilhouette>();
            if (!shadow_silhouette_->initialize(shadow_hull,error) ||
                !prepare_car_shadow_ramp(inputs,stock,shadow_ramp_,error)) return false;
            SupportedRaceSelection race;
            if (!supported_race_selection(event_number,race_index,race)) {
                error = "shadow light track selection unavailable";
                return false;
            }
            shadow_light_ = race_shadow_light(inputs.file(StockFrameFile::global_bun).bytes,race.slot.track);
        }
        if(dress&&!prepare_car_neon(inputs,stock,shadow_asset_,neon_asset_,error))return false;
        if (glows_enabled_) {
            glow_anchors_ = collect_car_glow_anchors(stock);
            glow_selected_.resize(race_visuals_?original_car_glow_count(glow_anchors_):4);
            light_sprites_.resize(original_car_glow_count(glow_anchors_));
            exhaust_anchors_ = collect_car_exhaust_anchors(stock);
        }
        if(crash_windows_enabled_) {
            damage_layout_=car_damage_layout(stock,shadow_asset_.low,shadow_asset_.high);
            if(!load_car_crash_windows(inputs,stock,crash_windows_,error))return false;
            for(const auto& t:crash_windows_)if(!add_car_state(car_state_uploads_,t,"crash window ",error))return false;
        }
        // Keep window resources first. Only actual lens textures change.
        player_stops_.images=take_race_stop_images(stock,selection.car_type_name,
            shadow_asset_.texture_name=="BMWM3GTRE46_SHADOWIG");
        for(const auto& image:player_stops_.images)
            if(!add_car_state(car_state_uploads_,image.lit,"brake lamp ",error))return false;
        if (particles_enabled_) {
            const auto& globals=inputs.file(StockFrameFile::global_bun).bytes;
            if(!particles_.load_presets(globals,error))return false;
        }
        if(glows_enabled_ && race_visuals_) {
            if(!particles_.load_exhaust(inputs.file(StockFrameFile::global_bun).bytes,error))return false;
            bind_exhaust(particles_,0,exhaust_anchors_,stock.scene.instances);
        }
        if (loading) loading->checkpoint("car prepared");
        skin_source_ = stock.skin_binding.source;
        car_ = std::move(stock.scene); base_ = car_.instances;
        UploadTable table;
        if (!build_car_upload_table(car_, skin_source_, table, error)) return false;
        car_bytes_ = table.totals.vertex_bytes + table.totals.index_bytes + table.totals.texture_bytes +
            2 * base_.size() * sizeof(PreparedInstance) + neon_asset_.ground.texture.rgba.capacity() +
            car_state_uploads_.totals.texture_bytes;
    }
    if (loading) loading->checkpoint("car source released");
    if (particles_enabled_) {
        SupportedRaceSelection race;
        if (!supported_race_selection(event_number,race_index,race)) {
            error="unsupported particle track";
            return false;
        }
        if (!particles_.load_environment(root/"Tracks"/track_bundle_file_name(race.slot.track),error)) return false;
        std::vector<unsigned char> bytes;
        const auto packs = load_texture_pack_set(root / "Global/INGAMEB.BUN", bytes);
        //Bottom-out FlashA names the original GLOBALB flare, absent from INGAMEB.
        std::vector<unsigned char> globals;
        const auto global_packs=load_texture_pack_set(root / "Global/GLOBALB.BUN",globals);
        if (!decode_race_particle_textures(bytes,packs,particle_textures_,error,
                particles_.environment_emitter_count()!=0,&globals,&global_packs)) return false;
        car_bytes_ += sizeof(particles_) + particles_.vehicle_bytes() + kRaceWaterPool*sizeof(RaceParticle) + sizeof(particle_vertices()) + sizeof(particle_indices())+
                      particles_.environment_bytes();
        for (const auto& atlas : particle_textures_) car_bytes_ += atlas.rgba.capacity();
    }
    if (!load_track_slice(files, root, track_, error, observer, loading, event_number, world_mips,race_index,
                         complete_zone_backing_?TrackStreamSet::zones:TrackStreamSet::permanent)) return false;
    if (particles_enabled_ && std::any_of(track_.contacts.collision.polygons.begin(),
        track_.contacts.collision.polygons.end(),[](const auto& p) {
            return p.unknown0[2]==13 || p.unknown0[2]==14;
        })) {
        water_draws_=1;
    }
    if(particles_enabled_) {
        pack_particle_sheet(particle_textures_,particle_sheet_);
        car_bytes_+=particle_sheet_.capacity()+sizeof(water_indices());
        const auto allocate=[this](RaceParticleStream& stream) {
            stream.vertices.resize(4*kRaceWaterPool);
            car_bytes_+=stream.vertices.capacity()*sizeof(MeshVertex);
        };
        allocate(particle_streams_[3]);
        if(particles_.environment_draw_limit()) {
            allocate(particle_streams_[0]);
            allocate(particle_streams_[1]);
        }
        if(water_draws_) {
            allocate(particle_streams_[2]);
        }
    }
    if(glows_enabled_ && race_visuals_) {
        nitrous_stream_.vertices.resize(4*kRaceWaterPool);
        car_bytes_+=particles_.exhaust_bytes()+nitrous_stream_.vertices.capacity()*sizeof(MeshVertex);
        if(!particles_enabled_)car_bytes_+=sizeof(water_indices());
    }
    if (car_bytes_ + track_.contacts.memory.resident_bytes > kPersistentBudgetPlaceholder) {
        error = "race car and collision exceed the persistent payload plan"; return false;
    }
    if(complete_zone_backing_&&car_bytes_+track_.streaming_bytes+track_.contacts.memory.resident_bytes>kPersistentBudgetPlaceholder) {
        error="complete race backing and car exceed the persistent payload plan";return false;
    }
    // RaceRun loads the route and collision course itself; discard the
    // diagnostic path and contact copy before allocating that course.
    root_ = root;
    if (wet_road_reflections_ || (race_visuals_ && (glows_enabled_ || car_shading_))) {
        if (!load_wet_road_lamps(root, track_.contacts, lamps_, error, static_cast<std::int16_t>(track_.track_number))) return false;
        lamps_loaded_ = true;
    }
    track_.contacts = {};
    std::vector<TrackResidencyPathPoint>().swap(track_.path);
    if (original_draw_distance_) {
        std::vector<unsigned char> image;
        visibility_zones_ = load_track_zones(root / "Tracks" /
            ("TRACKB" + std::to_string(track_.track_number) + ".LZC"), image);
        if (!visibility_zones_.ok() || !visibility_zones_.valid) {
            error = "race visibility zones invalid"; return false;
        }
        zone_residency_.resize(visibility_zones_.zones.size());
        for (std::size_t i=0; i<zone_residency_.size(); ++i)
            if (!track_zone_residency(visibility_zones_,i,zone_residency_[i])) {
                error = "race visibility zone selection failed"; return false;
            }
    }
    // Validate command templates once while this privately owned scene is
    // immutable. GPU upload pointers stay valid for this owner's lifetime.
    SupportedRaceSelection start_selection;
    const bool drift_start=supported_race_selection(event_number,race_index,start_selection)&&start_selection.type==RaceType::drift;
    if(race_visuals_) {
        skids_=std::make_unique<RaceSkidMarks>(drift_start);
        if(!skids_->load(root,selection,error))return false;
        car_bytes_+=skids_->resident_bytes();
        if(local_second_player_) {
            second_skids_=std::make_unique<RaceSkidMarks>(drift_start);
            if(!second_skids_->load(root,selection,error))return false;
            car_bytes_+=second_skids_->resident_bytes();
        }
    }
    if (loading) loading->checkpoint("render preparation");
    if (!prepare_templates(error)) return false;
    if (loading) loading->checkpoint("render templates prepared");
    if (!prepare_frame_cache(error)) return false;
    if (glows_enabled_ && !prepare_glows(error)) return false;
    if(race_visuals_) {
        if(!load_headlight_texture(root,headlight_texture_,error))return false;
        TextureUploadShape shape;
        if(!check_texture_upload_format(TextureUploadFormat::rgba8,headlight_texture_.width,
            headlight_texture_.height,headlight_texture_.rgba.size(),shape,error,headlight_texture_.mip_count))return false;
        UploadResource r;r.kind=UploadResourceKind::texture;r.memory=UploadMemory::image;
        r.name="race-car/headlights";r.data=headlight_texture_.rgba.data();r.bytes=shape.bytes;
        r.alignment=kTextureStagingAlignment;r.element_bytes=shape.texel_bytes;r.elements=shape.bytes/shape.texel_bytes;
        r.texture_hash=headlight_texture_.hash;r.texture=shape;
        headlight_resource_=combined_uploads_.resources.size();combined_uploads_.resources.push_back(r);
        ++combined_uploads_.totals.resources;++combined_uploads_.totals.textures;
        combined_uploads_.totals.texture_bytes+=shape.bytes;
        combined_uploads_.totals.largest_texture_bytes=std::max(combined_uploads_.totals.largest_texture_bytes,shape.bytes);
    }
    if(start_scenes_enabled_ && (start_scene_ || event_number==0 || drift_start)) {
        if(loading)loading->checkpoint("start crowd");
        if(!append_start_crowd(files,root,start_scene_?start_scene_:drift_start?kFirstDriftStartScene:2338,
            start_region_.empty()?drift_start?start_selection.region:"L1RA":start_region_,error))return false;
    }
    // Reserve the authored scene models before the backend freezes resources.
    // The selected finish group only changes submission, never this storage.
    const char* scene_region=start_region_.empty()?start_selection.region:start_region_.c_str();
    if(!scene_models_.load_scene_models(files,root,error,track_.track_number,scene_region))return false;
    if(!start_scenes_enabled_ || crowd_.actor_count() || start_selection.type==RaceType::drag)
        city_.retain_cameras();
    const auto scene_offset=combined_uploads_.resources.size();
    append_car_resources(combined_uploads_,scene_models_.commands().owning_uploads(),"scene-world/");
    scene_models_.rebase(scene_offset);car_bytes_+=scene_models_.bytes();
    if (loading) loading->checkpoint("render prepared");
    if (cache_bytes() > cache_limit()) { error = "race command cache exceeds backing plan"; return false; }
    if (lamps_loaded_ && wet_road_reflections_) {
        wet_uploads_ = combined_uploads_;
        if (!append_wet_lamp_uploads(lamps_, wet_uploads_, error) || !prepare_reflections(error)) return false;
    }
    if (cache_bytes() > cache_limit()) { error = "wet race command cache exceeds backing plan"; return false; }
    ready_ = true;
    // Track parsing temporaries die here; car source copies died before it.
    return true;
}
bool RaceGpuScene::append_start_crowd(FileSystemService& files,const std::filesystem::path& root,unsigned id,
                                      const std::string& region,std::string& error) {
    if(!crowd_.load(files,root,error,id,track_.track_number,region))return false;
    const auto offset=combined_uploads_.resources.size();
    append_car_resources(combined_uploads_,crowd_.commands().owning_uploads(),"start-crowd/");
    crowd_.rebase(offset);car_bytes_+=crowd_.bytes();
    combined_uploads_.resources.shrink_to_fit();
    return true;
}

bool RaceGpuScene::load_road_start_scene(FileSystemService& files,const std::filesystem::path& root,
                                         unsigned id,const std::string& region,RaceStartClock& clock,std::string& error) {
    if(!ready_||generation_||!start_scenes_enabled_||crowd_.actor_count()) {
        error="road scene requires a loaded track before its first frame";return false;
    }
    if(!append_start_crowd(files,root,id,region,error))return false;
    if(lamps_loaded_&&wet_road_reflections_) {
        wet_uploads_=combined_uploads_;
        if(!append_wet_lamp_uploads(lamps_,wet_uploads_,error))return false;
    }
    city_.retain_cameras();
    if(cache_bytes()>cache_limit()&&!reflection_corners_.empty())
        std::vector<TrackReflectionCorners>{}.swap(reflection_corners_);
    if(cache_bytes()>cache_limit()){error="road scene command cache exceeds backing plan";return false;}
    start_scene_=id;start_region_=region;clock=crowd_.clock();
    return true;
}
std::uint64_t RaceGpuScene::cache_bytes() const {
    std::uint64_t bytes = sizeof(track_templates_) + template_of_group_.capacity()*sizeof(std::size_t) +
        track_templates_.owning_draws().capacity()*sizeof(RecordedDraw) +
        track_templates_.owning_uploads().resources.capacity()*sizeof(UploadResource);
    // Both neon textures belong to car_bytes_. The headlight pixels and
    // compact camera directory are still owned after initial upload.
    bytes+=city_.retained_bytes()+headlight_texture_.rgba.capacity();
    bytes+=world_draws_.capacity()*sizeof(RecordedDraw)+world_draw_sources_.capacity()*sizeof(unsigned);
    bytes+=rival_slots_.capacity()*sizeof(RivalSlot)+order_.keys.capacity()*sizeof(VisibleOrder::Key);
    bytes+=prop_bindings_.capacity()*sizeof(PropBinding)+prop_seen_.capacity()+
        movable_instances_.capacity()+moved_props_.capacity()*sizeof(moved_props_[0]);
    for(const auto& draw:world_draws_)bytes+=draw.name.capacity()+1;
    for (const auto& draw : track_templates_.owning_draws()) bytes += draw.name.capacity()+1;
    for (const auto& resource : track_templates_.owning_uploads().resources) bytes += resource.name.capacity()+1;
    bytes += culler_.memory_bytes() + sizeof(combined_uploads_) + sizeof(car_templates_) +
        combined_uploads_.resources.capacity()*sizeof(UploadResource) +
        car_templates_.owning_draws().capacity()*sizeof(RecordedDraw) +
        shadow_templates_.owning_draws().capacity()*sizeof(RecordedDraw) +
        sizeof(shadow_asset_) + shadow_asset_.texture.rgba.capacity() + sizeof(neon_asset_) +
        (mesh_first_.capacity()+section_first_.capacity())*sizeof(std::size_t) +
        mesh_groups_.capacity()*sizeof(std::uint32_t) + (selection_.capacity()+cube_selection_.capacity()+selection_scratch_.capacity()+cube_scratch_.capacity())*sizeof(SelectedTrackDraw) +
        retail_groups_.capacity()*sizeof(RetailGroup) + (bucket_first_.capacity()+bucket_cursor_.capacity())*sizeof(std::size_t) + bucket_layers_.capacity() +
        track_placements_.capacity()*sizeof(DrawInstanceUniform);
    bytes += wet_uploads_.resources.capacity()*sizeof(UploadResource);
    for (const auto& r : wet_uploads_.resources) bytes += r.name.capacity()+1;
    // Fixed glow names fit the same short-string capacity as the templates.
    bytes += road_glows_.capacity()*(sizeof(RecordedDraw)+16);
    bytes += lamps_.light_tree.capacity()*sizeof(CarLightNode);
    bytes += lamps_.car_lights.capacity()*sizeof(FrontendPointLight);
    bytes += lamps_.lights.capacity()*sizeof(WetRoadLamp) + lamps_.texture.rgba.capacity();
    bytes += (reflection_templates_.capacity()+lamp_draws_.capacity())*sizeof(RecordedDraw);
    bytes += reflection_selection_.capacity()*sizeof(std::size_t);
    bytes += reflection_instances_.capacity()*sizeof(ReflectionInstance);
    bytes += reflection_sections_.capacity()*sizeof(ReflectionSection);
    bytes += reflection_bounds_.capacity()*sizeof(std::array<float,6>);
    bytes += reflection_corners_.capacity()*sizeof(TrackReflectionCorners);
    for (const auto& d : reflection_templates_) bytes += d.name.capacity()+1;
    // Wet lamp names ("wet lamp N") fit inline. Budget every reserved
    // slot as for road_glows_, independent of how many this view sees.
    bytes += lamp_draws_.capacity()*16;
    for (const auto& r : combined_uploads_.resources) bytes += r.name.capacity()+1;
    for (const auto& d : car_templates_.owning_draws()) bytes += d.name.capacity()+1;
    for (const auto& d : shadow_templates_.owning_draws()) bytes += d.name.capacity()+1;
    if (shadow_silhouette_) bytes += shadow_silhouette_->resident_bytes() + shadow_ramp_.rgba.capacity();
    const auto stop_bytes=[](const StopSet& state) {
        auto size=state.images.capacity()*sizeof(RaceStopImage)+state.bindings.capacity()*sizeof(StopSet::Binding);
        for(const auto& image:state.images)size+=image.unlit.capacity()*sizeof(std::uint32_t);
        return size;
    };
    bytes+=window_draws_.capacity()*sizeof(WindowDraw)+stop_bytes(player_stops_);
    for(const auto& r:rivals_) {
        bytes+=r.window_draws.capacity()*sizeof(WindowDraw)+stop_bytes(r.stops);
        if (r.silhouette) bytes += r.silhouette->resident_bytes();
        bytes+=sizeof(RivalVisual)+(r.commands.owning_draws().capacity()+r.shadow_commands.owning_draws().capacity())*sizeof(RecordedDraw);
        if(r.neon)bytes+=sizeof(CarNeonAsset);
        for(const auto& d:r.commands.owning_draws())bytes+=d.name.capacity()+1;
    }
    bytes+=(actor_glows_.capacity()+rival_flames_.capacity())*sizeof(RecordedDraw);
    for(const auto& a:glow_anchors_)bytes+=a.capacity()*sizeof(CarGlowAnchor);
    bytes+=light_sprites_.capacity()*sizeof(OriginalCarGlow)+glow_selected_.capacity()*sizeof(RecordedDraw);
    for(const auto& r:rivals_) {
        for(const auto& a:r.anchors)bytes+=a.capacity()*sizeof(CarGlowAnchor);
        bytes+=r.light_sprites.capacity()*sizeof(OriginalCarGlow);
    }
    if (glows_enabled_) bytes += sizeof(glow_templates_) + sizeof(glow_selected_) +
        sizeof(glow_vertices_) + sizeof(glow_indices_) +
        glow_head_.rgba.capacity() + glow_tail_.rgba.capacity() +
        sizeof(exhaust_anchors_)+sizeof(nitrous_template_)+sizeof(purge_template_)+sizeof(nitrous_selected_);
    bytes += visibility_zones_.polygons.capacity()*sizeof(TrackZonePolygon) +
        visibility_zones_.zones.capacity()*sizeof(TrackZone) +
        visibility_zones_.section_lists.capacity()*sizeof(TrackZoneSectionList) +
        zone_residency_.capacity()*sizeof(TrackResidency);
    for (const auto& list : visibility_zones_.section_lists) bytes += list.sections.capacity()*sizeof(std::int16_t);
    for (const auto& zone : zone_residency_) bytes += zone.zone_sections.capacity()*sizeof(std::uint32_t);
    return bytes;
}
void RaceGpuScene::bind_damage_layouts(RaceSession& session) const {
    if(!crash_windows_enabled_)return;
    session.set_damage_layout(damage_layout_);
    for(std::size_t i=0;i<std::min(rivals_.size(),session.rival_count());++i)
        if(!rivals_[i].traffic)session.rival(i).set_damage_layout(rivals_[i].damage_layout);
}

void RaceGpuScene::find_window_draws(RecordedCommands& commands,std::vector<WindowDraw>& windows) const {
    const auto& draws=commands.owning_draws();
    for(std::size_t i=0;i<draws.size();++i)
        if(draws[i].window_slot>=0 && draws[i].texture_resource!=kNoHandle)
            windows.push_back({i,draws[i].texture_resource});
}

void RaceGpuScene::update_window_draws(RecordedCommands& commands,const std::vector<WindowDraw>& windows,
                                       std::uint32_t parts) const {
    auto& draws=commands.owning_draws();
    for(const auto& window:windows) {
        auto& draw=draws[window.index];
        const unsigned level=car_window_level(parts,draw.window_slot%6);
        draw.texture_resource=level?crash_window_resource_+2*(level-1)+draw.window_slot/6:window.intact;
    }
}

// Resolve every material once, including lenses in the spoiler. No
// names, hashes or texture uploads are needed in the frame loop.
void RaceGpuScene::StopSet::bind(const RecordedCommands& commands,const UploadTable& uploads,
                                 std::size_t first) {
    bindings.clear();
    const auto& draws=commands.owning_draws();
    for(std::size_t i=0;i<draws.size();++i) {
        const auto off=draws[i].texture_resource;
        if(off==kNoHandle)continue;
        const auto hash=uploads.resources.at(off).texture_hash;
        for(std::size_t j=0;j<images.size();++j) {
            const auto& keys=images[j].unlit;
            if(std::find(keys.begin(),keys.end(),hash)!=keys.end())
                bindings.push_back({i,off,first+j});
        }
    }
}
void RaceGpuScene::StopSet::apply(RecordedCommands& commands,bool braking)const {
    for(const auto& binding:bindings)
        commands.owning_draws()[binding.draw].texture_resource=braking?binding.on:binding.off;
}

bool RaceGpuScene::add_rival(PreparedCarScene scene,std::vector<PreparedInstance> base,
                            std::size_t skin_source,CarShadowAsset shadow,std::string& error,bool traffic,
                            CarGlowAnchors anchors,const VehicleHull* hull,std::unique_ptr<CarNeonAsset> neon,CarExhaustAnchors exhaust,CarDamageLayout damage_layout,
                            RaceStopImages stops) {
    if(!ready_ || generation_ || rivals_.size()>=(traffic?3U+kRaceTrafficCapacity:3U)) {
        error="rival payloads must be added before first frame";return false;
    }
    if(rivals_.empty())rivals_.reserve(3+kRaceTrafficCapacity);
    rivals_.emplace_back();
    actor_glows_.resize(actor_glows_.size()+original_car_glow_count(anchors));
    auto& r=rivals_.back();r.traffic=traffic;r.anchors=std::move(anchors);
    if(!traffic) {
        r.exhaust=exhaust;
        bind_exhaust(particles_,unsigned(rivals_.size()),exhaust,base);
        rival_flames_.resize(rival_flames_.size()+std::count_if(exhaust.begin(),exhaust.end(),
            [](const auto& pipe){return pipe.marker.present;}));
    }
    r.damage_layout=damage_layout;
    r.light_sprites.resize(original_car_glow_count(r.anchors));
    r.scene=std::move(scene);r.base=std::move(base);r.shadow=std::move(shadow);
    auto options=race_render_options(sky_);options.texture_filter=texture_filter_;
    options.car_shading=car_shading_;options.material_state=MaterialStateMode::retail;
    if(!record_car_commands(r.scene,options,{},skin_source,r.commands,error) ||
       (r.shadow.texture.usable() && !record_car_shadow_commands(r.shadow,{},options,r.shadow_commands,error)))return false;
    if(neon&&neon->enabled){
        if(!r.shadow.texture.usable()){error="rival neon needs ground placement";return false;}
        r.neon=std::move(neon);
        RecordedCommands glow,combined;
        if(!record_car_neon_commands(*r.neon,0,{},options,glow,error)||
           !combine_race_commands(std::move(r.shadow_commands),glow,combined,error))return false;
        r.shadow_commands=std::move(combined);
        car_bytes_+=r.neon->ground.texture.rgba.capacity();
    }
    r.stops.images=std::move(stops);
    for(const auto& image:r.stops.images)
        if(!add_car_state(r.commands.owning_uploads(),image.lit,"brake lamp ",error))return false;
    const auto bytes=r.commands.owning_uploads().totals;
    car_bytes_+=bytes.vertex_bytes+bytes.index_bytes+bytes.texture_bytes+r.shadow.texture.rgba.size()+
        2*r.base.size()*sizeof(PreparedInstance);
    const auto prefix="rival"+std::to_string(rivals_.size())+"/";
    for(auto* commands:{&r.shadow_commands,&r.commands}) {
        const auto offset=combined_uploads_.resources.size();
        if(offset+commands->owning_uploads().resources.size()>resource_limit()) {
            error="rival resource capacity exceeded";return false;
        }
        append_car_resources(combined_uploads_,commands->owning_uploads(),prefix.c_str());
        for(auto& draw:commands->owning_draws())rebase_car_draw(draw,offset,prefix.c_str());
        rival_draws_+=commands->owning_draws().size();commands->owning_uploads()={};
    }
    if(!r.stops.images.empty())
        r.stops.bind(r.commands,combined_uploads_,combined_uploads_.resources.size()-r.stops.images.size());
    if(crash_windows_enabled_ && !traffic)find_window_draws(r.commands,r.window_draws);
    if (shadow_silhouette_) {
        if (!hull || combined_uploads_.resources.size() + 2 > resource_limit()) {
            error = "rival shadow hull absent or resource capacity exceeded";
            return false;
        }
        r.silhouette = std::make_unique<CarShadowSilhouette>();
        RecordedDraw draw;
        if (!r.silhouette->initialize(*hull,error) ||
            !r.silhouette->append(combined_uploads_,shadow_ramp_,shadow_ramp_resource_,draw,error)) return false;
        draw.name = prefix + draw.name;
        r.shadow_commands.owning_draws().insert(r.shadow_commands.owning_draws().begin(),std::move(draw));
        ++rival_draws_;
    }
    if(lamps_loaded_ && wet_road_reflections_) {
        wet_uploads_=combined_uploads_;
        if(!append_wet_lamp_uploads(lamps_,wet_uploads_,error))return false;
    }
    // The shadow prefix and roster are immutable after upload. Store
    // indices so reallocating rivals_ never invalidates the lookup.
    for(const auto* commands:{&r.shadow_commands,&r.commands})
        for(unsigned j=0;j<commands->owning_draws().size();++j)
            rival_slots_.push_back({unsigned(rivals_.size()-1),j,commands==&r.shadow_commands});
    // Vehicle metadata has priority over the optional reflection corner cache.
    if (cache_bytes() > cache_limit() && !reflection_corners_.empty())
        std::vector<TrackReflectionCorners>{}.swap(reflection_corners_);
    if(cache_bytes()>cache_limit()){error="combined race command cache exceeds backing plan";return false;}
    return true;
}
bool RaceGpuScene::prepare_reflections(std::string& error) {
    auto options = race_render_options(sky_); options.material_state = MaterialStateMode::retail;
    TrackReflectionCache cache;
    prepare_track_reflection_cache(track_.scene, cache);
    if (!record_track_reflections(track_.scene, options, combined_uploads_, reflection_templates_,
                                  error, false, nullptr, &cache)) return false;
    reflection_bounds_ = std::move(cache.bounds);
    reflection_instances_.clear();
    reflection_sections_.clear();
    std::size_t instances = 0, previous = kNoHandle;
    for (const auto& draw : reflection_templates_) {
        if (draw.instance != previous) ++instances;
        previous = draw.instance;
    }
    reflection_instances_.reserve(instances);
    for (std::size_t first = 0; first < reflection_templates_.size();) {
        const auto instance = reflection_templates_[first].instance;
        auto end = first + 1;
        while (end < reflection_templates_.size() && reflection_templates_[end].instance == instance) ++end;
        const auto section = track_.scene.instances[instance].section_number;
        const auto next = reflection_instances_.size();
        if (reflection_sections_.empty() || reflection_sections_.back().number != section)
            reflection_sections_.push_back({section, next, next});
        reflection_instances_.push_back({instance, first, end});
        ++reflection_sections_.back().end;
        first = end;
    }
    reflection_selection_.reserve(4096); lamp_draws_.reserve(lamps_.lights.size());
    if (cache_bytes() + reflection_instances_.size()*sizeof(TrackReflectionCorners) <= cache_limit()) {
        reflection_corners_.resize(reflection_instances_.size());
        for (std::size_t i = 0; i < reflection_instances_.size(); ++i) {
            const auto& instance = track_.scene.instances[reflection_instances_[i].instance];
            reflection_corners_[i] = track_reflection_corners(instance, reflection_bounds_[instance.reflection_mesh]);
        }
    }
    return true;
}

bool RaceGpuScene::select_reflections(const CameraFrame& camera, const TrackResidency* residency,
                                      std::string& error,std::uint8_t instance_mask) {
    for (const auto& section : reflection_sections_) {
        if (residency && !track_section_is_resident(section.number, *residency)) continue;
        for (auto i = section.first; i < section.end; ++i) {
            const auto& span = reflection_instances_[i];
            if(expired_track_instance(span.instance))continue;
            const auto& instance = track_.scene.instances[span.instance];
            if(track_instance_masked_out(instance.instance_flags,instance_mask))continue;
            const bool visible = reflection_corners_.empty() ?
                track_reflection_visible(instance, reflection_bounds_[instance.reflection_mesh], camera) :
                track_reflection_visible(reflection_corners_[i], camera);
            if (!visible) continue;
            if (reflection_selection_.size() + span.end - span.first > 4096) {
                error = "reflection draw capacity exceeded"; return false;
            }
            for (auto draw = span.first; draw < span.end; ++draw) reflection_selection_.push_back(draw);
        }
    }
    return true;
}

void RaceGpuScene::update_reflection_instance(std::size_t handle) {
    const auto span = std::lower_bound(reflection_instances_.begin(), reflection_instances_.end(), handle,
        [](const ReflectionInstance& entry, std::size_t index) { return entry.instance < index; });
    if (span == reflection_instances_.end() || span->instance != handle) return;
    const auto& instance = track_.scene.instances[handle];
    const auto reflected = track_reflection_transform(instance);
    for (auto i = span->first; i < span->end; ++i) {
        auto& dst = reflection_templates_[i].placement;
        for (unsigned r = 0; r < 3; ++r) for (unsigned c = 0; c < 3; ++c)
            dst.rows[4*r+c] = reflected.linear[3*r+c];
        for (unsigned c = 0; c < 3; ++c) dst.rows[12+c] = reflected.translation[c];
    }
    if (!reflection_corners_.empty()) {
        const auto index = static_cast<std::size_t>(span - reflection_instances_.begin());
        reflection_corners_[index] = track_reflection_corners(instance, reflection_bounds_[instance.reflection_mesh]);
    }
}
bool RaceGpuScene::prepare_templates(std::string& error) {
    std::vector<TrackVisibleInstance> witnesses;
    for (const auto first : track_.scene.first_instance_of_mesh) {
        if (first == kNoHandle) continue;
        const auto& instance = track_.scene.instances[first];
        TrackVisibleInstance item;
        item.section_index = instance.section_index; item.instance_index = instance.instance_index;
        witnesses.push_back(item);
    }
    TrackDrawList list;
    RenderOptions options = race_render_options(sky_);
    options.texture_filter = texture_filter_;
    options.material_state = MaterialStateMode::retail;
    TrackDrawListOptions list_options;
    list_options.order = TrackDrawOrder::retail_bucket;
    std::vector<std::size_t> world_models;
    for(std::size_t m=0;m<track_.scene.region.meshes.size();++m) {
        const auto hash=track_.scene.region.meshes[m].mesh_hash;
        if(std::find(track_.world_models.begin(),track_.world_models.end(),hash)!=track_.world_models.end())world_models.push_back(m);
    }
    if (!build_track_draw_list(track_.scene,witnesses,list_options,list,error) ||
        !record_track_commands(track_.scene,list,options,{},track_templates_,error,world_models) ||
        !validate_recorded_commands(track_templates_,error)) return false;
    auto& templates = track_templates_.owning_draws();
    // A world object can use the same mesh and group as placed scenery.
    // Its unplaced template belongs only to the dynamic draw list.
    const auto static_end = std::stable_partition(templates.begin(), templates.end(),
        [](const RecordedDraw& d) { return d.instance != kNoHandle; });
    static_track_definitions_ = static_end - templates.begin();
    const auto sky_end = std::stable_partition(templates.begin(), static_end,
        [&](const RecordedDraw& d) { return d.mesh == track_.scene.sky_mesh; });
    sky_draws_ = sky_end - templates.begin();
    template_of_group_.assign(track_.scene.region.draws.size(),kNoHandle);
    for (std::size_t i = 0; i < static_track_definitions_; ++i)
        template_of_group_[templates[i].group] = i;
    return true;
}
bool RaceGpuScene::prepare_frame_cache(std::string& error) {
    if (!culler_.prepare(track_.objects, error)) return false;
    const auto& scene = track_.scene;
    mesh_first_.assign(scene.region.meshes.size()+1, 0);
    for (const auto& draw : scene.region.draws) if (draw.drawable) ++mesh_first_.at(draw.mesh+1);
    for (std::size_t i = 1; i < mesh_first_.size(); ++i) mesh_first_[i] += mesh_first_[i-1];
    mesh_groups_.resize(mesh_first_.back());
    auto cursor = mesh_first_;
    for (std::size_t i = 0; i < scene.region.draws.size(); ++i) {
        const auto& draw = scene.region.draws[i];
        if (draw.drawable) mesh_groups_.at(cursor.at(draw.mesh)++) = static_cast<std::uint32_t>(i);
    }
    // Match build_track_draw_list's retail layer / first-visible-texture
    // buckets. Resolve keys once; only their first-use rank changes per view.
    std::map<std::pair<std::size_t, std::uint32_t>, std::size_t> buckets;
    retail_groups_.resize(scene.region.draws.size());
    for (std::size_t i = 0; i < scene.region.draws.size(); ++i) {
        const auto& draw = scene.region.draws[i];
        auto& group = retail_groups_[i];
        std::pair<std::size_t, std::uint32_t> key{kNoHandle, draw.texture_hash};
        if (draw.binding == BindingKind::resolved) {
            const auto& texture = scene.region.textures.at(draw.texture);
            group.layer = static_cast<unsigned char>(render_draw_layer(texture.layer_group, texture.layer_order));
            key = {draw.texture, 0};
        }
        group.bucket = buckets.emplace(key, buckets.size()).first->second;
    }
    bucket_first_.resize(buckets.size(), kNoHandle);
    bucket_cursor_.resize(buckets.size());bucket_layers_.resize(buckets.size());
    section_first_.assign(track_.objects.sections.size(), kNoHandle);
    for (const auto& section : scene.sections) section_first_.at(section.section_index) = section.first_handle;
    // The sky's placement follows the scenery instances; see record_track_commands.
    track_placements_.resize(scene.instances.size() + (sky_draws_ ? 1 : 0));
    for (std::size_t n = 0; n < scene.instances.size(); ++n) {
        const auto& transform = scene.instances[n].transform;
        auto& placement = track_placements_[n];
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) placement.rows[i*4+j] = transform.linear[i*3+j];
            placement.rows[12+i] = transform.translation[i];
        }
    }
    if (sky_draws_) track_placements_.back() = track_templates_.owning_draws().front().placement;
    auto car_options=race_render_options(sky_);
    car_options.texture_filter=texture_filter_;
    car_options.car_shading=car_shading_;
    if (car_shading_) car_options.material_state=MaterialStateMode::retail;
    if (!record_car_commands(car_, car_options, {}, skin_source_, car_templates_, error)) return false;
    car_draw_count_=car_templates_.owning_draws().size();
    if (particles_enabled_ && !append_particle_commands(car_templates_,particle_textures_,particles_.environment_draw_limit(),error,kNoHandle,particle_streams_,particle_sheet_)) return false;
    if(skids_&&!skids_->append(car_templates_,error))return false;
    if(second_skids_&&!second_skids_->append(car_templates_,error,true))return false;
    if (!validate_recorded_commands(car_templates_,error)) return false;
    if (!record_car_shadow_commands(shadow_asset_, {}, race_render_options(sky_), shadow_templates_, error)) return false;
    if(neon_asset_.enabled) {
        RecordedCommands neon,combined;
        if(!record_car_neon_commands(neon_asset_,0,{},race_render_options(sky_),neon,error)||
           !combine_race_commands(std::move(shadow_templates_),neon,combined,error))return false;
        shadow_templates_=std::move(combined);
    }
    if (shadow_silhouette_) {
        RecordedDraw draw;
        if (!shadow_silhouette_->append(shadow_templates_.owning_uploads(),shadow_ramp_,kNoHandle,draw,error)) return false;
        shadow_ramp_resource_ = draw.texture_resource;
        shadow_templates_.owning_draws().insert(shadow_templates_.owning_draws().begin(),std::move(draw));
    }
    if (tuned_ || dressed_) for (const auto& draw : car_templates_.owning_draws()) {
        if (draw.index_count && draw.texture_resource == kNoHandle) {
            error = tuned_ ? "tuned race car has fallback triangles: " + draw.name
                           : "dressed race car has fallback triangles: " + draw.name;
            return false;
        }
    }
    const auto offset = track_templates_.owning_uploads().resources.size();
    if (shadow_silhouette_) shadow_ramp_resource_ += offset;
    if (offset + shadow_templates_.owning_uploads().resources.size() +
        car_templates_.owning_uploads().resources.size() + car_state_uploads_.resources.size() > resource_limit()) {
        error = "prepared resource namespace exceeds capacity"; return false;
    }
    // Move the track table and rebase the car definitions in place. Copying
    // the entire track recording here needlessly duplicates every template.
    combined_uploads_ = std::move(track_templates_.owning_uploads());
    append_car_resources(combined_uploads_, shadow_templates_.owning_uploads(), "race-shadow/");
    for (auto& draw : shadow_templates_.owning_draws()) rebase_car_draw(draw, offset, "race-shadow/");
    const auto car_offset = combined_uploads_.resources.size();
    append_car_resources(combined_uploads_, car_templates_.owning_uploads());
    for (auto& draw : car_templates_.owning_draws()) rebase_car_draw(draw, car_offset);
    if(crash_windows_enabled_) {
        crash_window_resource_=combined_uploads_.resources.size();
        find_window_draws(car_templates_,window_draws_);
    }
    player_stops_.bind(car_templates_,combined_uploads_,combined_uploads_.resources.size()+
        car_state_uploads_.resources.size()-player_stops_.images.size());
    if(!car_state_uploads_.resources.empty())append_car_resources(combined_uploads_,car_state_uploads_);
    track_templates_.owning_uploads() = {}; shadow_templates_.owning_uploads() = {}; car_templates_.owning_uploads() = {};
    for(std::size_t a=0;a<track_.animations.size();++a) {
        AnimatedTexture bound;bound.animation=a;bound.first=texture_aliases_.size();
        for(auto hash:track_.animations[a].frames) {
            const auto& resources=combined_uploads_.resources;
            auto it=std::find_if(resources.begin(),resources.end(),[&](const auto& r){return r.kind==UploadResourceKind::texture&&r.texture_hash==hash;});
            if(it==resources.end()){error="authored texture animation frame missing: "+std::to_string(hash);return false;}
            bound.frames.push_back(std::size_t(it-resources.begin()));
        }
        for(auto r:bound.frames)texture_aliases_.push_back({r,r});
        animated_textures_.push_back(std::move(bound));
    }
    selection_.reserve(draw_capacity());selection_scratch_.reserve(draw_capacity());
    order_.valid=false;
    order_.keys.reserve(std::min<std::size_t>(4096,draw_capacity()));
    if (race_visuals_) {cube_selection_.reserve(kRaceCubeFaceDrawLimit);cube_scratch_.reserve(kRaceCubeFaceDrawLimit);}
    return true;
}

namespace {
// Type 9 road emitters only. Bake once at scene load for the existing additive pass.
// The outer support is black to avoid a visible quad edge even on repeat.
// A soft, warm falloff surrounds a compact ivory core. The original
// directional and distance envelope still modulates the sprite.
void bake_street_halo(RenderTexture& tex) {
    constexpr int dim=128;
    tex.width=tex.height=dim;tex.mip_count=1;
    tex.hash=0;tex.valid=true;
    tex.rgba.resize(dim*dim*4);
    for(int y=0;y<dim;++y)for(int x=0;x<dim;++x){
        const double u=(x+.5)*(2./dim)-1,v=(y+.5)*(2./dim)-1;
        const double q=u*u+v*v,rad=std::sqrt(q);
        const double edge=std::clamp((.985-rad)/.30,0.,1.);
        const double gate=edge*edge*(3-2*edge);
        const double core=std::exp(-q*1080.);
        const double iris=std::exp(-q*128.);
        const double air=std::exp(-q*9.7);
        const double scatter=std::exp(-q*3.9);
        const double glint=std::exp(-u*u*5700.-v*v*14.)
            +.60*std::exp(-v*v*4500.-u*u*31.);
        const auto dst=&tex.rgba[(dim*y+x)*4];
        auto quantize=[&](double t){return static_cast<unsigned char>(std::lround(std::clamp(gate*t,0.,1.)*255));};
        dst[0]=quantize(.91*core+.47*iris+.278*air+.09*scatter+.15*glint);
        dst[1]=quantize(.91*core+.41*iris+.212*air+.045*scatter+.119*glint);
        dst[2]=quantize( .89*core+.27*iris+.140*air+.027*scatter+.078*glint);
        dst[3]=255;
    }
}

// The Switch freezes the addresses of dynamic draws on upload. Bound the
// permanent pool by a 400 m window on each axis: a visible emitter must
// be less than 200 m from the eye. No per-frame allocation or slot churn.
std::size_t street_halo_capacity(const WetRoadLamps& lamps) {
    std::size_t result = lamps.lights.size();
    std::vector<float> coordinates(result);
    for (unsigned axis = 0; axis < 2; ++axis) {
        for (std::size_t i = 0; i < coordinates.size(); ++i)
            coordinates[i] = lamps.lights[i].position[axis];
        std::sort(coordinates.begin(), coordinates.end());
        std::size_t first = 0, peak = 0;
        for (std::size_t i = 0; i < coordinates.size(); ++i) {
            while (double(coordinates[i]) - coordinates[first] > 400.0) ++first;
            peak = std::max(peak, i + 1 - first);
        }
        result = std::min(result, peak);
    }
    return result;
}
}

bool RaceGpuScene::prepare_glows(std::string& error) {
    namespace sm = shader_manifest;
    if(race_visuals_) {
        if(!load_original_car_glow_textures(root_,original_glow_textures_,error))return false;
        // Authored image payload belongs to car residency, like the other car textures.
        // The command cache counts only the descriptors borrowing it.
        for(const auto& texture:original_glow_textures_)car_bytes_+=texture.rgba.capacity();
        if(!load_nitrous_flame_texture(root_,nitrous_flame_,error))return false;
        if(!particles_enabled_ && !load_nitrous_purge_texture(root_,nitrous_purge_,error))return false;
        car_bytes_+=nitrous_flame_.rgba.capacity()+nitrous_purge_.rgba.capacity();
        // The legacy head sprite is unused in a race and already accounted
        // for in the command cache. Keep all three authored car images intact.
        if (!lamps_.lights.empty()) bake_street_halo(glow_head_);
        if(car_bytes_>kPersistentBudgetPlaceholder){error="car glow residency exceeds payload budget";return false;}
    } else {
        glow_head_ = make_car_glow_texture(true);
        glow_tail_ = make_car_glow_texture(false);
    }
    for (std::size_t i = 0; i < glow_vertices_.size(); ++i) {
        auto& v = glow_vertices_[i];
        v.px = (i == 0 || i == 3) ? -1.0F : 1.0F;
        v.py = i < 2 ? -1.0F : 1.0F;
        v.u = v.px < 0 ? 0.0F : 1.0F;
        v.v = v.py < 0 ? 0.0F : 1.0F;
        std::fill(std::begin(v.color), std::end(v.color), 255);
    }
    auto& table = combined_uploads_;
    glow_first_resource_ = table.resources.size();
    const bool street_halos = race_visuals_ && !lamps_.lights.empty();
    const auto glow_resource_count = race_visuals_ ?
        (particles_enabled_ ? 8U : 9U) + unsigned(street_halos) : 4U;
    if (glow_first_resource_ + glow_resource_count > resource_limit()) {
        error = "glow resources exceed race resource capacity"; return false;
    }
    const auto buffer = [&](UploadResourceKind kind, const char* name,
                            const unsigned char* data, std::size_t bytes,
                            std::size_t element_bytes, std::size_t elements) {
        UploadResource resource;
        resource.kind = kind; resource.name = name; resource.data = data;
        resource.bytes = bytes; resource.element_bytes = element_bytes;
        resource.elements = elements; resource.alignment = kind == UploadResourceKind::vertex_buffer ?
            kCarVertexAlignment : kIndexAlignment;
        table.resources.push_back(std::move(resource));
        ++table.totals.resources;
        if (kind == UploadResourceKind::vertex_buffer) {
            ++table.totals.vertex_buffers; table.totals.vertex_bytes += bytes;
        } else {
            ++table.totals.index_buffers; table.totals.index_bytes += bytes;
        }
    };
    buffer(UploadResourceKind::vertex_buffer, "race-glow/quad",
           reinterpret_cast<const unsigned char*>(glow_vertices_.data()),
           sizeof(glow_vertices_), sizeof(MeshVertex), glow_vertices_.size());
    buffer(UploadResourceKind::index_buffer, "race-glow/indices",
           reinterpret_cast<const unsigned char*>(glow_indices_.data()),
           sizeof(glow_indices_), sizeof(std::uint16_t), glow_indices_.size());
    const auto texture = [&](const RenderTexture& source, const char* name) -> bool {
        TextureUploadShape shape;
        if (!check_texture_upload_format(TextureUploadFormat::rgba8, source.width,
                                         source.height, source.rgba.size(), shape, error, source.mip_count)) return false;
        UploadResource resource;
        resource.kind = UploadResourceKind::texture; resource.memory = UploadMemory::image;
        resource.name = name; resource.data = source.rgba.data();
        resource.bytes = shape.bytes; resource.alignment = kTextureStagingAlignment;
        resource.element_bytes = shape.texel_bytes;
        resource.elements = shape.bytes/shape.texel_bytes;
        resource.texture_hash = source.hash; resource.texture = shape;
        table.resources.push_back(std::move(resource));
        ++table.totals.resources; ++table.totals.textures;
        table.totals.texture_bytes += shape.bytes;
        table.totals.largest_texture_bytes =
            std::max(table.totals.largest_texture_bytes, shape.bytes);
        return true;
    };
    if(race_visuals_) {
        for(unsigned i=0;i<3;++i)if(!texture(original_glow_textures_[i],
            i==0?"race-glow/original-head":i==1?"race-glow/original-tail":"race-glow/original-head-outer"))return false;
        const auto& vertices=nitrous_stream_.vertices;
        buffer(UploadResourceKind::vertex_buffer,"race-nitrous/particles",
            reinterpret_cast<const unsigned char*>(vertices.data()),
            vertices.size()*sizeof(MeshVertex),sizeof(MeshVertex),vertices.size());
        table.resources.back().streamed_vertices=true;
        table.resources.back().streamed_elements=&nitrous_stream_.used;
        buffer(UploadResourceKind::index_buffer,"race-nitrous/indices",
            reinterpret_cast<const unsigned char*>(water_indices().data()),
            sizeof(water_indices()),sizeof(std::uint16_t),water_indices().size());
        if(!texture(nitrous_flame_,"race-nitrous/SFX_FIREB") ||
           (!particles_enabled_ && !texture(nitrous_purge_,"race-nitrous/SMOKEB_CS"))) return false;
        if (street_halos && !texture(glow_head_, "race-glow/street")) return false;
    } else if (!texture(glow_head_, "race-glow/head") ||
        !texture(glow_tail_, "race-glow/tail")) return false;
    const sm::Program* program = nullptr;
    for (const auto& candidate : sm::kPrograms)
        if (std::strcmp(candidate.name, "car_textured") == 0) program = &candidate;
    if (!program) { error = "glow shader program is absent"; return false; }
    for (std::size_t i = 0; i < (race_visuals_?3U:2U); ++i) {
        auto& draw = glow_templates_[i];
        draw.name = i == 0 ? "race-glow/head" : "race-glow/tail";
        draw.group = track_.scene.region.draws.size() + i;
        draw.vertex_resource = glow_first_resource_;
        draw.index_resource = glow_first_resource_ + 1;
        draw.texture_resource = glow_first_resource_ + 2 + i;
        draw.vertex_count = 4; draw.index_count = 6;
        draw.program = program;
        bool found = false;
        for (std::size_t v = 0; v < program->variant_count; ++v)
            if (std::strcmp(program->variants[v].name, "additive") == 0) {
                draw.pipeline = program->variants[v]; found = true; break;
            }
        if (!found) { error = "glow additive variant is absent"; return false; }
        draw.pipeline.depth_write = false;
        if(race_visuals_)draw.material.alpha[3]=5;
    }
    if (street_halos) {
        auto street = glow_templates_[1];
        street.name = "race-glow/road";
        street.texture_resource = table.resources.size() - 1;
        street.material.alpha[0] = 0;
        // The baked profile contains the RGB tint. world.efx doubles RGBA.
        for (unsigned channel = 0; channel < 3; ++channel)
            street.material.environment_color[channel] = 128;
        road_glows_.assign(street_halo_capacity(lamps_), street);
    }
    if(race_visuals_) {
        nitrous_template_=glow_templates_[0];
        nitrous_template_.name="race-nitrous/flame";
        nitrous_template_.material.alpha[3]=0;
        nitrous_template_.material.fallback[3]=9; // world.efx particle RGBA
        nitrous_template_.pipeline.depth_test=sm::CompareOp::less_equal;
        auto& transform=nitrous_template_.placement.rows;
        transform[0]=transform[5]=transform[10]=transform[15]=1;
        nitrous_template_.vertex_resource=glow_first_resource_+5;
        nitrous_template_.index_resource=glow_first_resource_+6;
        nitrous_template_.texture_resource=glow_first_resource_+7;
        nitrous_template_.vertex_count=nitrous_stream_.vertices.size();
        purge_template_=glow_templates_[0];
        purge_template_.name="race-nitrous/purge";
        purge_template_.material.alpha[3]=6;
        purge_template_.texture_resource=glow_first_resource_+8;
        if (particles_enabled_) {
            const auto& resources=combined_uploads_.resources;
            const auto texture=std::find_if(resources.begin(),resources.end(),[](const auto& resource){
                return resource.texture_hash==kRaceParticleAtlases[static_cast<unsigned>(RaceParticleAtlas::dust)].hash;
            });
            if(texture==resources.end()){error="missing purge fallback atlas";return false;}
            purge_template_.texture_resource=std::size_t(texture-resources.begin());
        }
    }
    return true;
}

RecordedDrawView RaceGpuScene::selected_draw(std::size_t i) const {
    // The backend freezes the dynamic definition order at upload. Only the
    // start crowd may retire, so it follows all persistent world/scene slots.
    if (i >= sky_position_ && i < sky_position_ + sky_draws_) {
        const auto& d = track_templates_.owning_draws().at(i - sky_position_);
        return {d, d.instance, track_placements_.at(d.instance), d.material, true};
    }
    if (i >= sky_position_ + sky_draws_) i -= sky_draws_;
    if (i < selection_.size()) {
        const auto& selected = selection_[i];
        const auto& draw = track_templates_.owning_draws().at(template_of_group_.at(selected.draw));
        return {draw, selected.instance, track_placements_.at(selected.instance), draw.material, true};
    }
    const auto ordinary=selection_.size()+shadow_templates_.owning_draws().size()+
        car_templates_.owning_draws().size()+rival_draws_+glow_count_;
    if(i>=ordinary) {
        auto at=i-ordinary;
        if(at<world_draws_.size()) {
            const auto& d=world_draws_[at];
            return {d,d.instance,d.placement,d.material,false};
        }
        at-=world_draws_.size();
        if(at<scene_models_.draw_count()) {
            const auto& d=scene_models_.commands().owning_draws().at(at);
            return {d,d.instance,d.placement,d.material,false,scene_models_.scene_model_visible(at,finish_scene_id_)};
        }
        const auto& d=crowd_.commands().owning_draws().at(at-scene_models_.draw_count());
        return {d,d.instance,d.placement,d.material,false,crowd_.visible()};
    }
    if (i >= selection_.size()&&i < selection_.size()+shadow_templates_.owning_draws().size()) {
        const auto& draw = shadow_templates_.owning_draws().at(i-selection_.size());
        return {draw, draw.instance, draw.placement, draw.material, false};
    }
    i -= selection_.size() + shadow_templates_.owning_draws().size();
    if (i >= car_templates_.owning_draws().size()) {
        i -= car_templates_.owning_draws().size();
        if(i<rival_slots_.size()) {
            const auto& slot=rival_slots_[i];
            const auto& r=rivals_[slot.actor];
            const auto& d=(slot.shadow?r.shadow_commands:r.commands).owning_draws()[slot.part];
            const bool submit=slot.shadow&&r.traffic?r.active&&d.material.alpha[0]>0:
                r.active||slot.shadow||d.instance==kNoHandle;
            return {d,d.instance,d.placement,d.material,false,submit};
        }
        i-=rival_slots_.size();
        if (i >= glow_count_) throw std::out_of_range("selected glow draw is out of range");
        const auto first_flame=glow_selected_.size()+road_glows_.size()+nitrous_count_;
        if(i>=first_flame&&i<first_flame+rival_flame_count_) {
            const auto& flame=rival_flames_.at(i-first_flame);
            return {flame,kNoHandle,flame.placement,flame.material,false,flame.material.alpha[0]>0};
        }
        const auto& glow = i<glow_selected_.size()?glow_selected_[i]:
            i<glow_selected_.size()+road_glows_.size()?road_glows_.at(i-glow_selected_.size()):
            i<first_flame?
            nitrous_selected_.at(i-glow_selected_.size()-road_glows_.size()):
            actor_glows_.at(i-first_flame-rival_flame_count_);
        const bool flame=i>=glow_selected_.size()+road_glows_.size() && i<first_flame &&
            glow.vertex_resource==nitrous_template_.vertex_resource;
        const bool street = i >= glow_selected_.size() && i < glow_selected_.size() + road_glows_.size();
        const bool submit = (!street && !flame && !local_second_player_) || glow.material.alpha[0] > 0;
        return {glow,kNoHandle,glow.placement,glow.material,false,submit};
    }
    const auto& draw = car_templates_.owning_draws().at(i);
    const auto first_water=car_draw_count_+kRaceVehicleParticleDraws+particles_.environment_draw_limit();
    const bool particle=particles_enabled_ && i>=car_draw_count_ && i<first_water+water_draws_;
    return {draw, draw.instance, draw.placement, draw.material, false,!particle||draw.material.alpha[0]>0};
}

bool RaceGpuScene::select_track(const TrackCullReport& visible, RaceGpuFrame& out,
                               std::size_t& entries, std::string& error,
                               std::uint8_t instance_mask,bool capture) {
    auto& selected = capture ? cube_selection_ : selection_;
    const auto limit = capture ? kRaceCubeFaceDrawLimit : draw_capacity();
    const auto extra = sky_draws_ + (capture ? 0 : shadow_templates_.owning_draws().size() + car_templates_.owning_draws().size() + rival_draws_ + glow_count_ + crowd_.draw_count() + scene_models_.draw_count() + world_draws_.size());
    selected.clear(); entries = 0; out.unplaced = 0; out.triangles = 0;
    std::fill(bucket_first_.begin(), bucket_first_.end(), kNoHandle);
    std::size_t next_bucket = 0;
    const auto& scene = track_.scene;
    // Membership is local to this view, including every capture face.
    // Separate scratch keeps the previous borrowed frame immutable.
    const bool suffix=!moved_props_.empty();
    if(suffix&&++prop_pass_==0) {
        std::fill(prop_seen_.begin(),prop_seen_.end(),0);
        ++prop_pass_;
    }
    for (std::size_t item_index=0;item_index<visible.visible.size()+moved_props_.size();++item_index) {
        TrackVisibleInstance item;
        if(item_index<visible.visible.size())item=visible.visible[item_index];
        else {
            const auto& moved=moved_props_[item_index-visible.visible.size()];
            item.section_index=moved.first;item.instance_index=moved.second;
            if(track_instance_masked_out(track_.objects.sections[item.section_index].instances[item.instance_index].flags,
                                         instance_mask))continue;
        }
        if (item.section_index >= section_first_.size() ||
            section_first_[item.section_index] == kNoHandle ||
            item.instance_index >= track_.objects.sections[item.section_index].instances.size()) {
            error = "prepared visible instance is out of range"; return false;
        }
        const auto position = section_first_[item.section_index]+item.instance_index;
        if (position >= scene.instance_handles.size()) { error = "prepared handle is out of range"; return false; }
        const auto handle = scene.instance_handles[position];
        if (handle == kNoHandle) { ++out.unplaced; continue; }
        if (handle >= scene.instances.size()) { error = "prepared instance is out of range"; return false; }
        if(suffix) {
            if(item_index<visible.visible.size())prop_seen_[handle]=prop_pass_;
            else if(prop_seen_[handle]==prop_pass_)continue;
        }
        const bool retired=expired_track_instance(handle);
        const auto mesh = scene.instances[handle].mesh;
        if (mesh >= scene.region.meshes.size()) { error = "prepared mesh is out of range"; return false; }
        const auto first = mesh_first_[mesh], last = mesh_first_[mesh+1];
        for (auto k = first; k < last; ++k) {
            const auto group = mesh_groups_[k];
            if (group >= template_of_group_.size()) { error = "prepared group is out of range"; return false; }
            auto& first_use = bucket_first_.at(retail_groups_.at(group).bucket);
            // Empty groups influence first use in the reference draw list,
            // even though record_track_commands emits no draw for them.
            if (first_use == kNoHandle) first_use = next_bucket++;
            // An expired prop still establishes its original material bucket
            // rank. Drop the draw in both visible and moved selections.
            if(retired)continue;
            const auto index = template_of_group_[group];
            if (index == kNoHandle) {
                if (!scene.region.draws[group].index_count) continue;
                error = "prepared group has no validated template"; return false;
            }
            if (index >= track_templates_.owning_draws().size() ||
                (capture && selected.size() + sky_draws_ >= limit)) {
                error = "prepared draw capacity exceeded"; return false;
            }
            if (!capture && extra + selected.size() >= limit) {
                // Signal an incomplete selection to the far-plane loop.
                // Original distance has one pass and fails cleanly; the
                // bounded diagnostic path must retain its legacy retries.
                entries = limit + 1; return true;
            }
            selected.push_back({static_cast<std::uint32_t>(handle), group, selected.size(),
                                first_use, retail_groups_[group].layer});
            out.triangles += track_templates_.owning_draws()[index].index_count/3;
        }
    }
    // Count/scatter into the same layer, first-use bucket and encounter order.
    // This avoids sorting every draw again for the main view and six cube faces.
    stable_draw_order(selected,capture?cube_scratch_:selection_scratch_,
                      bucket_cursor_,bucket_layers_,next_bucket);
    entries = selected.size();
    return true;
}
bool RaceGpuScene::load_finish_scene(FileSystemService& files,const std::filesystem::path& root,
                                     const RaceSession& session,const std::string& region,
                                     unsigned variant,std::string& error) {
    if(!ready_||finish_scene_||session.rival_count()>finish_slots_.size()||
       session.timing().outcome!=RaceOutcome::finished) {
        error="ending NIS requires a loaded, finished race";return false;
    }
    auto next=std::make_unique<StartCrowd>(&city_);
    unsigned id=0;
    if(!select_race_finish_scene(files,root,unsigned(1+session.rival_count()),session.player_position(),
                                 track_.track_number,variant,id,error,local_second_player_?2U:1U) ||
       !next->load_finish_camera(files,root,id,region,session.course(),error))return false;

    //47C160 first packs the original finishing-order records. Only the
    //single-local-player branch then moves that human to slot zero. Local
    //split retains that order independently of the Drift score table.
    finish_slots_.fill(~0U);
    finish_player_slot_=0;
    unsigned slot=local_second_player_?0:1;
    for(const auto& row:session.result_rows()) {
        if(!row.racer) {if(local_second_player_)finish_player_slot_=slot++;}
        else if(row.racer<=finish_slots_.size())finish_slots_[row.racer-1]=slot++;
    }
    for(unsigned i=0;i<session.rival_count();++i)
        if(finish_slots_[i]==~0U)finish_slots_[i]=slot++;
    finish_scene_=std::move(next);
    finish_scene_id_=id;
    finish_scene_seconds_=0;
    return true;
}
bool RaceGpuScene::prepare_visual_frame(const RaceSession& session,const VehicleState& presented,const CameraFrame& basis,unsigned view,
                                      RecordedCommands& commands,std::string& error) {
    const auto q=presented.orientation;
    const auto rotate=[&](Vec3 v){const Vec3 a{q.y*v.z-q.z*v.y,q.z*v.x-q.x*v.z,q.x*v.y-q.y*v.x};
        const Vec3 b{q.y*a.z-q.z*a.y,q.z*a.x-q.x*a.z,q.x*a.y-q.y*a.x};
        return Vec3{v.x+2*(q.w*a.x+b.x),v.y+2*(q.w*a.y+b.y),v.z+2*(q.w*a.z+b.z)};};
    const auto yup=[](Vec3 v){return Vec3{v.x,v.z,-v.y};};
    const auto& h=session.spec().handling;
    const auto com=rotate({h.centre_of_mass[0],h.centre_of_mass[1],h.centre_of_mass[2]});
    const auto pos=presented.position;
    const auto origin=yup({pos.x-com.x,pos.y-com.y,pos.z-com.z});
    HeadlightProjection light;
    if(!prepare_headlight_projection(headlight_texture_,origin,yup(rotate({1,0,0})),yup(rotate({0,0,1})),light,error))return false;
    auto& hf=commands.headlight_frame;
    const Vec3 vectors[4]={light.eye,light.right,light.up,light.forward};
    float* destinations[4]={hf.eye,hf.right,hf.up,hf.forward};
    for(unsigned i=0;i<4;++i){destinations[i][0]=float(vectors[i].x);destinations[i][1]=float(vectors[i].y);destinations[i][2]=float(vectors[i].z);}
    hf.projection[0]=float(light.focal_x);hf.projection[1]=float(light.focal_y);
    hf.options[0]=0;
    commands.headlight_texture=headlight_resource_;commands.frame.options[2]|=16U;
    commands.race_environment=car_shading_;
    if(!commands.race_environment)return true;
    commands.frame.options[2]|=32U;
    // Native 40AF2B: low quality cycles one logical face; high updates all six.
    // Initialize the full atlas before the first partial refresh.
    // Interleaved views must not advance one another's capture sequence.
    auto& next_face=cube_next_face_[view];
    commands.cube_face_mask=low_car_reflections_&&next_face ? 1U<<(next_face-1) : 63U;
    if(low_car_reflections_)next_face=next_face%6+1;
    const auto cameras=car_environment_cameras(basis,origin);
    auto& draws=commands.frontend_cube_draws;draws.reserve(kRaceCubeDrawLimit);
    std::size_t draw_count=0;
    for (unsigned face=0;face<6;++face) {
        if(!(commands.cube_face_mask & (1U<<face)))continue;
        const auto& c=cameras[face];
        auto options=race_render_options(sky_);options.world_ticks=session.timing().step_ticks;options.width=options.height=128;options.explicit_camera=&c;
        RecordedCommands face_state;
        if(!record_frame_state(options,{},face_state,error))return false;
        commands.frontend_cube_frames[face]=face_state.frame;
        TrackCamera tc;tc.eye[0]=float(c.eye.x);tc.eye[1]=float(c.eye.y);tc.eye[2]=float(c.eye.z);
        tc.target[0]=float(c.eye.x+c.forward.x);tc.target[1]=float(c.eye.y+c.forward.y);tc.target[2]=float(c.eye.z+c.forward.z);
        tc.up[0]=float(c.up.x);tc.up[1]=float(c.up.y);tc.up[2]=float(c.up.z);
        tc.aspect=1;tc.vertical_fov=1.5707963267948966F;tc.near_plane=.5F;tc.far_plane=64;
        TrackFrustum frustum;if(!track_frustum_look_at(tc,frustum)){error="cube frustum invalid";return false;}
        // Main-view selection is already stored. Reuse the immutable trees
        // and precomputed instance/group/bucket lookup, with a separate output.
        const auto mask=race_track_mask(session,face+10,0x1000U);
        if(!culler_.cull(frustum,error,nullptr,mask))return false;
        RaceGpuFrame capture;std::size_t entries=0;
        if(!select_track(culler_.result(),capture,entries,error,mask,true))return false;
        const auto append=[&](const RecordedDraw& source)->RecordedDraw& {
            // Reassign live slots so their diagnostic strings retain storage.
            // No intermediate RecordedDraw/string allocation per selection.
            if(draw_count==draws.size())draws.push_back(source);
            else draws[draw_count]=source;
            auto& draw=draws[draw_count++];draw.frontend_sprite_view=face+10;
            return draw;
        };
        for(std::size_t i=0;i<sky_draws_;++i)append(track_templates_.owning_draws()[i]);
        for(const auto& entry:cube_selection_) {
            auto& draw=append(track_templates_.owning_draws().at(template_of_group_.at(entry.draw)));
            draw.instance=entry.instance;draw.placement=track_placements_.at(entry.instance);
        }
    }
    draws.resize(draw_count);
    if(draws.size()>kRaceCubeDrawLimit){error="race cube draw capacity exceeded";return false;}
    return true;
}

bool RaceGpuScene::frame(const RaceSession& session, RaceGpuFrame& out, std::string& error, RaceFrameProfile* profile, bool reference, TimingService* timer) {
    return frame_view(session,out,error,profile,reference,timer,nullptr,0);
}
bool RaceGpuScene::set_local_second_car(const CarAssets& car,std::string& error) {
    if(!local_second_player_||!second_skids_||generation_) {
        error="second player effects must be added before the first view";return false;
    }
    return second_skids_->set_wheel_widths(root_,car,error);
}
void RaceGpuScene::advance_particles(const RaceSession& world) noexcept {
    if(particles_enabled_)
        particles_.advance(world,local_second_player_?&world.rival(0):nullptr);
    particles_.advance_exhaust(world,local_second_player_?&world.rival(0):nullptr);
    if(local_second_player_) {
        skids_->advance(world);
        second_skids_->advance(world.rival(0));
    }
}
bool RaceGpuScene::frame_split_view(const RaceSession& session,unsigned player,RaceGpuFrame& out,std::string& error,
                                    SplitLayout layout,RaceFrameProfile* profile,TimingService* timer) {
    if(player>1||!session.human_rival()||!local_second_player_) {
        error="invalid split-screen draw configuration";return false;
    }
    const auto& actor=player?session.rival(0):session;
    return frame_view(session,out,error,profile,false,timer,&actor.camera(),player,layout);
}
bool RaceGpuScene::prepare_payload(const RaceSession& session,RacePersistentPayload& payload,std::string& error) {
    if (!ready_) { error = "race scene is not loaded"; return false; }
    // No further model loads are required by the bound session.
    city_.retain_cameras();
    if(world_draws_.empty())for(unsigned w=0;w<session.course().world_objects.size();++w) {
        const auto& source=session.course().world_objects[w];
        if(!session.world_object_state(w)||
           std::find(track_.world_models.begin(),track_.world_models.end(),source.model)==track_.world_models.end())continue;
        bool found=false;
        const auto& templates=track_templates_.owning_draws();
        for(std::size_t i=static_track_definitions_;i<templates.size();++i) {
            const auto& model=templates[i];
            if(track_.scene.region.meshes[model.mesh].mesh_hash!=source.model)continue;
            found=true;world_draws_.push_back(model);world_draw_sources_.push_back(w);
        }
        if(!found){error="world model absent from track backing";return false;}
    }
    if(session.props()) {
        const auto& props=session.props()->objects();
        if(movable_instances_.empty()) {
            // Bind once in the original prop and section order. Each valid
            // section variant gets its own transform and visibility key.
            movable_instances_.assign(track_placements_.size(),fixed_prop);
            prop_seen_.resize(track_placements_.size());
            prop_bindings_.reserve(props.size());
            for(std::size_t p=0;p<props.size();++p)for(std::size_t s=0;s<track_.objects.sections.size();++s) {
                const auto& section=track_.objects.sections[s];
                const auto i=props[p].instance;
                if(section.number!=props[p].section||section_first_[s]==kNoHandle||i>=section.instances.size())continue;
                const auto handle=track_.scene.instance_handles.at(section_first_[s]+i);
                if(handle==kNoHandle)continue;
                prop_bindings_.push_back({p,s,i,handle});
                movable_instances_.at(handle)=live_prop;
            }
            moved_props_.reserve(prop_bindings_.size());
        }
    }
    if (wet_road_reflections_ && !lamps_loaded_) {
        if (!load_wet_road_lamps(root_, session.course().world, lamps_, error, static_cast<std::int16_t>(track_.track_number))) return false;
        wet_uploads_ = combined_uploads_;
        if (!append_wet_lamp_uploads(lamps_, wet_uploads_, error)) return false;
        if (!prepare_reflections(error)) return false;
        lamps_loaded_ = true;
    }
    payload.cars=car_bytes();
    payload.contacts=track_.contacts.memory.resident_bytes;
    payload.commands=cache_bytes();
    // Cached corners only save CPU transforms. The exact bounds test and
    // draw distance stay unchanged if either limit needs their storage.
    if((payload.commands>cache_limit()||payload.total()>kPersistentBudgetPlaceholder)&&!reflection_corners_.empty()) {
        std::vector<TrackReflectionCorners>{}.swap(reflection_corners_);
        payload.commands=cache_bytes();
    }
    if(payload.commands>cache_limit()){error="bound race command cache exceeds backing plan";return false;}
    if(!check_race_persistent_payload(payload,error))return false;
    payload_prepared_=true;
    return true;
}
bool RaceGpuScene::frame_view(const RaceSession& session,RaceGpuFrame& out,std::string& error,
                              RaceFrameProfile* profile,bool reference,TimingService* timer,
                              const ChaseCameraView* split_camera,unsigned split_player,SplitLayout layout) {
    if(reference && (!rivals_.empty() || crowd_.actor_count())) {
        error="multi-car reference recording is not implemented; use prepared four-car commands";return false;
    }
    // The caller may reuse its frame. Preserve the cube work buffer across
    // reset; all active draw fields and face constants are rewritten below.
    auto cube_draws=std::move(out.commands.frontend_cube_draws);
    out = {}; error.clear();
    if(!reference && race_visuals_ && car_shading_)
        out.commands.frontend_cube_draws=std::move(cube_draws);
    if(!payload_prepared_||(wet_road_reflections_&&!lamps_loaded_)||
       (session.props()&&movable_instances_.empty())) {
        RacePersistentPayload payload;
        if(!prepare_payload(session,payload,error))return false;
    }
    if(!prop_visibility_applied_&&session.props()) {
        //445B0D..445B39: absent definitions and route exclusions have no proxy.
        //Apply before all main,split,reflection and environment-cube culls.
        for(const auto& source:session.props()->excluded_spawners())
            for(std::size_t s=0;s<track_.objects.sections.size();++s) {
                auto& section=track_.objects.sections[s];
                if(section.number!=source.section||source.instance>=section.instances.size())continue;
                section.instances[source.instance].flags|=0x10U;
                if(section_first_[s]==kNoHandle)continue;
                const auto at=section_first_[s]+source.instance;
                if(at>=track_.scene.instance_handles.size())continue;
                const auto handle=track_.scene.instance_handles[at];
                if(handle!=kNoHandle)track_.scene.instances.at(handle).instance_flags|=0x10U;
            }
        prop_visibility_applied_=true;
    }
    const auto instance_mask=race_track_mask(session,split_camera?split_player+1U:1U,0x2000U);
    const auto reflection_mask=race_track_mask(session,4,0x800U);
    crowd_.frame(session);
    update_window_draws(car_templates_,window_draws_,session.window_damage_parts());
    for(const auto& a:animated_textures_) {
        const auto phase=texture_animation_phase(track_.animations[a.animation],std::uint32_t(session.world_visual_frame()));
        for(std::size_t i=0;i<a.frames.size();++i)texture_aliases_[a.first+i].frame=a.frames[(i+phase)%a.frames.size()];
    }

    if(skids_&&!split_camera)skids_->advance(session);
    if (profile) *profile = {};
    if (profile && !timer) { error = "race profiling requires a timing service"; return false; }
    if (!reference && generation_ == std::numeric_limits<std::uint64_t>::max()) {
        error = "command generation exhausted"; return false;
    }
    if (!generation_) city_.retain_cameras();
    if (!reference) ++generation_;
    auto start = profile ? timer->now_us() : 0;
    auto stage = [&](double RaceFrameProfile::* field) {
        if (!profile) return;
        const auto end = timer->now_us();
        profile->*field += (end-start)/1000.0;
        start = end;
    };
    VehicleState presented=session.car();auto presented_animation=session.animation();
    const bool start_car=crowd_.car(session,presented,&presented_animation);
    if(!start_car&&!finish_scene_)crowd_.released_wheels(session,presented_animation);
    if(finish_scene_&&!finish_scene_->finish_car(finish_player_slot_,finish_scene_seconds_,session.course(),session.spec(),presented,presented_animation)) {
        error="ending NIS human pose unavailable";return false;
    }
    // Authored finish poses have unlit stop lenses, including the human.
    const double presented_brake=finish_scene_?0:session.light_service_brake();
    std::optional<std::array<VehicleState,3>> finish_rivals;
    if(finish_scene_)finish_rivals.emplace();
    const auto& chase=split_camera?*split_camera:session.camera();
    const auto& view_driver=split_camera&&split_player?session.rival(0):session;
    // The held Drift driver already occupies the last key. Light the
    // displayed car, including the projector sent with an early track.
    const auto& light_car=(finish_scene_||(start_car && &view_driver==&session))?
                          presented:view_driver.car();
    const bool hide_player=chase.pov==2&&(!split_camera||split_player==0)&&!view_driver.crash_camera_event()&&
        !session.start_cinematic()&&!start_car&&!finish_scene_;
    const bool hide_guest=split_camera&&split_player==1&&chase.pov==2&&!view_driver.crash_camera_event();
    if (!drive_place_instances(base_, presented, session.spec(), car_.instances,
                               &presented_animation)) {
        error = "race car placement failed"; return false;
    }
    for(std::size_t d=0;d<world_draws_.size();++d) {
        const auto* state=session.world_object_state(world_draw_sources_[d]);
        if(!state){error="world model controller disappeared";return false;}
        auto& draw=world_draws_[d];
        for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)draw.placement.rows[4*r+c]=state->rigid_body.axes[r][c];
        for(unsigned c=0;c<3;++c)draw.placement.rows[12+c]=state->rigid_body.position[c];
    }
    if(session.props()) {
        const auto& props=session.props()->objects();
        for(auto& binding:prop_bindings_) {
            if(binding.expired)continue;
            const auto& prop=props.at(binding.prop);
            if(!prop.moved&&!prop.expired)continue;
            const auto handle=binding.handle;
            if(!binding.listed) {
                const auto key=std::make_pair(binding.section,binding.instance);
                if(std::find(moved_props_.begin(),moved_props_.end(),key)==moved_props_.end())moved_props_.push_back(key);
                binding.listed=true;
            }
            binding.expired=prop.expired;
            if(prop.expired) {
                movable_instances_[handle]=expired_prop;
                // The moved list and culler keys may be unchanged.
                order_.valid=false;
            }
            const auto axes=race_prop_visual_axes(prop);auto& placement=track_placements_.at(handle);
            for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)placement.rows[4*row+col]=axes[row][col];
            const auto origin=race_prop_visual_position(prop);
            for(unsigned col=0;col<3;++col)placement.rows[12+col]=origin[col];
            if(prop.expired)std::fill(std::begin(placement.rows),std::end(placement.rows),0.F);
            auto& instance=track_.scene.instances[handle];
            for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)instance.transform.linear[3*r+c]=placement.rows[4*r+c];
            for(unsigned c=0;c<3;++c)instance.transform.translation[c]=placement.rows[12+c];
            if (!reflection_instances_.empty()) update_reflection_instance(handle);

        }
    }
    const auto shadow = place_car_shadow(shadow_asset_,presented,session.spec(),session.course().world);
    // Lighting follows the actual body pose, even during start and finish
    // sequences. The split camera can follow the guest without swapping cars.
    constexpr unsigned traffic_slot=RecordedCommands::race_light_slots-1;
    std::array<VehicleVec3,traffic_slot> light_positions{};
    light_positions[0]=drive_body_origin(presented,session.spec());
    const auto traffic_count=session.traffic()?session.traffic()->actors().size():0;
    if(session.rival_count()+traffic_count!=rivals_.size()){error="actor render/simulation roster differs";return false;}
    for(std::size_t i=0;i<rivals_.size();++i) {
        auto& r=rivals_[i];bool active=true;
        CarShadowPlacement shadow_placement;
        if(!r.traffic) {
            const auto& actor=session.rival(i);
            update_window_draws(r.commands,r.window_draws,actor.window_damage_parts());
            active=finish_scene_||(session.actor_visible(unsigned(i)+1)&&!(hide_guest&&i==0));
            const auto* car=&actor.car();
            const auto* animation=&actor.animation();
            CarAnimationState finish_animation;
            if(finish_scene_) {
                finish_animation=*animation;
                auto& pose=finish_rivals->at(i);pose=*car;
                if(!finish_scene_->finish_car(finish_slots_.at(i),finish_scene_seconds_,session.course(),actor.spec(),pose,finish_animation)) {
                    error="ending NIS rival pose unavailable";return false;
                }
                car=&pose;animation=&finish_animation;
            }
            r.stops.apply(r.commands,animation->braking);
            if(!drive_place_instances(r.base,*car,actor.spec(),r.scene.instances,animation)) {
                error="rival body placement failed";return false;
            }
            if(active && r.shadow.texture.usable())shadow_placement=finish_scene_?
                place_car_shadow(r.shadow,*car,actor.spec(),session.course().world):place_car_shadow(r.shadow,actor);
            if(active && i+1<traffic_slot)light_positions[i+1]=drive_body_origin(*car,actor.spec());
            r.service_brake=finish_scene_?0:actor.light_service_brake();
        } else {
            const auto& actor=session.traffic()->actors().at(i-session.rival_count());active=!finish_scene_&&actor.active;r.service_brake=actor.driver.pedals.brake;
            if(active)r.shadow_history.observe(actor.activations,r.shadow,r.silhouette.get());
            if(active) {
                if(!drive_place_instances(r.base,actor.car,actor.setup.spec,r.scene.instances,&actor.animation)) {
                    error="traffic body placement failed";return false;
                }
                if(r.shadow.texture.usable())
                    shadow_placement=place_car_shadow(r.shadow,actor.car,actor.setup.spec,session.course().world);
            }
        }
        r.active=active;
        if(r.shadow.texture.usable()) {
            if(!active)shadow_placement.alpha=0;
            auto& draws=r.shadow_commands.owning_draws();
            update_car_shadow_draw(shadow_placement,draws[r.silhouette?1:0]);
            if(r.neon)update_car_neon_draw(r.neon->color,float(session.world_visual_frame())*float(kDriveFrameSeconds),
                shadow_placement,draws.back());
        }
        for(auto& draw:r.commands.owning_draws())if(draw.instance!=kNoHandle) {
            const auto& instance=r.scene.instances.at(draw.instance);
            std::copy(std::begin(instance.transform),std::end(instance.transform),draw.placement.rows);
            // Keep immutable upload/prefix identity. Inactive pool entries are
            // degenerate triangles, never a visible car at a placeholder pose.
            if(!active)std::fill(std::begin(draw.placement.rows),std::end(draw.placement.rows),0.F);
            draw.material.alpha[3]=float(!r.stops.images.empty()&&instance.lamp_mode>=2?0:instance.lamp_mode);
            draw.race_light_slot=static_cast<std::uint8_t>(r.traffic||i+1>=traffic_slot?traffic_slot:i+1);
        }
    }
    for (double far = original_draw_distance_ ? 10000.0 : 250.0;
         far >= 31.25; far = original_draw_distance_ ? 0.0 : far*0.5) {
        RenderOptions options = race_render_options(sky_);
        options.world_ticks=session.timing().step_ticks;
        options.track_reflection_mask=reflection_mask;
        options.texture_filter = texture_filter_;
        options.car_shading=car_shading_;
        if (car_shading_) options.material_state=MaterialStateMode::retail;
        options.wet_road_reflections = wet_road_reflections_;
        options.wet_lamps = wet_road_reflections_ ? &lamps_ : nullptr;
        // The texture comparison and replay tools use the unpatched lens.
        const auto target_width=options.width,target_height=options.height;
        const bool widescreen_camera=race_visuals_||split_camera||widescreen_camera_;
        unsigned lens_width=options.width,lens_height=options.height;
        if(widescreen_camera){lens_width=640;lens_height=480;}
        if(split_camera) {
            const auto view=split_viewport(target_width,target_height,layout,split_player);
            options.width=view.width;options.height=view.height;
            const auto reference=split_viewport(640,480,layout,split_player);
            lens_width=reference.width;lens_height=reference.height;
        }
        const auto projection = widescreen_camera ? ChaseFovMode::retail_widescreen
                                                               : ChaseFovMode::retail;
        if (!drive_render_camera(chase, projection,
                                 options.width, options.height, options.camera, error,
                                 double(lens_width)/lens_height)) return false;
        crowd_.camera(session,options.camera,lens_width,lens_height);
        if(finish_scene_&&!finish_scene_->finish_camera(finish_scene_seconds_,options.camera,lens_width,lens_height)) {
            error="ending NIS camera pose unavailable";return false;
        }
        // Authored start and finish shots replace the chase lens. Preserve
        // their vertical framing while using square pixels in the live view.
        if (widescreen_camera) options.camera.focal_x_override =
            options.camera.focal_y_override * double(options.height) / double(options.width);
        options.camera.far_plane = far;
        CameraFrame basis;
        if (!make_camera_frame(options.camera, options.width, options.height, basis, error)) return false;
        if (shadow_silhouette_) {
            const CarShadowView shadow_view{basis,car_shadow_view_pixel_scale(options.camera.native_fov),
                                           split_camera!=nullptr};
            shadow_silhouette_->update(presented,session.spec(),session.course().world,shadow_view,shadow_light_,!hide_player,
                                       shadow_templates_.owning_draws().front());
            for (std::size_t i = 0; i < rivals_.size(); ++i) {
                auto& visual = rivals_[i];
                auto& draw = visual.shadow_commands.owning_draws().front();
                if (visual.traffic) {
                    const auto& actor = session.traffic()->actors().at(i-session.rival_count());
                    visual.silhouette->update(actor.car,actor.setup.spec,session.course().world,shadow_view,shadow_light_,visual.active,draw);
                } else {
                    const auto& actor = session.rival(i);
                    visual.silhouette->update(finish_scene_?finish_rivals->at(i):actor.car(),actor.spec(),
                        session.course().world,shadow_view,shadow_light_,visual.active,draw);
                }
            }
        }
        glow_count_=nitrous_count_=rival_flame_count_=actor_glow_count_=0;
        if (glows_enabled_ && race_visuals_) {
            place_original_car_glows(glow_anchors_,car_,basis,options.width,presented_brake,false,light_sprites_);
            for(const auto& sprite:light_sprites_) {
                auto& draw=glow_selected_[glow_count_++];draw=glow_templates_[sprite.texture];
                std::copy(std::begin(sprite.transform),std::end(sprite.transform),draw.placement.rows);
                for(unsigned c=0;c<3;++c)draw.material.environment_color[c]=sprite.rgba[c];
                draw.material.alpha[0]=hide_player?0.F:float(sprite.rgba[3])/255;
            }
            // The projection fixes angular size, independently of output resolution.
            // Correct for the aspect of this view (including either split layout).
            const auto reference = unsigned(std::clamp(std::round(640.0 * basis.focal_y / basis.focal_x),
                                                       1.0, 65535.0));
            const double aspect = double(options.height) * basis.focal_y /
                                  (double(options.width) * basis.focal_x);
            constexpr double spread = 1.585;
            std::size_t active = 0;
            for (const auto& lamp : lamps_.lights) {
                // The exact radial test below rejects distance squared >=40000.
                if(std::abs(double(lamp.position[0])-basis.eye.x)>=200 ||
                   std::abs(double(lamp.position[1])+basis.eye.z)>=200)continue;
                auto sprite = place_original_road_glow(lamp.position, lamp.direction, basis, reference);
                if (!sprite.rgba[3]) continue;
                if (active >= road_glows_.size()) {
                    error = "street halo visibility exceeded the reserved pool";
                    return false;
                }
                auto& draw = road_glows_[active++];
                for (unsigned j = 0; j < 3; ++j) {
                    sprite.transform[j] *= float(spread * aspect);
                    sprite.transform[8+j] *= float(spread);
                }
                std::copy(std::begin(sprite.transform), std::end(sprite.transform), draw.placement.rows);
                draw.material.alpha[0] = float(sprite.rgba[3]) / 255;
            }
            for (; active < road_glows_.size(); ++active) road_glows_[active].material.alpha[0] = 0;
            glow_count_+=road_glows_.size();
            // One stable submission per pipe, one shared streamed vertex buffer.
            particles_.advance_exhaust(session,local_second_player_?&session.rival(0):nullptr);
            nitrous_stream_.used=0;
            const auto emit_flames=[&](const CarExhaustAnchors& anchors,unsigned owner,
                                       bool visible,auto& selected,std::size_t& count) {
                for(unsigned i=0;i<anchors.size();++i)if(anchors[i].marker.present) {
                    const auto start=nitrous_stream_.used/4;
                    if(visible && !finish_scene_)stream_exhaust(particles_,owner,i,basis,nitrous_stream_);
                    const auto quads=nitrous_stream_.used/4-start;
                    auto& draw=selected[count++];draw=nitrous_template_;
                    draw.first_index=quads?static_cast<std::uint32_t>(6*start):0;
                    draw.index_count=static_cast<std::uint32_t>(6*std::max<std::size_t>(quads,1));
                    draw.material.alpha[0]=quads?1.F:0.F;
                }
            };
            emit_flames(exhaust_anchors_,0,!hide_player,nitrous_selected_,nitrous_count_);
            for(std::size_t i=0;i<session.rival_count();++i)
                emit_flames(rivals_[i].exhaust,unsigned(i+1),rivals_[i].active,rival_flames_,rival_flame_count_);
            const auto purge=place_nitrous_purge(glow_anchors_,car_,basis,
                !particles_enabled_&&session.nitrous_purging(),session.world_visual_frame());
            for(std::size_t i=0;i<purge.size();++i)if(!glow_anchors_[i].empty()) {
                const auto& puff=purge[i];
                auto& draw=nitrous_selected_[nitrous_count_++];draw=purge_template_;
                std::copy(std::begin(puff.transform),std::end(puff.transform),draw.placement.rows);
                for(unsigned c=0;c<3;++c)draw.material.environment_color[c]=puff.rgba[c];
                draw.material.alpha[0]=float(puff.rgba[3])/255;
            }
            glow_count_+=nitrous_count_+rival_flame_count_;
            for(auto& actor:rivals_) {
                place_original_car_glows(actor.anchors,actor.scene,basis,options.width,actor.service_brake,actor.traffic,actor.light_sprites);
                for(const auto& light:actor.light_sprites) {
                    if(actor_glow_count_>=actor_glows_.size()){error="actor glow capacity differs from live roster";return false;}
                    auto& draw=actor_glows_[actor_glow_count_++];draw=glow_templates_[light.texture];
                    std::copy(std::begin(light.transform),std::end(light.transform),draw.placement.rows);
                    for(unsigned c=0;c<3;++c)draw.material.environment_color[c]=light.rgba[c];
                    draw.material.alpha[0]=actor.active?float(light.rgba[3])/255:0;
                    if(!actor.active)std::fill(std::begin(draw.placement.rows),std::end(draw.placement.rows),0.F);
                }
            }
            glow_count_+=actor_glow_count_;
        } else if (glows_enabled_) {
            const auto sprites = place_car_glows(glow_anchors_, car_, basis,
                                                 presented_animation.braking);
            // Keep the package draw count invariant even when the view-facing
            // gate fades a sprite out. Zero-radius slots rasterize no pixels.
            for (std::size_t i = 0; i < sprites.size(); ++i) {
                const auto& sprite = sprites[i];
                auto& draw = glow_selected_[i];
                draw = glow_templates_[sprite.head ? 0 : 1];
                draw.material.alpha[0] = static_cast<float>(sprite.opacity);
                car_glow_transform(sprite, basis, draw.placement.rows);
                ++glow_count_;
            }
        }
        TrackCamera camera;
        camera.eye[0] = float(basis.eye.x); camera.eye[1] = float(basis.eye.y); camera.eye[2] = float(basis.eye.z);
        camera.target[0] = float(options.camera.target.x); camera.target[1] = float(options.camera.target.y);
        camera.target[2] = float(options.camera.target.z);
        camera.up[0] = float(basis.up.x); camera.up[1] = float(basis.up.y); camera.up[2] = float(basis.up.z);
        camera.aspect = float(basis.focal_y/basis.focal_x);
        camera.vertical_fov = float(options.camera.fov_y_deg * (3.14159265358979323846/180));
        camera.near_plane = float(options.camera.near_plane); camera.far_plane = float(far);
        TrackFrustum frustum;
        if (!track_frustum_look_at(camera, frustum)) { error = "race camera frustum invalid"; return false; }
        const TrackResidency* residency = nullptr;
        if (original_draw_distance_) {
            const float xy[2] = {camera.eye[0], -camera.eye[2]};
            const auto zone = find_track_zone(visibility_zones_,xy);
            residency = zone == kTrackZoneNone ? &no_zone_ : &zone_residency_.at(zone);
        }
        if (!reference) {
            if (!culler_.cull(frustum,error,residency,instance_mask)) return false;
            stage(&RaceFrameProfile::cull_ms);
            // Cull the current camera and residency every time. Only skip
            // expansion and sorting for identical ordered inputs. The moved
            // suffix is append-only, and cube faces use separate storage.
            const auto& items=culler_.result().visible;
            std::size_t entries=selection_.size();
            if(order_.valid&&order_.mask==instance_mask&&order_.moved==moved_props_.size()&&
               items.size()==order_.keys.size()&&selected_draw_count()<=draw_capacity()&&
               std::equal(items.begin(),items.end(),order_.keys.begin(),
                [](const TrackVisibleInstance& item,const VisibleOrder::Key& key){
                    return item.section_index==key.section&&item.instance_index==key.instance;
                })) {
                out.triangles=order_.triangles;out.unplaced=order_.unplaced;
            } else {
                order_.valid=false;
                if (!select_track(culler_.result(),out,entries,error,instance_mask)) return false;
                sky_position_ = selection_.size();
                for (std::size_t i = 0; i < selection_.size(); ++i) {
                    const auto& d = track_templates_.owning_draws()[template_of_group_[selection_[i].draw]];
                    if (d.pipeline.blend) { sky_position_ = i; break; }
                }
                if(entries<=draw_capacity()&&items.size()<=order_.keys.capacity()) {
                    order_.keys.clear();
                    for(const auto& item:items)
                        order_.keys.push_back({std::uint32_t(item.section_index),std::uint32_t(item.instance_index)});
                    order_.mask=instance_mask;order_.moved=moved_props_.size();
                    order_.triangles=out.triangles;order_.unplaced=out.unplaced;
                    order_.valid=true;
                }
            }
            stage(&RaceFrameProfile::list_ms);
            if (sky_draws_ + entries + crowd_.draw_count() + scene_models_.draw_count() + shadow_templates_.owning_draws().size() + car_templates_.owning_draws().size() + rival_draws_ + glow_count_ + world_draws_.size() > draw_capacity()) continue;
            const auto ground_index = shadow_silhouette_ ? 1U : 0U;
            auto& shadow_draw = shadow_templates_.owning_draws()[ground_index];
            update_car_shadow_draw(shadow,shadow_draw);
            if(neon_asset_.enabled)update_car_neon_draw(neon_asset_.color,float(session.world_visual_frame())*float(kDriveFrameSeconds),shadow,
                shadow_templates_.owning_draws()[ground_index+1]);
            for (auto& draw : car_templates_.owning_draws()) {
                if (draw.instance != kNoHandle) {
                    if (draw.instance >= car_.instances.size()) { error = "prepared car instance is out of range"; return false; }
                    const auto& instance = car_.instances[draw.instance];
                    std::copy(std::begin(instance.transform),std::end(instance.transform),draw.placement.rows);
                    draw.material.alpha[3]=float(!player_stops_.images.empty()&&instance.lamp_mode>=2?0:instance.lamp_mode);
                    if(hide_player)
                        std::fill(std::begin(draw.placement.rows),std::end(draw.placement.rows),0.F);
                }
            }
            player_stops_.apply(car_templates_,presented_animation.braking);
            std::size_t effects=car_draw_count_;
            if (particles_enabled_) {
                place_particle_commands(car_templates_,effects,particles_,basis,particle_streams_);
                effects+=water_draws_+kRaceVehicleParticleDraws+particles_.environment_draw_limit();
            }
            if(skids_)skids_->place(car_templates_,effects,&basis);
            if(second_skids_)second_skids_->place(car_templates_,effects+3,&basis);
            if (!record_frame_state(options,{},out.commands,error)) return false;
            if(split_camera){out.commands.width=target_width;out.commands.height=target_height;}
            stage(&RaceFrameProfile::car_ms);
            out.track_draws = sky_draws_ + selection_.size(); out.car_draws = car_draw_count_+rival_draws_;
            out.particle_draws = effects-car_draw_count_;
            out.glow_draws = glow_count_;
            out.visible = culler_.result().visible.size(); out.far_plane = far;
            stage(&RaceFrameProfile::track_ms);
            for (std::size_t i = 0; i < sky_draws_; ++i)
                out.triangles += track_templates_.owning_draws()[i].index_count/3;
            if (out.triangles > RenderLimits{}.max_submitted_triangles) {
                error = "prepared submitted triangle capacity exceeded"; return false;
            }
            for (const auto& draw : car_templates_.owning_draws()) out.triangles += draw.index_count/3;
            for (const auto& d : shadow_templates_.owning_draws()) out.triangles += d.index_count/3;
            for(const auto& r:rivals_) {
                for(const auto& d:r.commands.owning_draws())out.triangles+=d.index_count/3;
                for (const auto& d : r.shadow_commands.owning_draws()) out.triangles += d.index_count/3;
            }
            out.triangles += 2*glow_count_;
            for(std::size_t i=0;i<nitrous_count_;++i)out.triangles+=nitrous_selected_[i].index_count/3-2;
            for(std::size_t i=0;i<rival_flame_count_;++i)out.triangles+=rival_flames_[i].index_count/3-2;
            for(const auto& draw:world_draws_)out.triangles+=draw.index_count/3;
            for(std::size_t i=0;i<scene_models_.draw_count();++i)
                if(scene_models_.scene_model_visible(i,finish_scene_id_))
                    out.triangles+=scene_models_.commands().owning_draws()[i].index_count/3;
            if(out.triangles>RenderLimits{}.max_submitted_triangles) {
                error="four-car triangle capacity exceeded";return false;
            }
            const auto reflection_start = profile ? timer->now_us() : 0;
            reflection_selection_.clear(); lamp_draws_.clear();
            if (wet_road_reflections_) {
                options.material_state = MaterialStateMode::retail;
                if (!select_reflections(basis, residency, error,reflection_mask) ||
                    !record_lamp_reflections(options, wet_uploads_, lamp_draws_, error, &basis)) return false;
                if (reflection_selection_.size()+lamp_draws_.size() > 4096) { error = "reflection capacity exceeded"; return false; }
            }
            const auto visual_start = profile ? timer->now_us() : 0;
            if (profile) profile->road_reflections_ms = (visual_start-reflection_start)/1000.0;
            if(race_visuals_ && !prepare_visual_frame(view_driver,light_car,basis,split_player,out.commands,error))return false;
            if(out.commands.race_environment) {
                const auto lighting=[&](VehicleVec3 p) {
                    const float raw[3]={float(p.x),float(p.y),float(p.z)};
                    std::array<FrontendPointLight,10> local;
                    const auto count=select_track_car_lights(lamps_,raw,local);
                    return race_point_lighting(local.data(),count,raw,basis);
                };
                out.commands.frontend_light=lighting(light_positions[0]);
                const float origin[3]={};
                auto& lights=out.commands.actor_lights;
                lights.back()=race_point_lighting(nullptr,0,origin,basis);
                for(unsigned j=1;j<traffic_slot;++j)
                    lights[j-1]=j<=session.rival_count() && rivals_[j-1].active?
                        lighting(light_positions[j]):lights.back();
            }
            if (profile) profile->race_visuals_ms = (timer->now_us()-visual_start)/1000.0;
            out.commands.source_ = this; out.commands.generation_ = generation_;
            stage(&RaceFrameProfile::combine_ms);
            return true;
        }
        TrackCullOptions cull_options;
        cull_options.instance_mask = instance_mask;
        if (residency) cull_options.residency = *residency;
        const auto visible = cull_track_region(track_.objects, frustum, cull_options);
        if (!visible.ok() || !visible.policy_held) { error = "race visibility policy degraded"; return false; }
        stage(&RaceFrameProfile::cull_ms);
        TrackDrawList list;
        TrackDrawListOptions list_options;
        list_options.order = TrackDrawOrder::retail_bucket;
        if (!build_track_draw_list(track_.scene, visible, list_options, list, error)) return false;
        stage(&RaceFrameProfile::list_ms);
        RecordedCommands car_commands;
        if (!record_car_commands(car_, options, {}, skin_source_, car_commands, error)) return false;
        if(!player_stops_.images.empty())
            for(auto& draw:car_commands.owning_draws())if(draw.material.alpha[3]>=2)draw.material.alpha[3]=0;
        if(hide_player)
            for(auto& draw:car_commands.owning_draws())
                std::fill(std::begin(draw.placement.rows),std::end(draw.placement.rows),0.F);
        if (particles_enabled_) {
            if (!append_particle_commands(car_commands,particle_textures_,particles_.environment_draw_limit(),error,kNoHandle,particle_streams_,particle_sheet_)) return false;
            place_particle_commands(car_commands,car_draw_count_,particles_,basis,particle_streams_);
        }
        if(skids_) {if(!skids_->append(car_commands,error))return false;
            skids_->place(car_commands,car_draw_count_+(particles_enabled_?water_draws_+kRaceVehicleParticleDraws+particles_.environment_draw_limit():0),&basis);}
        RecordedCommands shadow_commands;
        if (!record_car_shadow_commands(shadow_asset_, shadow, options, shadow_commands, error)) return false;
        if(neon_asset_.enabled) {
            RecordedCommands neon,combined;
            if(!record_car_neon_commands(neon_asset_,float(session.world_visual_frame())*float(kDriveFrameSeconds),shadow,options,neon,error)||
               !combine_race_commands(std::move(shadow_commands),neon,combined,error))return false;
            shadow_commands=std::move(combined);
        }
        if (shadow_silhouette_) {
            auto draw = shadow_templates_.owning_draws().front();
            if (!shadow_silhouette_->append(shadow_commands.owning_uploads(),shadow_ramp_,kNoHandle,draw,error)) return false;
            draw.material.alpha[0] = shadow_templates_.owning_draws().front().material.alpha[0];
            shadow_commands.owning_draws().insert(shadow_commands.owning_draws().begin(),std::move(draw));
        }
        stage(&RaceFrameProfile::car_ms);
        if (sky_draws_ + list.entries.size() + shadow_commands.owning_draws().size() + car_commands.owning_draws().size() + glow_count_ + world_draws_.size() + scene_models_.draw_count() > draw_capacity()) continue;
        RecordedCommands track_commands;
        options.material_state = MaterialStateMode::retail;
        // Keep the reference resource namespace in the same order as the
        // prepared path, including persistent world/scene resources before
        // wet lamp uploads. Scene draws keep their prepared resource handles.
        auto track_options = options;
        track_options.wet_road_reflections = false;
        track_options.wet_lamps = nullptr;
        if (!record_track_commands(track_.scene, list, track_options, {}, track_commands, error)) return false;
        if (wet_road_reflections_) track_commands.frame.options[2] |= 2U;
        stage(&RaceFrameProfile::track_ms);
        RaceGpuFrame result;
        result.car_draws = car_draw_count_; result.track_draws = track_commands.owning_draws().size();
        result.particle_draws = particles_enabled_ ? water_draws_+kRaceVehicleParticleDraws+particles_.environment_draw_limit() : 0;
        result.glow_draws = glow_count_;
        result.visible = visible.visible.size(); result.unplaced = list.cost.visible_unplaced;
        result.far_plane = far; result.triangles = 0;
        for (const auto& draw : track_commands.owning_draws()) result.triangles += draw.index_count/3;
        for (const auto& draw : car_commands.owning_draws()) result.triangles += draw.index_count/3;
        for (const auto& draw : shadow_commands.owning_draws()) result.triangles += draw.index_count/3;
        append_shadow_commands(track_commands, shadow_commands);
        const auto car_first=track_commands.owning_draws().size();
        if (!combine_race_commands(std::move(track_commands), car_commands, result.commands, error,resource_limit())) return false;
        if(!car_state_uploads_.resources.empty()) {
            auto& uploads=result.commands.owning_uploads();
            const auto damage_base=uploads.resources.size();
            append_car_resources(uploads,car_state_uploads_);
            if(presented_animation.braking&&!player_stops_.images.empty()) {
                const auto first=uploads.resources.size()-player_stops_.images.size();
                auto& draws=result.commands.owning_draws();
                for(auto i=car_first;i<draws.size();++i) {
                    auto& tex=draws[i].texture_resource;
                    if(tex==kNoHandle)continue;
                    const auto hash=uploads.resources.at(tex).texture_hash;
                    for(std::size_t j=0;j<player_stops_.images.size();++j) {
                        const auto& keys=player_stops_.images[j].unlit;
                        if(std::find(keys.begin(),keys.end(),hash)!=keys.end())tex=first+j;
                    }
                }
            }
            for(auto& draw:result.commands.owning_draws()) {
                if(draw.texture_resource==kNoHandle)continue;
                if(!crash_windows_enabled_||draw.window_slot<0)continue;
                const unsigned level=car_window_level(session.window_damage_parts(),draw.window_slot%6);
                if(level)draw.texture_resource=damage_base+2*(level-1)+draw.window_slot/6;
            }
        }
        if (glows_enabled_) {
            auto& uploads = result.commands.owning_uploads();
            if (uploads.resources.size() != glow_first_resource_) {
                error = "reference glow resource offset differs"; return false;
            }
            append_glow_resources(uploads, combined_uploads_, glow_first_resource_);
            if(race_visuals_) {
                const auto sprites=place_original_car_glows(glow_anchors_,car_,basis,options.width,presented_brake);
                for(const auto& sprite:sprites) {
                    auto draw=glow_templates_[sprite.texture];
                    std::copy(std::begin(sprite.transform),std::end(sprite.transform),draw.placement.rows);
                    for(unsigned c=0;c<3;++c)draw.material.environment_color[c]=sprite.rgba[c];
                    draw.material.alpha[0]=float(sprite.rgba[3])/255;
                    result.commands.owning_draws().push_back(std::move(draw));
                }
                for (const auto& draw : road_glows_)
                    result.commands.owning_draws().push_back(draw);
                for(std::size_t i=0;i<nitrous_count_;++i)
                    result.commands.owning_draws().push_back(nitrous_selected_[i]);
            } else {
            const auto reference_sprites = place_car_glows(glow_anchors_, car_, basis,
                                                            presented_animation.braking);
            for (std::size_t i = 0; i < reference_sprites.size(); ++i) {
                RecordedDraw draw = glow_templates_[reference_sprites[i].head ? 0 : 1];
                draw.material.alpha[0] = static_cast<float>(reference_sprites[i].opacity);
                car_glow_transform(reference_sprites[i], basis, draw.placement.rows);
                result.commands.owning_draws().push_back(std::move(draw));
            }
            }
            result.triangles += 2*glow_count_;
            for(std::size_t i=0;i<nitrous_count_;++i)result.triangles+=nitrous_selected_[i].index_count/3-2;
            DrawExecutionPlan plan;
            if (!validate_recorded_commands(result.commands,error) ||
                !plan_draw_execution(result.commands,plan,error)) return false;
        }
        if(scene_models_.draw_count() &&
           result.commands.owning_uploads().resources.size()<combined_uploads_.resources.size())
            append_glow_resources(result.commands.owning_uploads(),combined_uploads_,
                                  result.commands.owning_uploads().resources.size());
        if (wet_road_reflections_) {
            if (!append_wet_lamp_uploads(lamps_, result.commands.owning_uploads(), error) ||
                !record_track_reflections(track_.scene, options,
                                          result.commands.owning_uploads(),
                                          result.commands.reflections, error, true, residency)) return false;
        }
        for(auto& draw:result.commands.owning_draws()) {
            const auto original=draw.texture_resource;
            for(const auto& alias:texture_aliases_)if(alias.resource==original){draw.texture_resource=alias.frame;break;}
        }
        stage(&RaceFrameProfile::combine_ms);
        for(const auto& draw:world_draws_){result.commands.owning_draws().push_back(draw);result.triangles+=draw.index_count/3;}
        for(std::size_t i=0;i<scene_models_.draw_count();++i)if(scene_models_.scene_model_visible(i,finish_scene_id_)) {
            const auto& draw=scene_models_.commands().owning_draws()[i];
            result.commands.owning_draws().push_back(draw);result.triangles+=draw.index_count/3;
        }
        if(result.triangles>RenderLimits{}.max_submitted_triangles){error="world model triangle capacity exceeded";return false;}
        out = std::move(result); return true;
    }
    error = original_draw_distance_ ? "original-distance frame exceeds reserved draws; no distance fallback" :
        "complete track plus car list exceeds 2047 draws at minimum far plane"; return false;
}
} // namespace nfsu
