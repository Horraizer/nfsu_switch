#include "nfsu/race_skid.h"
#include "nfsu/texture_decode.h"
#include "nfsu/texture.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace nfsu {
namespace {
double dot(VehicleVec3 a,VehicleVec3 b){return (a.x*b.x+a.y*b.y)+a.z*b.z;}
VehicleVec3 sub(VehicleVec3 a,VehicleVec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
double norm(VehicleVec3 v){return std::sqrt(dot(v,v));}
}
bool original_wheel_skid(const WheelSkidInput& in,WheelSkidSample& out) noexcept {
    out={};
    if(!in.contact||in.inhibited||in.surface>=29||!std::isfinite(in.width)||in.width<=0||
       !std::isfinite(in.friction_usage)||!std::isfinite(in.load_kn)||
       !(in.sliding||double(in.friction_usage)*in.load_kn>8.0))return false;
    for(double x:{in.velocity.x,in.velocity.y,in.side.x,in.side.y,in.side.z,
                  in.point.x,in.point.y,in.point.z,in.normal.x,in.normal.y,in.normal.z})
        if(!std::isfinite(x))return false;
    const float x=float(in.velocity.x),y=float(in.velocity.y);
    const double speed=std::sqrt(double(x)*x+double(y)*y);if(!(speed>1))return false;
    const float px=float(-y/speed),py=float(x/speed);
    const float facing=float(std::abs(double(float(in.side.y))*py+double(float(in.side.x))*px));
    float width=in.width*((in.surface==8||in.surface==9||in.surface==15)?1.399999976158142F:1.F);
    width=float(double(width)*std::max(double(facing),.5)*.5);
    out.cross_section={float(double(px)*width),float(double(py)*width),0};
    if(!(std::abs(in.normal.z)>.1))return false;
    out.cross_section.z=-(in.normal.x*out.cross_section.x+in.normal.y*out.cross_section.y)/in.normal.z;
    out.point=in.point;
    out.opacity=in.surface==13?0.F:std::max(.30000001192092896F,
        in.sliding?facing:float(double(facing)*.3333333432674408F));
    if(in.surface==0||in.surface==14||in.surface>=20)return false;
    out.texture=(in.surface==8||in.surface==9)?1:in.surface==15?2:0;
    return out.opacity>0;
}
bool RaceSkidMarks::set_wheel_widths(const std::filesystem::path& root,const CarAssets& car,std::string& error) {
    std::ifstream f(root/"Global/GLOBALB.BUN",std::ios::binary);
    for(unsigned i=0;i<4;++i) {
        unsigned char b[4]{};f.seekg(static_cast<std::streamoff>(car.record_offset+kVehicleWheelOffset+i*kVehicleWheelStride+0x14));
        if(!f.read(reinterpret_cast<char*>(b),4)){error="skid wheel width unavailable";return false;}
        const std::uint32_t bits=b[0]|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24);
        std::memcpy(&widths_[i],&bits,4);
        if(!std::isfinite(widths_[i])||widths_[i]<=0||widths_[i]>2){error="invalid skid wheel width";return false;}
    }
    return true;
}
bool RaceSkidMarks::load(const std::filesystem::path& root,const CarAssets& car,std::string& error) {
    reset();textures_={};
    if(!set_wheel_widths(root,car,error))return false;
    const char* names[]={"SKID_ROAD","SKID_DIRT","SKID_GRASS"};
    std::vector<std::uint32_t> wanted;for(auto name:names)wanted.push_back(bin_hash(name));std::sort(wanted.begin(),wanted.end());
    for(const auto* file:{"Global/INGAMEB.BUN","Global/GLOBALB.BUN"}) {
        std::vector<unsigned char> bytes;const auto packs=load_texture_pack_set(root/file,bytes);
        RenderTextureSource source;source.bytes=&bytes;source.complete=packs.complete;source.wanted=&wanted;
        for(const auto& pack:packs.packs)source.packs.push_back(&pack);
        RenderTextureSet decoded;RenderTextureLimits limits;limits.retain_mips=true;
        if(!decode_render_texture_sources({source},limits,decoded,error))return false;
        for(unsigned i=0;i<3;++i)if(!textures_[i].usable())
            for(auto& texture:decoded.textures)if(texture.claims_hash(bin_hash(names[i]))&&texture.usable())textures_[i]=std::move(texture);
    }
    for(const auto& t:textures_)if(!t.usable()){error="original skid texture unavailable";return false;}
    for(std::size_t i=0;i<indices_.size()/6;++i){const unsigned short b=static_cast<unsigned short>(i*4);
        const unsigned short six[]={b,static_cast<unsigned short>(b+1),static_cast<unsigned short>(b+2),b,static_cast<unsigned short>(b+2),static_cast<unsigned short>(b+3)};
        std::copy_n(six,6,indices_.begin()+i*6);}
    error.clear();return true;
}
RaceSkidMarks::RaceSkidMarks(bool drift)
    :sets_(drift?kDriftSets:kRoadSets),vertices_((sets_.size()*(kPoints-1)+1)*4),
     indices_(vertices_.size()/4*6) {}
void RaceSkidMarks::reset() noexcept {
    links_={};visible_={};allocated_=count_=streamed_=0;access_=tick_=0;have_tick_=false;dirty_=true;
}
void RaceSkidMarks::observe(unsigned wheel,const WheelSkidSample* sample) noexcept {
    if(wheel>=links_.size())return;
    auto& link=links_[wheel];
    if(!sample||sample->texture>=textures_.size()){link={};return;}
    if(!link.active||link.last.texture!=sample->texture||norm(sub(sample->point,link.last.point))>4) {
        link={};link.active=true;link.last=*sample;return;
    }
    const auto delta=sub(sample->point,link.last.point);const double length=norm(delta);
    if(length<.002)return;
    const VehicleVec3 direction{delta.x/length,delta.y/length,delta.z/length};
    if(link.has_slot) {
        auto& old=sets_[link.slot];
        const double angle=1-dot(link.direction,direction),distance=link.distance+length;
        // 5894E0 compares to the last unmerged direction and sums step lengths.
        if(angle>.2){link={};return;}
        if(distance<=3 && (distance<.25||angle<.002)) {
            old.points[old.size-1]=*sample;old.used=++access_;
            link.last=*sample;link.distance=distance;dirty_=true;return;
        }
        if(old.size==kPoints)link.has_slot=false;
    }
    if(!link.has_slot) {
        // 589930 recycles the least recently used set. 589A30 carries
        // the previous endpoint into the new set so there is no seam.
        if(allocated_<sets_.size())link.slot=allocated_++;
        else {
            const auto oldest=std::min_element(sets_.begin(),sets_.end(),
                [](const Set& a,const Set& b){
                    return a.used!=b.used?a.used<b.used:a.created<b.created;
                });
            link.slot=std::size_t(oldest-sets_.begin());
            for(auto& other:links_)if(other.has_slot&&other.slot==link.slot)other.has_slot=false;
            count_-=oldest->size-1;
        }
        auto& fresh=sets_[link.slot];fresh.created=access_+1;fresh.size=1;fresh.points[0]=link.last;link.has_slot=true;
    }
    auto& set=sets_[link.slot];set.points[set.size++]=*sample;set.used=++access_;
    ++count_;dirty_=true;link.last=*sample;link.direction=direction;link.distance=length;
}
void RaceSkidMarks::advance(const RaceSession& session) noexcept {
    const auto tick=session.timing().step;
    if(have_tick_&&tick==tick_)return;
    if(have_tick_&&tick<tick_)reset();
    for(const auto& step:session.physics_telemetry()) {
        if(step.reset!=VehicleTrackReset::none) {
            for(unsigned w=0;w<4;++w)observe(w,nullptr);
            continue;
        }
        for(unsigned w=0;w<4;++w) {
            const auto& wheel=step.model.wheels[w];WheelSkidInput in;
            in.point=wheel.ground_point;in.normal=wheel.ground_normal;
            in.velocity=wheel.skid_velocity;in.side=wheel.skid_side;
            in.width=widths_[w];in.friction_usage=wheel.skid_friction_usage;in.load_kn=wheel.skid_load_kn;
            in.surface=wheel.surface;in.contact=wheel.contact;in.sliding=wheel.sliding;
            WheelSkidSample sample;observe(w,original_wheel_skid(in,sample)?&sample:nullptr);
        }
    }
    tick_=tick;have_tick_=true;rebuild();
}
void RaceSkidMarks::rebuild() noexcept {
    if(!dirty_)return;
    dirty_=false;
    visible_={};
    std::size_t offset=0;
    for(unsigned t=0;t<3;++t)for(std::size_t i=0;i<allocated_;++i) {
        auto& set=sets_[i];if(set.points[0].texture!=t)continue;
        Vec3 lo{},hi{};
        visible_[t]+=set.size-1;
        for(unsigned j=1;j<set.size;++j)for(unsigned c=0;c<4;++c) {
            auto& v=vertices_[offset++];v={};
            const auto& p=set.points[c<2?j-1:j];const double sign=(c==0||c==3)?-1:1;
            v.px=float(p.point.x+sign*p.cross_section.x);v.pz=float(p.point.y+sign*p.cross_section.y);
            v.py=float(p.point.z+sign*p.cross_section.z+.05);
            if(j==1&&!c)lo=hi={v.px,v.py,v.pz};
            else {
                lo.x=std::min(lo.x,double(v.px));hi.x=std::max(hi.x,double(v.px));
                lo.y=std::min(lo.y,double(v.py));hi.y=std::max(hi.y,double(v.py));
                lo.z=std::min(lo.z,double(v.pz));hi.z=std::max(hi.z,double(v.pz));
            }
            v.u=(c==0||c==3)?0:1;v.v=c<2?0:1;
            //40BE70 default RGB128;589810 halves opacity before world.efx RGBA*2.
            v.color[0]=v.color[1]=v.color[2]=128;
            v.color[3]=static_cast<unsigned char>(std::clamp(int(p.opacity*255.F),0,255)>>1);
        }
        set.center={(lo.x+hi.x)*.5,(lo.y+hi.y)*.5,(lo.z+hi.z)*.5};
        set.extent={(hi.x-lo.x)*.5,(hi.y-lo.y)*.5,(hi.z-lo.z)*.5};
    }
    std::fill_n(vertices_.begin()+offset,4,MeshVertex{});streamed_=offset+4;
}
bool RaceSkidMarks::append(RecordedCommands& commands,std::string& error,bool second_player) {
    rebuild();
    auto& table=commands.owning_uploads();const auto first=table.resources.size();
    const std::string prefix=second_player?"second/skid/":"skid/";
    UploadResource v;v.kind=UploadResourceKind::vertex_buffer;v.name=prefix+"vertices";
    v.data=reinterpret_cast<const unsigned char*>(vertices_.data());v.streamed_vertices=true;
    v.streamed_elements=&streamed_;v.bytes=vertices_.size()*sizeof(MeshVertex);
    v.element_bytes=sizeof(MeshVertex);v.elements=vertices_.size();v.alignment=kCarVertexAlignment;
    table.resources.push_back(v);
    UploadResource index;index.kind=UploadResourceKind::index_buffer;index.name=prefix+"indices";
    index.data=reinterpret_cast<const unsigned char*>(indices_.data());index.bytes=indices_.size()*sizeof(indices_[0]);
    index.element_bytes=2;index.elements=indices_.size();index.alignment=kIndexAlignment;
    table.resources.push_back(index);
    auto& totals=table.totals;totals.resources+=2;++totals.vertex_buffers;++totals.index_buffers;
    totals.vertex_bytes+=v.bytes;totals.index_bytes+=index.bytes;
    const auto start=commands.owning_draws().size();
    for(unsigned t=0;t<3;++t) {
        const auto& texture=textures_[t];UploadResource image;image.kind=UploadResourceKind::texture;image.memory=UploadMemory::image;
        image.name=prefix+"texture/"+std::to_string(t);image.data=texture.rgba.data();image.bytes=texture.rgba.size();image.alignment=kTextureStagingAlignment;
        image.element_bytes=4;image.elements=image.bytes/4;image.texture_hash=texture.hash;
        if(!check_texture_upload_format(TextureUploadFormat::rgba8,texture.width,texture.height,image.bytes,image.texture,error,texture.mip_count))return false;
        table.resources.push_back(image);
        ++totals.resources;++totals.textures;totals.texture_bytes+=image.bytes;
        totals.largest_texture_bytes=std::max(totals.largest_texture_bytes,image.bytes);
        RecordedDraw d;d.name=prefix+"material/"+std::to_string(t);d.group=(second_player?0x189000:0x187000)+t;
        d.vertex_resource=first;d.index_resource=first+1;d.texture_resource=first+2+t;
        d.vertex_count=static_cast<std::uint32_t>(vertices_.size());
        for(const auto& p:shader_manifest::kPrograms)if(std::strcmp(p.name,"car_textured")==0)d.program=&p;
        if(!d.program){error="skid program absent";return false;}
        bool found=false;for(std::size_t i=0;i<d.program->variant_count;++i)
            if(std::strcmp(d.program->variants[i].name,"source_over")==0){d.pipeline=d.program->variants[i];found=true;}
        if(!found){error="skid blend absent";return false;}
        d.pipeline.cull=shader_manifest::Cull::none;d.pipeline.depth_write=false;
        d.material.fallback[3]=9;d.material.alpha[0]=0;
        commands.owning_draws().push_back(d);
    }
    place(commands,start);
    return true;
}
void RaceSkidMarks::place(RecordedCommands& commands,std::size_t first,const CameraFrame* view) {
    rebuild();
    if(view) {
        // 589DA0 promotes visible sets. Test in render coordinates, including
        // either camera in split screen. Never rewrite shared geometry per view.
        // Give every set seen in this view one timestamp. At equal age
        // recycle by creation order, independent of reused storage slots.
        const auto seen=++access_;
        const auto& f=view->forward;
        const auto side=[&](const Vec3& a,double k){
            return Vec3{f.x+k*a.x,f.y+k*a.y,f.z+k*a.z};
        };
        const Vec3 planes[]={side(view->right,view->focal_x),side(view->right,-view->focal_x),
            side(view->up,view->focal_y),side(view->up,-view->focal_y)};
        for(std::size_t i=0;i<allocated_;++i) {
            auto& set=sets_[i];const auto& e=set.extent;
            const double x=set.center.x-view->eye.x,y=set.center.y-view->eye.y,z=set.center.z-view->eye.z;
            const auto project=[&](const Vec3& a){return x*a.x+y*a.y+z*a.z;};
            const auto radius=[&](const Vec3& a){return e.x*std::abs(a.x)+e.y*std::abs(a.y)+e.z*std::abs(a.z);};
            if(project(f)+radius(f)<view->near_plane||project(f)-radius(f)>view->far_plane)continue;
            bool visible=true;
            for(const auto& plane:planes)if(project(plane)+radius(plane)<0){visible=false;break;}
            if(visible)set.used=seen;
        }
    }
    std::size_t offset=0;
    for(unsigned t=0;t<3;++t) {
        auto& draw=commands.owning_draws().at(first+t);
        draw.first_index=static_cast<std::uint32_t>((visible_[t]?offset:count_)*6);
        draw.index_count=static_cast<std::uint32_t>((visible_[t]?visible_[t]:1)*6);
        draw.material.alpha[0]=visible_[t]?1.F:0.F;offset+=visible_[t];
    }
}
std::size_t RaceSkidMarks::resident_bytes() const noexcept {
    std::size_t n=sizeof(*this)+sets_.capacity()*sizeof(Set)+vertices_.capacity()*sizeof(MeshVertex)+
        indices_.capacity()*sizeof(indices_[0]);
    for(const auto& t:textures_)n+=t.rgba.capacity();
    return n;
}
}
