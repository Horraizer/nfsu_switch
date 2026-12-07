// Original car.efx uses one local vdotn for paint and reflection.
// Isolate its captured environment and diffuse products from the documented
// race lighting approximation. No-cube pins predate this fix at808591b.
#include "nfsu/render.h"
#include "nfsu/scene.h"
#include "nfsu/geometry.h"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <stdexcept>

using namespace nfsu;
void need(bool ok,const std::string& e){if(!ok)throw std::runtime_error(e);}
PreparedCarScene patch(float alpha_min,float alpha_range,bool metal,bool diffuse) {
    GeometryReport report;Mesh mesh;mesh.index=0;mesh.name="PAINT_VIEW_PATCH";mesh.valid=true;
    const float yz[4][2]={{.1F,-.35F},{.9F,-.35F},{.9F,.35F},{.1F,.35F}};
    for(const auto& yz:yz){MeshVertex v{};v.px=2;v.py=yz[0];v.pz=yz[1];v.nx=1;
        for(auto& c:v.color)c=255;mesh.vertices.push_back(v);}
    mesh.triangles={{0,1,2},{0,2,3}};mesh.texture_hashes={1};
    MeshMaterial m;m.index_count=6;m.texture_slot=0;m.first_index=0;
    const unsigned six=6;std::memcpy(m.raw+12,&six,4);mesh.materials.push_back(m);report.meshes.push_back(mesh);
    RenderTextureSet textures;RenderTexture tex;tex.hash=1;tex.width=tex.height=1;tex.valid=true;tex.rgba={128,128,128,128};textures.textures.push_back(tex);
    PreparedCarScene scene;std::string e;need(prepare_car_scene(report,textures,{},SceneLimits{},scene,e),e);
    auto& c=scene.draws[0].shading;c.gates[0]=c.gates[1]=c.gates[2]=1;
    c.diffuse_min[3]=alpha_min;c.diffuse_range[3]=alpha_range;c.specular_min[3]=metal?3.7906F:5.72F;
    c.specular_range[3]=metal?.338F:.262F;
    // Isolate the original sampled environment product. Diffuse/specular
    // lighting is zero in both native and race branches, leaving the actual
    // material alpha/view response as the only possible image difference.
    if(diffuse) {
        const float minimum[2][3]={{.662F,.65538F,.67193F},{.374616F,.313632F,.367488F}};
        const float range[2][3]={{.41F,.41662F,.251062F},{.818444F,.896368F,.886072F}};
        for(unsigned k=0;k<3;++k){c.diffuse_min[k]=minimum[metal][k];c.diffuse_range[k]=range[metal][k];}
    } else {c.environment_min[0]=.2F;c.environment_min[1]=.3F;c.environment_min[2]=.4F;}
    return scene;
}
unsigned long long hash(const Frame& f){unsigned long long h=1469598103934665603ULL;for(auto b:f.rgba()){h^=b;h*=1099511628211ULL;}return h;}
int main(){try {
    Frame cube[6];std::string e;const unsigned char color[]={64,128,192,255};
    for(auto& face:cube)need(face.reset(1,1,color,{},e),e);
    unsigned cases=0,max_delta=0;
    FrontendLighting zero{};
    for(bool metal:{false,true})for(float yaw:{25.F,55.F})for(bool diffuse:{false,true}) {
        const auto scene=patch(metal?1.F:.993F,metal?.115F:-.828F,metal,diffuse);
        RenderOptions o;o.width=96;o.height=72;o.shading=ShadingMode::none;o.car_shading=true;
        o.camera.target={2,.5,0};o.camera.yaw_deg=yaw;o.camera.pitch_deg=15;o.camera.distance=7;
        o.car_cube=cube;o.background[0]=o.background[1]=o.background[2]=0;
        Frame actual,native,off;RenderStats stats;
        need(render_scene(scene,o,{},actual,stats,e),e);need(stats.fragments_written>20,"visible paint patch required");
        for(unsigned k=0;k<3;++k)zero.harmonic[0][k]=diffuse?float(.42+.58*std::max(0.0,kLightX/std::sqrt(kLightX*kLightX+kLightY*kLightY+kLightZ*kLightZ))):0.F;
        auto reference=o;reference.car_cube=nullptr;reference.frontend_cube=cube;reference.frontend_lighting=&zero;
        need(render_scene(scene,reference,{},native,stats,e),e);
        unsigned delta=0;for(std::size_t k=0;k<actual.rgba().size();++k)delta=std::max(delta,unsigned(std::abs(int(actual.rgba()[k])-int(native.rgba()[k]))));
        max_delta=std::max(max_delta,delta);
        auto disabled=o;disabled.car_cube=nullptr;need(render_scene(scene,disabled,{},off,stats,e),e);
        static constexpr unsigned long long legacy[]={
            1892133417464255584ULL,10439678894443103868ULL,
            13663223079275351552ULL,10166583993563741591ULL,
            12099377414039414497ULL,3816369305270391584ULL,
            17002128797728065089ULL,16353704282413488800ULL};
        need(hash(off)==legacy[cases],"reflection-off legacy output changed");
        std::printf("paint metal=%u yaw=%.0f diffuse=%u native_delta=%u no_cube_hash=%llu\n",metal,yaw,diffuse,delta,hash(off));
        ++cases;
    }
    std::printf("captured-paint cases=%u max_native_delta=%u\n",cases,max_delta);
    need(max_delta<=1,"captured paint material must use the native local view already used by the cube");
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
