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
    static constexpr bool span_target(unsigned width,unsigned height) {
        return (width==1280 && height==720) || (width==1920 && height==1080);
    }
    static constexpr std::uint64_t dense_threshold(unsigned width,unsigned height) {
        // Preserve the measured 1080p cutoff in units of full-screen coverage.
        return 14000000ULL*width*height/(1920ULL*1080);
    }
    struct Tile {unsigned x,y,width,height,first,count;};
    using Indices=std::array<std::uint16_t,6>;

    bool initialize(const UploadResource& texture,const UploadResource& indices,
                    std::size_t vertex_capacity) {
        if(texture.texture.format!=TextureUploadFormat::rgba8 || texture.texture.mip_count!=1 ||
           !texture.data || !texture.texture.width || !texture.texture.height ||
           texture.texture.width>512 || texture.texture.height>576 ||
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
        compact_stamps_={};compact_.clear();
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
        if (ready || !span_target(width,height) || !stamp_sheet() ||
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
    // Keep the compact pass on its original depth grid. Each strip encloses
    // every texel that could contribute to the original filtered quad.
    struct CompactDraw { unsigned quad,count,rect_count;std::array<RaceParticleSpans::Rect,8> rects; };
    bool compact_plan(const DrawFrameUniform& frame,const MeshVertex* vertices,unsigned count,
                      unsigned width,unsigned height,const RaceParticleSpans::CommandBudget& budget) {
        compact_.clear();
        if (!vertices || !count || count>quads_.size() || !stamp_sheet() || budget.fixed>budget.available)return false;
        compact_.reserve(quads_.size());
        const auto full=RaceParticleSpans::Rect{0,0,int(width),int(height)};
        std::size_t bytes=budget.fixed;
        double saved=0;
        for (unsigned q=0;q<count;++q) {
            Quad box{};RaceParticleSpans::Projection p{};
            const bool projected=project(frame,vertices+4*q,width,height,box,&p);
            if(projected && (box.x1<=0 || box.y1<=0 || box.x0>=width || box.y0>=height ||
                box.x1<=box.x0 || box.y1<=box.y0))continue;
            CompactDraw draw{q,1,0,{}};
            const bool trim=projected && box.magnified && p.u1-p.u0==63 && p.v1-p.v0==63 &&
                p.u0>=0 && p.v0>=0 && p.u1<512 && p.v1<512 && std::fmod(p.u0,64.)==0 &&
                std::fmod(p.v0,64.)==0 && std::max(p.error_u,p.error_v)<=2.;
            if(trim) {
                const int u=int(p.u0),v=int(p.v0);
                const unsigned pad=unsigned(std::ceil(std::max(p.error_u,p.error_v)));
                auto& stamp=compact_stamps_[(v/64*8+u/64)*3+pad];
                if(!stamp.ready) {
                    for(int band=0;band<8;++band) {
                        const int top=8*band,bottom=std::min(63,top+8);
                        int left=63,right=0;
                        for(int x=0;x<63;++x) {
                            const int guard=int(pad);
                            Interval xs{static_cast<unsigned short>(u+x-guard+int(halo)),
                                        static_cast<unsigned short>(u+x+guard+2+int(halo))};
                            Interval ys{static_cast<unsigned short>(v+top-guard+int(halo)),
                                        static_cast<unsigned short>(v+bottom+guard+1+int(halo))};
                            if(!empty(xs,ys)){left=std::min(left,x);right=x+1;}
                        }
                        stamp.bands[band]={static_cast<unsigned char>(left),static_cast<unsigned char>(right)};
                    }
                    stamp.ready=true;
                }
                const int l=std::clamp(int(box.x0),0,int(width)),r=std::clamp(int(box.x1),0,int(width));
                const int t=std::clamp(int(box.y0),0,int(height)),b=std::clamp(int(box.y1),0,int(height));
                const auto edge=[](int k,double origin,double size,int low,int high) {
                    if(k==0)return low;
                    if(k==63)return high;
                    return std::clamp(int(std::ceil(origin+k*size/63.-.5)),low,high);
                };
                saved+=double(r-l)*(b-t);
                for(int band=0;band<8;++band) {
                    const auto bounds=stamp.bands[band];
                    if(bounds[0]>=bounds[1])continue;
                    RaceParticleSpans::Rect rect{edge(bounds[0],p.x,p.width,l,r),edge(8*band,p.y,p.height,t,b),
                        edge(bounds[1],p.x,p.width,l,r),edge(std::min(63,8*band+8),p.y,p.height,t,b)};
                    if(rect.right<=rect.x || rect.bottom<=rect.y)continue;
                    saved-=double(rect.right-rect.x)*(rect.bottom-rect.y);
                    if(draw.rect_count) {
                        auto& prev=draw.rects[draw.rect_count-1];
                        if(prev.x==rect.x && prev.right==rect.right && prev.bottom==rect.y){prev.bottom=rect.bottom;continue;}
                    }
                    draw.rects[draw.rect_count++]=rect;
                }
                if(!draw.rect_count)continue;
            } else {
                if(!compact_.empty()) {
                    auto& last=compact_.back();
                    if(last.quad+last.count==q && last.rect_count==1 && last.rects[0].x==0 &&
                       last.rects[0].y==0 && last.rects[0].right==full.right && last.rects[0].bottom==full.bottom){
                        ++last.count;continue;
                    }
                }
                draw.rects[draw.rect_count++]=full;
            }
            bytes+=budget.groups[draw.rect_count];
            if(bytes>budget.available)return false;
            compact_.push_back(draw);
        }
        return !compact_.empty() && saved>=double(width)*height;
    }
    const auto& compact_draws() const {return compact_;}
    const RaceParticleSpans& spans() const {return spans_;}
    const auto& tiles()const noexcept{return tiles_;}
    unsigned tile_count()const noexcept{return tile_count_;}
    const auto& indices()const noexcept{return indices_;}
private:
    // Only stamps within the first 512 rows can index the 8x8 cache.
    // The added debris strip uses the generic path.
    bool stamp_sheet()const {return width_==512 && (height_==512 || height_==576);}
    bool plan_spans(const DrawFrameUniform& frame,const MeshVertex* vertices,unsigned count,
                       unsigned width,unsigned height,const RaceParticleSpans::CommandBudget* budget,unsigned& prefix) {
        spans_.reset();
        if (!span_target(width,height) || !stamp_sheet() ||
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
                const RaceParticleSpans::Rect rect{std::clamp(int(projected.x0),0,int(width)),std::clamp(int(projected.y0),0,int(height)),
                                                   std::clamp(int(projected.x1),0,int(width)),std::clamp(int(projected.y1),0,int(height))};
                const auto* m=projected.magnified?&mapping:nullptr;
                if(estimate) {
                    if(!spans_.may_fit(rect,m,occupied,sum,budget))return Result::capacity;
                } else {
                    prefix=q+1; // append accounts the full clipped rectangle before checking capacity
                    if(!spans_.append(q,rect,m,occupied))return Result::capacity;
                }
            }
            if(estimate)return Result::ready;
            if(!spans_.worthwhile(width,height))return Result::unsupported;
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
            if(!std::isfinite(z) || z<=std::max(.01F,f.projection[2])) {
                // Only an entirely clipped quad has an empty screen rectangle.
                // Leave near-plane intersections to the normal GPU clipper.
                if (!(z<0) || !std::all_of(v,v+4,[&](const MeshVertex& corner) {
                    const double x=(double(corner.px)-f.eye[0])*f.forward[0];
                    const double y=(double(corner.py)-f.eye[1])*f.forward[1];
                    const double zterm=(-double(corner.pz)-f.eye[2])*f.forward[2];
                    // Allow for the shader's float subtraction and dot product.
                    const double guard=16*std::numeric_limits<float>::epsilon()*
                        (1+std::abs(x)+std::abs(y)+std::abs(zterm));
                    return x+y+zterm < -guard;
                })) return false;
                p={};
                return true;
            }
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
    struct CompactStamp {bool ready=false;std::array<std::array<unsigned char,2>,8> bands{};};
    std::array<CompactStamp,8*8*3> compact_stamps_{};
    std::vector<CompactDraw> compact_;
    RaceParticleSpans spans_;
    bool price_quarter_first_=false;
    std::vector<Quad> quads_;
    std::array<Tile,columns*rows> tiles_{};
    std::vector<Indices> indices_;
};
} // namespace nfsu
