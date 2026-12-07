#pragma once
#include "nfsu/draw_commands.h"
#include "nfsu/mesh.h"
#include "nfsu/race_particle_spans.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace nfsu {

// Scissor a heavy, magnified billboard batch without changing its triangles,
// attributes, texture filtering or blending order. A tile may omit a quad
// only when all possible samples are transparent or outside its screen bounds.
class RaceParticleTiles {
public:
    static constexpr unsigned columns=16, rows=12;
    static constexpr unsigned command_bytes=columns*rows*128+256;
    struct Tile {unsigned x,y,width,height,first,count;};
    using Indices=std::array<std::uint16_t,6>;

    bool initialize(const UploadResource& texture,const UploadResource& indices,
                    std::size_t vertex_capacity) {
        if(texture.texture.format!=TextureUploadFormat::rgba8 || texture.texture.mip_count!=1 ||
           !texture.data || !texture.texture.width || !texture.texture.height ||
           texture.texture.width>512 || texture.texture.height>512 ||
           texture.bytes!=4ULL*texture.texture.width*texture.texture.height ||
           !vertex_capacity || vertex_capacity>4096 || vertex_capacity%4 ||
           !indices.data || indices.element_bytes!=2 || indices.bytes<vertex_capacity/4*sizeof(Indices))
            return false;
        for(std::size_t q=0;q<vertex_capacity/4;++q) {
            Indices actual;
            std::memcpy(actual.data(),indices.data+q*sizeof(actual),sizeof(actual));
            for(std::size_t i=0;i<6;++i)
                if(actual[i]!=4*q+corners[i])return false;
        }
        spans_=RaceParticleSpans{};
        price_quarter_first_=false;
        width_=texture.texture.width;height_=texture.texture.height;
        // A periodic halo retains wrap-mode bilinear taps at the outer atlas
        // edges without converting the entire opposite row into a possible hit.
        pitch_=width_+2*halo+1;
        coverage_.assign((height_+2*halo+1)*pitch_,0);
        for(unsigned y=0;y<height_+2*halo;++y) {
            unsigned count=0;
            const auto sy=(y+height_-halo)%height_;
            for(unsigned x=0;x<pitch_-1;++x) {
                const auto sx=(x+width_-halo)%width_;
                count+=texture.data[(sy*width_+sx)*4+3]!=0;
                coverage_[(y+1)*pitch_+x+1]=coverage_[y*pitch_+x+1]+count;
            }
        }
        quads_.resize(vertex_capacity/4);
        indices_.reserve(vertex_capacity*sizeof(MeshVertex)/sizeof(Indices));
        return true;
    }

    bool prepare(const DrawFrameUniform& frame,const MeshVertex* vertices,unsigned count,
                 unsigned width,unsigned height,std::size_t available_bytes) {
        tile_count_=0;indices_.clear();
        if(!width || !height || width>4096 || height>4096 || !vertices || !count ||
           count>quads_.size() || !pitch_)return false;
        double area=0;
        for(unsigned q=0;q<count;++q) {
            Quad& p=quads_[q];
            if(!project(frame,vertices+4*q,width,height,p))return false;
            area+=overlap(p.x0,p.x1,0,int(width))*overlap(p.y0,p.y1,0,int(height));
        }
        const auto screen=double(width)*height;
        if(area<4*screen)return false;
        const auto limit=std::min(available_bytes/sizeof(Indices),indices_.capacity());
        double saved=0;
        for(unsigned y=0;y<rows;++y) {
            const int t=int(y*height/rows),b=int((y+1)*height/rows);
            for(unsigned x=0;x<columns;++x) {
                const int l=int(x*width/columns),r=int((x+1)*width/columns);
                const unsigned first=unsigned(indices_.size())*6;
                for(unsigned q=0;q<count;++q) {
                    const Quad& p=quads_[q];
                    if(p.x1<=l || p.x0>=r || p.y1<=t || p.y0>=b)continue;
                    if(p.magnified && empty(p.u[x],p.v[y])) {
                        saved+=overlap(p.x0,p.x1,l,r)*overlap(p.y0,p.y1,t,b);
                        continue;
                    }
                    if(indices_.size()==limit){tile_count_=0;return false;}
                    const auto base=std::uint16_t(4*q);
                    Indices ix;
                    for(unsigned i=0;i<6;++i)ix[i]=std::uint16_t(base+corners[i]);
                    indices_.push_back(ix);
                }
                const unsigned n=unsigned(indices_.size())*6-first;
                if(n)tiles_[tile_count_++]={unsigned(l),unsigned(t),unsigned(r-l),unsigned(b-t),first,n};
            }
        }
        if(saved<screen || saved<area*.10){tile_count_=0;return false;}
        return true;
    }
    bool prepare_spans(const DrawFrameUniform& frame,const MeshVertex* vertices,unsigned count,
                       unsigned width,unsigned height,const RaceParticleSpans::CommandBudget* budget=nullptr,
                       bool* dense_fallback=nullptr) {
        unsigned prefix=0;
        const bool ready=plan_spans(frame,vertices,count,width,height,budget,prefix);
        if (!dense_fallback) return ready;
        *dense_fallback=false;
        if (ready || width!=1920 || height!=1080 || width_!=512 || height_!=512 ||
            !vertices || !count || count>quads_.size()) return ready;
        // The last append attempt has already measured the visible bounding boxes
        // of this prefix, including the last box when a list filled mid-quad.
        // Estimation passes reset both sum and prefix. Skip non-projectable quads.
        auto pixels=spans_.projected_pixels();
        const auto threshold=14ull*width*height;
        for (unsigned q=prefix;pixels<threshold && q<count;++q) {
            Quad projected{};
            RaceParticleSpans::Projection unused{};
            if (!project(frame,vertices+4*q,width,height,projected,&unused)) continue;
            const auto dx=overlap(projected.x0,projected.x1,0,int(width));
            const auto dy=overlap(projected.y0,projected.y1,0,int(height));
            pixels+=static_cast<std::uint64_t>(dx*dy);
        }
        *dense_fallback=pixels>=threshold;
        return false;
    }
    const RaceParticleSpans& spans() const {return spans_;}
    const auto& tiles()const noexcept{return tiles_;}
    unsigned tile_count()const noexcept{return tile_count_;}
    const auto& indices()const noexcept{return indices_;}
private:
    bool plan_spans(const DrawFrameUniform& frame,const MeshVertex* vertices,unsigned count,
                       unsigned width,unsigned height,const RaceParticleSpans::CommandBudget* budget,unsigned& prefix) {
        spans_.reset();
        if (width!=1920 || height!=1080 || width_!=512 || height_!=512 ||
            !vertices || !count || count>quads_.size() || (budget && budget->fixed>budget->available)) return false;
        const auto occupied=[this](int l,int t,int r,int b) {
            return !empty({static_cast<unsigned short>(l+int(halo)),static_cast<unsigned short>(r+int(halo))},
                          {static_cast<unsigned short>(t+int(halo)),static_cast<unsigned short>(b+int(halo))});
        };
        // A previous capacity refusal makes the next frame eligible for a
        // cheap count. This is only a scheduling hint. Every choice is still
        // made against this frame's projected geometry and command budget.
        enum class Result {ready,capacity,unsupported};
        const auto attempt=[&](bool fine,bool estimate) {
            spans_.reset(fine);
            prefix=0;
            RaceParticleSpans::Estimate sum;
            for (unsigned q=0;q<count;++q) {
                Quad projected{};
                RaceParticleSpans::Projection mapping{};
                if (!project(frame,vertices+4*q,width,height,projected,&mapping))return Result::unsupported;
                const RaceParticleSpans::Rect rect{std::clamp(int(projected.x0),0,1920),std::clamp(int(projected.y0),0,1080),
                                                   std::clamp(int(projected.x1),0,1920),std::clamp(int(projected.y1),0,1080)};
                const auto* m=projected.magnified?&mapping:nullptr;
                if(estimate) {
                    if(!spans_.may_fit(rect,m,occupied,sum,budget))return Result::capacity;
                } else {
                    prefix=q+1; // append accounts the full clipped rectangle before checking capacity
                    if(!spans_.append(q,rect,m,occupied))return Result::capacity;
                }
            }
            if(estimate)return Result::ready;
            if(!spans_.worthwhile())return Result::unsupported;
            if(budget && spans_.command_bytes(budget->fixed,budget->groups)>budget->available)return Result::capacity;
            return Result::ready;
        };
        if(price_quarter_first_) {
            auto price=attempt(true,true);
            if(price==Result::unsupported)return false;
            if(price==Result::capacity)return attempt(false,false)==Result::ready;
        }
        const auto fine=attempt(true,false);
        price_quarter_first_=fine==Result::capacity && spans_.used_quarter();
        if(price_quarter_first_)return attempt(false,false)==Result::ready;
        return fine==Result::ready;
    }
    struct Interval {unsigned short lo,hi;};
    struct Quad {
        float x0,x1,y0,y1;bool magnified;
        std::array<Interval,columns> u;
        std::array<Interval,rows> v;
    };
    static constexpr unsigned halo=4;
    static constexpr unsigned corners[]={0,1,2,0,2,3};
    static double overlap(double lo,double hi,int a,int b) {
        return std::max(0.,std::min(hi,double(b))-std::max(lo,double(a)));
    }
    template<std::size_t N>
    static void intervals(std::array<Interval,N>& out,unsigned pixels,unsigned texels,
                          double screen_min,double slope,double uv_min,double uv_max,double error) {
        for(std::size_t i=0;i<N;++i) {
            const auto sample=[&](std::size_t boundary) {
                return std::clamp(uv_min+(double(boundary*pixels/N)-screen_min)*slope,uv_min,uv_max);
            };
            // Guard the complete linear kernel, hardware interpolation and
            // derivatives of the 2x2 fragment quad at scissor boundaries.
            const double lo=std::floor(sample(i)-error-.5)+halo;
            const double hi=std::floor(sample(i+1)+error+.5)+halo+2;
            if(lo<0||hi>texels+2*halo)out[i]={0,static_cast<unsigned short>(texels+2*halo)};
            else out[i]={static_cast<unsigned short>(lo),static_cast<unsigned short>(hi)};

        }
    }
    bool project(const DrawFrameUniform& f,const MeshVertex* v,unsigned w,unsigned h,Quad& p,
                 RaceParticleSpans::Projection* mapping=nullptr)const {
        std::array<double,4> xs,ys,zs;
        double arithmetic_guard=1;
        for(unsigned i=0;i<4;++i) {
            const double dx=double(v[i].px)-f.eye[0],dy=double(v[i].py)-f.eye[1],dz=-double(v[i].pz)-f.eye[2];
            const auto dot=[&](const float* axis){return dx*axis[0]+dy*axis[1]+dz*axis[2];};
            const double z=dot(f.forward);zs[i]=z;
            if(!std::isfinite(z)||z<=std::max(.01F,f.projection[2]))return false;
            const double nx=dot(f.right)*f.projection[0]/z,ny=dot(f.up)*f.projection[1]/z;
            xs[i]=.5*w*(1+nx);ys[i]=.5*h*(1-ny);
            if(!std::isfinite(nx)||!std::isfinite(ny)||std::abs(nx)>1000||std::abs(ny)>1000)return false;
            const double unit=16*std::numeric_limits<float>::epsilon()*(1+std::abs(dx)+std::abs(dy)+std::abs(dz))/z;
            arithmetic_guard=std::max(arithmetic_guard,1+unit*std::max(w,h)*
                (2+std::abs(nx)+std::abs(ny)+std::abs(f.projection[0])+std::abs(f.projection[1])));
        }
        if(arithmetic_guard>4)return false;
        const auto xb=std::minmax_element(xs.begin(),xs.end()),yb=std::minmax_element(ys.begin(),ys.end());
        p.x0=float(std::floor(*xb.first-arithmetic_guard));p.x1=float(std::ceil(*xb.second+arithmetic_guard));
        p.y0=float(std::floor(*yb.first-arithmetic_guard));p.y1=float(std::ceil(*yb.second+arithmetic_guard));
        p.magnified=false;
        const double sx=xs[2]-xs[0],sy=ys[2]-ys[0];
        const double u0=v[0].u*width_-.5,u1=v[2].u*width_-.5,v0=v[0].v*height_-.5,v1=v[2].v*height_-.5;
        if(!(u0>=0&&u1>u0&&u1<width_&&v0>=0&&v1>v0&&v1<height_)||
           sx<4*(u1-u0)||sy<4*(v1-v0)||sx<32||sy<32)return true;
        double ex=arithmetic_guard,ey=arithmetic_guard;
        for(unsigned i=0;i<4;++i) {
            const bool right=i==1||i==2,bottom=i>=2;
            if(v[i].u!=v[right?2:0].u||v[i].v!=v[bottom?2:0].v)return true;
            ex=std::max(ex,arithmetic_guard+std::abs(xs[i]-xs[right?2:0]));
            ey=std::max(ey,arithmetic_guard+std::abs(ys[i]-ys[bottom?2:0]));
        }
        const auto depth=std::minmax_element(zs.begin(),zs.end());
        // Screen-linear interpolation is within the largest vertex residual.
        // Perspective interpolation adds at most UV span * (maxW/minW - 1).
        const double ratio=*depth.second / *depth.first-1.;
        if(ex>.02*sx||ey>.02*sy||ratio>.002)return true;
        p.magnified=true;
        if (mapping) {
            *mapping={xs[0],ys[0],sx,sy,u0,v0,u1,v1,(u1-u0)*(ex/sx+ratio),(v1-v0)*(ey/sy+ratio)};
            return true;
        }
        intervals(p.u,w,width_,xs[0],(u1-u0)/sx,u0,u1,(u1-u0)*(ex/sx+ratio));
        intervals(p.v,h,height_,ys[0],(v1-v0)/sy,v0,v1,(v1-v0)*(ey/sy+ratio));
        return true;
    }
    bool empty(Interval x,Interval y)const {
        const auto* top=coverage_.data()+y.lo*pitch_;
        const auto* bottom=coverage_.data()+y.hi*pitch_;
        return bottom[x.hi]-bottom[x.lo]==top[x.hi]-top[x.lo];
    }
    unsigned width_=0,height_=0,pitch_=0,tile_count_=0;
    std::vector<std::uint32_t> coverage_;
    RaceParticleSpans spans_;
    bool price_quarter_first_=false;
    std::vector<Quad> quads_;
    std::array<Tile,columns*rows> tiles_{};
    std::vector<Indices> indices_;
};
} // namespace nfsu
