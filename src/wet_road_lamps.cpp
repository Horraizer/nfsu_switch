#include "nfsu/track_reflections.h"
#include "nfsu/track_zones.h"
#include "nfsu/texture_decode.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace nfsu {
namespace {
constexpr float kNoStreetReflection = 9999.0F; // 544952, mode 2 only.
std::uint32_t word(const unsigned char* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1])<<8) | (std::uint32_t(p[2])<<16) | (std::uint32_t(p[3])<<24);
}
std::uint16_t half(const unsigned char* p) {
    return std::uint16_t(p[0]) | (std::uint16_t(p[1])<<8);
}
float scalar(const unsigned char* p) { auto bits = word(p); float f; std::memcpy(&f, &bits, 4); return f; }
}
// Native 5413E0, 58DC50 and 58DCA0: overlapping cells are resolved
// in authored order, before 5411B0 applies each light's radius test.
std::size_t select_track_car_lights(const WetRoadLamps& lamps,const float (&position)[3],
                                    std::array<FrontendPointLight,10>& selected) noexcept {
    const auto leaf=[&](const auto& visit,std::size_t index,unsigned depth)->const CarLightNode* {
        if(depth>16 || index>=lamps.light_tree.size())return nullptr;
        const auto& node=lamps.light_tree[index];
        for(unsigned k=0;k<3;++k)
            // 58DC50 and each 58DCA0 child compare before rounding the
            // subtraction to float. Both faces of an axis are exclusive.
            if(!(std::abs(double(position[k])-node.center[k])<node.extent[k]))return nullptr;
        if(node.count<=0)return &node;
        for(int j=0;j<node.count && j<10;++j)
            if(const auto* hit=visit(visit,node.indices[j],depth+1))return hit;
        return nullptr;
    };
    const auto* node=leaf(leaf,0,0);
    if(!node)return 0;
    std::size_t used=0;
    for(int j=0;j<-node->count && j<10;++j) {
        const auto index=node->indices[j];
        if(index<lamps.car_lights.size() && lamps.car_lights[index].radius>0)
            selected[used++]=lamps.car_lights[index];
    }
    return used;
}

bool wet_road_lamp_ground_height(WetRoadLamp& lamp, float ground_height) {
    // 0x544899..0x5448BC: a hit within 0.05 of the light is marked with
    // the 9999 sentinel, which mode 2 rejects at 0x544952.
    if (std::abs(double(ground_height) - lamp.position[2]) < double(0.05F)) return false;
    lamp.reflected_height = 2*ground_height-lamp.position[2];
    return true;
}
bool load_wet_road_lamps(const std::filesystem::path& root, const TrackContactWorld& world,
                         WetRoadLamps& lamps, std::string& error, std::int16_t track_number) {
    lamps = {};
    std::vector<unsigned char> bytes;
    const auto zones = load_track_zones(root/"Tracks"/("TRACKB" + std::to_string(track_number) + ".lzc"), bytes);
    if (!zones.ok() || !world.valid) { error = "lamp source or collision invalid"; return false; }
    bool empty_sprites=false;
    // 0x540F6A..0x54101D: version 3 header and aligned 80-byte records.
    for (std::size_t top = 0; top+8 <= bytes.size();) {
        const auto size = word(bytes.data()+top+4);
        if (size > bytes.size()-top-8) { error = "lamp chunk outside image"; return false; }
        const auto end = top+8+size;
        const auto tag=word(bytes.data()+top);
        if (tag == 0x80135100U || tag == 0x80135000U) {
            std::uint32_t count = 0; bool header = false;
            for (std::size_t p = top+8; p+8 <= end;) {
                const auto id = word(bytes.data()+p), length = word(bytes.data()+p+4);
                if (length > end-p-8) { error = "lamp child outside root"; return false; }
                const auto stop = p+8+length, first = (p+23)&~std::size_t(15);
                // Vehicle illumination and street sprites are independent lists.
                if (tag == 0x80135000U) {
                    if (id == 0x135001U) {
                        if (first+28 > stop || word(bytes.data()+first+8)!=3) { error="track light header invalid";return false; }
                        count=word(bytes.data()+first+24);header=true;
                    } else if (id == 0x135002U) {
                        if (!header || first+16>stop || !lamps.light_tree.empty()) {error="invalid light tree";return false;}
                        const auto nodes=half(bytes.data()+first+8);
                        // An empty pool may carry one zero-filled placeholder node.
                        const bool empty=!count && !nodes && stop-first==64 &&
                            std::all_of(bytes.begin()+first+16,bytes.begin()+stop,[](unsigned char v){return !v;});
                        if (!empty && first+16+48ULL*nodes!=stop) {error="invalid light tree length";return false;}
                        lamps.light_tree.resize(nodes);
                        for(std::size_t i=0;i<nodes;++i) {
                            const auto* r=bytes.data()+first+16+i*48;
                            auto& node=lamps.light_tree[i];
                            node.count=static_cast<std::int16_t>(half(r+14));
                            if(node.count>10 || node.count<-10) {error="invalid light node count";return false;}
                            for(unsigned k=0;k<3;++k) {
                                node.center[k]=scalar(r+4*k);node.extent[k]=scalar(r+16+4*k);
                                if(!std::isfinite(node.center[k]) || !std::isfinite(node.extent[k]) || node.extent[k]<0) {
                                    error="invalid light node bounds";return false;
                                }
                            }
                            for(int j=0;j<std::abs(node.count);++j) {
                                const auto index=half(r+28+2*j);
                                if(node.count>0 ? (index<=i || index>=nodes ||
                                    half(bytes.data()+first+16+48*index+12)!=i) : index>=count) {
                                    error="invalid light node index";return false;
                                }
                                node.indices[j]=index;
                            }
                        }
                    } else if (id == 0x135003U) {
                        if (!header || first>stop || count*96ULL!=stop-first) { error="track light range invalid";return false; }
                        for (std::size_t i=0;i<count;++i) {
                            const auto* record=bytes.data()+first+96*i;
                            // Retain indices even for disabled or non-point records.
                            auto& light=lamps.car_lights.emplace_back();
                            light.radius=0;
                            if (record[4]!=2 || record[7]!=1) continue;
                            for (unsigned k=0;k<3;++k) {
                                light.rgb[k]=record[12+k];
                                light.position[k]=scalar(record+16+4*k);
                                if (!std::isfinite(light.position[k])) {error="invalid track light position";return false;}
                            }
                            light.radius=scalar(record+28);
                            light.attenuation[0]=scalar(record+48);
                            if (!std::isfinite(light.radius) || !std::isfinite(light.attenuation[0])) {
                                error="invalid track light radius";return false;
                            }
                        }
                    }
                } else if (id == 0x135101U) {
                    if (first+64 > stop || word(bytes.data()+first+8) != 3) { error = "lamp header invalid"; return false; }
                    count = word(bytes.data()+first+48); header = true;
                } else if (id == 0x135102U) {
                    if (!header || count > 4096 || first > stop || count*80ULL != stop-first) { error = "lamp record range invalid"; return false; }
                    empty_sprites=count==0;
                    for (std::size_t i = 0; i < count; ++i) {
                        const auto* record = bytes.data()+first+i*80;
                        // Type 9 is the authored street light, table 0x6F4198.
                        if (!record[12] || record[13] != 9) continue;
                        WetRoadLamp lamp;
                        for (int k = 0; k < 3; ++k) {
                            lamp.position[k] = scalar(record+16+4*k);
                            lamp.direction[k] = scalar(record+32+4*k);
                            if (!std::isfinite(lamp.position[k]) || !std::isfinite(lamp.direction[k])) { error = "nonfinite lamp"; return false; }
                        }
                        TrackContact contact;
                        const auto status = query_track_contact_point(world, lamp.position, 0, 200, contact);
                        // 544923 branches around the height test for the direct flare.
                        // A clear ray or an unindexed sidewalk loses only the mirror.
                        if (status == TrackContactStatus::refused) {
                            error = "street lamp ground query refused";
                            return false;
                        }
                        if (status != TrackContactStatus::hit ||
                            !wet_road_lamp_ground_height(lamp, contact.point[2]))
                            lamp.reflected_height = kNoStreetReflection;
                        lamps.lights.push_back(lamp);
                    }
                }
                p = stop;
            }
        }
        top = end;
    }
    if (!empty_sprites && lamps.lights.empty()) { error = "no enabled street lamps"; return false; }
    std::vector<unsigned char> texture_bytes;
    const auto packs = load_texture_pack_set(root/"Global/GLOBALB.BUN", texture_bytes);
    const std::vector<std::uint32_t> wanted{0x3394FE62U}; // 0x6F3EF0, flare type-9 texture.
    RenderTextureSource source; source.bytes = &texture_bytes; source.wanted = &wanted; source.complete = packs.complete;
    for (const auto& pack : packs.packs) source.packs.push_back(&pack);
    RenderTextureSet decoded;
    if (!decode_render_texture_sources({source}, {}, decoded, error)) return false;
    for (auto& texture : decoded.textures) if (texture.claims_hash(wanted[0]) && texture.usable()) lamps.texture = std::move(texture);
    if (!lamps.texture.usable()) { error = "street lamp flare texture missing"; return false; }
    // Billboard geometry is shared by all lights, never rebuilt or uploaded per frame.
    for (std::size_t i = 0; i < 4; ++i) {
        auto& v = lamps.vertices[i];
        v.px = (i == 1 || i == 2) ? 1.0F : -1.0F;
        v.py = i < 2 ? 1.0F : -1.0F;
        v.u = (i == 1 || i == 2) ? 1.0F : 0.0F; v.v = i < 2 ? 0.0F : 1.0F;
        v.color[0] = 110; v.color[1] = 100; v.color[2] = 75; v.color[3] = 255;
    }
    return true;
}
bool wet_road_lamp_placement(const WetRoadLamp& lamp, const CameraFrame& camera, unsigned width,
                             TrackTransform& out, std::uint8_t& alpha) {
    // 5447C0 mode 2 reflects BOTH the source and the vertical normal.
    // 5443F0 uses the display projection, not the reduced mirror texture.
    alpha=0;
    if (lamp.reflected_height == kNoStreetReflection) return false;
    const Vec3 center{lamp.position[0],lamp.reflected_height,-lamp.position[1]};
    const auto projected=project_point(camera,center);
    if (!width || !(camera.focal_x>0) || projected.w<=camera.near_plane || projected.w>camera.far_plane) return false;
    const double dx=camera.eye.x-center.x,dy=center.z-camera.eye.z,dz=camera.eye.y-center.y;
    const double distance2=dx*dx+dy*dy+dz*dz;
    if (!(distance2>0 && distance2<40000)) return false;
    const double inv=1/std::sqrt(distance2);
    const double facing=std::clamp((dx*lamp.direction[0]+dy*lamp.direction[1]-dz*lamp.direction[2])*inv,0.0,1.0);
    const double fade=std::min(1.0,(40000-distance2)/8000);
    alpha=static_cast<std::uint8_t>((110+40*facing)*fade);
    if (!alpha) return false;
    const double size=(30+70*facing)*std::clamp(projected.w/(width*.5*camera.focal_x),.001,.1);
    // Corner zero is -right + CView down. Stretch raw Z only.
    out={};
    out.linear[0]=float(camera.right.x*size); out.linear[1]=float(-camera.right.z*size);
    out.linear[2]=float(camera.right.y*size*10);
    out.linear[3]=out.linear[4]=out.linear[5]=0;
    out.linear[6]=float(-camera.up.x*size); out.linear[7]=float(camera.up.z*size);
    out.linear[8]=float(-camera.up.y*size*10);
    out.translation[0]=float(lamp.position[0]+4*dx*inv);
    out.translation[1]=float(lamp.position[1]+4*dy*inv);
    out.translation[2]=float(lamp.reflected_height+4*dz*inv);
    const double margin=size*11*std::max(camera.focal_x,camera.focal_y);
    return std::abs(projected.x)<=projected.w+margin && std::abs(projected.y)<=projected.w+margin;
}
bool append_wet_lamp_uploads(const WetRoadLamps& lamps, UploadTable& uploads, std::string& error) {
    UploadResource v; v.name="wet lamp vertices"; v.data=reinterpret_cast<const unsigned char*>(lamps.vertices.data());
    v.bytes=sizeof(lamps.vertices); v.element_bytes=sizeof(TrackVertex); v.elements=4; v.alignment=alignof(TrackVertex); v.source=kNoHandle;
    UploadResource i; i.name="wet lamp indices"; i.kind=UploadResourceKind::index_buffer;
    i.data=reinterpret_cast<const unsigned char*>(lamps.indices.data()); i.bytes=sizeof(lamps.indices);
    i.element_bytes=2; i.elements=6; i.alignment=2; i.source=kNoHandle;
    UploadResource t; t.name="wet lamp texture"; t.kind=UploadResourceKind::texture; t.memory=UploadMemory::image;
    t.data=lamps.texture.rgba.data(); t.bytes=lamps.texture.rgba.size(); t.element_bytes=4;
    t.elements=std::uint64_t(lamps.texture.width)*lamps.texture.height; t.alignment=kTextureStagingAlignment;
    t.texture_hash=lamps.texture.hash; t.source=kNoHandle;
    if (!check_texture_upload_format(TextureUploadFormat::rgba8, lamps.texture.width, lamps.texture.height,t.bytes,t.texture,error)) return false;
    uploads.resources.push_back(v); uploads.resources.push_back(i); uploads.resources.push_back(t);
    auto& total=uploads.totals; total.resources+=3; ++total.vertex_buffers; ++total.index_buffers; ++total.textures;
    total.vertex_bytes+=v.bytes; total.index_bytes+=i.bytes; total.texture_bytes+=t.bytes;
    total.largest_texture_bytes=std::max(total.largest_texture_bytes,t.bytes);
    return true;
}
bool render_wet_road_lamps(const WetRoadLamps& lamps, const RenderOptions& options,
                           const CameraFrame& camera, unsigned display_width,
                           const RenderLimits& limits, Frame& frame, RenderStats& stats, std::string& error) {
    auto unlit=options; unlit.shading=ShadingMode::none; unlit.vertex_color=true; unlit.cull=CullMode::none;
    Rasterizer rasterizer(frame,unlit,limits,stats);
    RasterMaterial material; material.texture=&lamps.texture; material.blend=RenderBlendMode::additive;
    material.depth_write=false; material.ordinary_world=true; material.reflected_world=true;
    for (const auto& lamp : lamps.lights) {
        TrackTransform matrix;
        std::uint8_t alpha;
        if (!wet_road_lamp_placement(lamp,camera,display_width,matrix,alpha)) continue;
        ClipVertex quad[4];
        for (std::size_t v=0; v<4; ++v) {
            const auto& p=lamps.vertices[v];
            const Vec3 world{matrix.translation[0]+p.px*matrix.linear[0]+p.py*matrix.linear[6],
                matrix.translation[2]+p.px*matrix.linear[2]+p.py*matrix.linear[8],
                -(matrix.translation[1]+p.px*matrix.linear[1]+p.py*matrix.linear[7])};
            quad[v]=project_point(camera,world); quad[v].u=p.u; quad[v].v=p.v;
            quad[v].r=p.color[2]; quad[v].g=p.color[1]; quad[v].b=p.color[0]; quad[v].a=alpha;
        }
        for (std::size_t t=0;t<6;t+=3) {
            ClipVertex triangle[3]={quad[lamps.indices[t]],quad[lamps.indices[t+1]],quad[lamps.indices[t+2]]};
            ++stats.triangles_submitted;
            if (!rasterizer.draw_triangle(triangle,material,0,error)) return false;
        }
    }
    return true;
}
}
