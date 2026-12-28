#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <new>
#include <string>
#include <vector>

namespace nfsu {

// Loading the optional DKSH may allocate its path, staging blob and diagnostics.
// Keep these failures local so the already loaded ordinary stages stay usable.
template<class Load>
bool try_load_water_span_shader(Load load) {
    try {
        std::string optional_error;
        return load(optional_error);
    } catch (const std::bad_alloc&) {
        return false;
    }
}

// The SDK can reject either the recording or its final control-list allocation.
// Root submission must run outside optional recording so real world errors propagate.
template<class Record,class Submit>
bool try_submit_water_pass(bool& recording,bool& out_of_memory,Record record,Submit submit) {
    out_of_memory=false;
    recording=true;
    decltype(record()) list{};
    try {
        list=record();
    } catch (const std::bad_alloc&) {}
    recording=false;
    if (!list || out_of_memory) return false;
    submit(list);
    return true;
}

// The measured 512x512 water sheet uses 64x64 stamps with endpoints at texel
// centers. Coordinates in a stamp are bilinear cells between centers [0,63).
class RaceParticleSpans {
public:
    struct Rect { int x, y, right, bottom; };
    struct Group { unsigned first, count, quad; };
    struct Projection {
        double x, y, width, height;
        double u0, v0, u1, v1, error_u, error_v;
    };
    static constexpr unsigned viewport_count=16;

    struct CommandBudget {
        std::size_t available;
        unsigned fixed;
        const std::array<unsigned,viewport_count+1>& groups;
    };
    struct Estimate {std::size_t boxes=0,groups=0,bytes=0;};
    // After a capacity refusal, price visible runs before projecting every
    // edge again. Magnified cells are at least one pixel wide on both axes.
    // For narrower cells, omit this quad from the lower bound.
    template<class Occupied>
    bool may_fit(Rect visible,const Projection* mapping,Occupied occupied,Estimate& sum,const CommandBudget* budget) {
        if(visible.x>=visible.right || visible.y>=visible.bottom)return true;
        std::size_t added=1;
        if(mapping && supported(*mapping)) {
            const auto& p=*mapping;
            const int pad=padding(p,true),cells=grid_extent(pad);
            if(p.width<=cells+1 || p.height<=cells+1)return true;
            const auto& runs=pattern(int(p.u0),int(p.v0),pad,occupied).runs;
            // Search the exact same rounded edges used to emit scissors.
            const auto limit=[&](double origin,double span,int low,int high,int pixel) {
                int a=1,b=cells;
                while(a<b) {
                    const int mid=(a+b)/2;
                    if(edge(mid,cells,origin,span,low,high)>pixel)b=mid;
                    else a=mid+1;
                }
                return a;
            };
            const int l=limit(p.x,p.width,visible.x,visible.right,visible.x);
            const int r=limit(p.x,p.width,visible.x,visible.right,visible.right-1);
            const int t=limit(p.y,p.height,visible.y,visible.bottom,visible.y);
            const int b=limit(p.y,p.height,visible.y,visible.bottom,visible.bottom-1);
            if(l==1 && r==cells && t==1 && b==cells)added=runs.size();
            else added=std::count_if(runs.begin(),runs.end(),[&](const Run& run) {
                return run.right>=l && run.x<r && run.bottom>=t && run.y<b;
            });
        }
        sum.boxes+=added;
        sum.groups+=(added+viewport_count-1)/viewport_count;
        if(budget) {
            sum.bytes+=(added/viewport_count)*budget->groups[viewport_count];
            if(added%viewport_count)sum.bytes+=budget->groups[added%viewport_count];
        }
        return sum.boxes<=max_boxes && sum.groups<=max_groups && (!budget || sum.bytes<=budget->available-budget->fixed);
    }

    void reset(bool allow_quarter=true) {
        allow_quarter_=allow_quarter;
        used_quarter_=false;
        boxes_.clear();
        groups_.clear();
        covered_=saved_=0;
    }

    // occupied() tests a half-open rectangle of texels in the wrapped atlas.
    template<class Occupied>
    bool append(unsigned quad, Rect visible, const Projection* mapping, Occupied occupied) {
        if (visible.x>=visible.right || visible.y>=visible.bottom) return true;
        const int original=area(visible);
        covered_+=original;
        const auto first=static_cast<unsigned>(boxes_.size());
        if (mapping && supported(*mapping)) {
            const auto& p=*mapping;
            // The fine grid encloses the two bilinear taps plus 1/4 texel
            // on each side. Keep the measured strict residual cutoff.
            const int pad=padding(p,allow_quarter_);
            used_quarter_|=pad==0;
            const int cells=grid_extent(pad);
            const auto& stamp=pattern(int(p.u0),int(p.v0),pad,occupied);
            int kept=0;
            for (const auto& run:stamp.runs) {
                Rect box{
                    edge(run.x,cells,p.x,p.width,visible.x,visible.right),
                    edge(run.y,cells,p.y,p.height,visible.y,visible.bottom),
                    edge(run.right,cells,p.x,p.width,visible.x,visible.right),
                    edge(run.bottom,cells,p.y,p.height,visible.y,visible.bottom)};
                if (box.x==box.right || box.y==box.bottom) continue;
                if (boxes_.size()==max_boxes) return false;
                boxes_.push_back(box);
                kept+=area(box);
            }
            saved_+=original-kept;
        } else {
            if (boxes_.size()==max_boxes) return false;
            boxes_.push_back(visible);
        }
        const auto end=static_cast<unsigned>(boxes_.size());
        for (unsigned i=first;i<end;i+=viewport_count) {
            if (groups_.size()==max_groups) return false;
            groups_.push_back({i,std::min(end-i,viewport_count),quad});
        }
        return true;
    }

    bool used_quarter() const {return used_quarter_;}
    std::uint64_t projected_pixels() const {return static_cast<std::uint64_t>(covered_);}
    std::uint64_t kept_pixels() const {return static_cast<std::uint64_t>(covered_-saved_);}
    bool worthwhile(unsigned width,unsigned height) const {
        const double screen=double(width)*height;
        return !groups_.empty() && covered_>=4*screen && saved_>=screen && saved_>=covered_*.1;
    }
    std::size_t command_bytes(unsigned fixed,const std::array<unsigned,viewport_count+1>& group_bytes) const {
        std::size_t bytes=fixed;
        for (const auto& group:groups_) bytes+=group_bytes[group.count];
        return bytes;
    }
    const auto& boxes() const {return boxes_;}
    const auto& groups() const {return groups_;}

private:
    static constexpr int extent=63;
    static constexpr unsigned max_boxes=8192,max_groups=2048;
    struct Run {std::uint8_t x,y,right,bottom;};
    struct Pattern {bool ready=false;std::vector<Run> runs;};
    std::array<Pattern,8*8*3> patterns_{};
    std::vector<Rect> boxes_;
    std::vector<Group> groups_;
    double covered_=0,saved_=0;
    bool allow_quarter_=true,used_quarter_=false;

    static int area(Rect r) {return (r.right-r.x)*(r.bottom-r.y);}
    static bool supported(const Projection& p) {
        return p.u0>=0 && p.u1<=511 && p.v0>=0 && p.v1<=511 &&
               p.u1-p.u0==extent && p.v1-p.v0==extent &&
               std::fmod(p.u0,64.)==0 && std::fmod(p.v0,64.)==0 &&
               p.error_u>0 && p.error_v>0 && std::max(p.error_u,p.error_v)<=2.;
    }
    static int padding(const Projection& p,bool allow_quarter) {
        const double error=std::max(p.error_u,p.error_v);
        return allow_quarter && error<0.24 ? 0 : static_cast<int>(std::ceil(error));
    }
    static int grid_extent(int pad) {return pad==0 ? 4*extent : extent;}
    static int edge(int cell,int cells,double origin,double span,int low,int high) {
        if (!cell) return low;
        if (cell==cells) return high;
        // Adjacent runs use exactly the same pixel-center boundary; scissors
        // stay disjoint even when several boundaries round to the same pixel.
        return std::clamp(int(std::ceil(origin+cell*span/cells-.5)),low,high);
    }
    template<class Occupied>
    const Pattern& pattern(int u,int v,int pad,Occupied occupied) {
        auto& stamp=patterns_[(v/64*8+u/64)*3+pad];
        if (stamp.ready) return stamp;
        stamp.runs.clear();
        const int cells=grid_extent(pad);
        const int row_height=pad==0 ? 4 : 2; // One texel on the fine grid, two otherwise.
        const auto occupied_strip=[&](int x,int y,int end) {
            if (pad!=0) return occupied(u+x-pad,v+y-pad,u+x+pad+2,v+end+pad+1);
            // A quarter-cell can reach into the preceding texel even at zero.
            // Upper limits are exclusive; keep the neighbor tap at the far end.
            return occupied(u+int(std::floor((x-1)/4.0)),v+int(std::floor((y-1)/4.0)),
                            u+(x+1)/4+2,v+end/4+2);
        };
        for (int y=0;y<cells;y+=row_height) {
            const int end=std::min(y+row_height,cells);
            int start=-1;
            for (int x=0;x<=cells;++x) {
                // Cell x uses texels x and x+1. Expand on both sides for
                // the projection residual, including across atlas borders.
                const bool used=x<cells && occupied_strip(x,y,end);
                if (used && start<0) start=x;
                if (used || start<0) continue;
                const auto prior=std::find_if(stamp.runs.rbegin(),stamp.runs.rend(),[&](const Run& r){
                    return r.bottom==y && r.x==start && r.right==x;
                });
                if (prior!=stamp.runs.rend()) prior->bottom=std::uint8_t(end);
                else stamp.runs.push_back({std::uint8_t(start),std::uint8_t(y),std::uint8_t(x),std::uint8_t(end)});
                start=-1;
            }
        }
        stamp.ready=true;
        return stamp;
    }
};
} // namespace nfsu
