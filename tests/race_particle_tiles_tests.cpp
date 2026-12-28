#include "nfsu/race_particle_tiles.h"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace nfsu;
void check(bool ok,const char* reason) {if(!ok)throw std::runtime_error(reason);}
void check_water_list_failure() {
    for (unsigned slot=0;slot<2;++slot) for (unsigned mode=0;mode<4;++mode) {
        bool recording=false,oom=true;
        std::vector<unsigned> main{9};
        const auto record=[&]() -> unsigned {
            check(recording && !oom,"water recording failure state leaked");
            if (mode==1) return 0;
            if (mode==2) oom=true;
            if (mode==3) throw std::bad_alloc{};
            return slot+1;
        };
        const auto submit=[&](unsigned list) {
            check(!recording,"main command errors treated as optional");
            main.push_back(list);
        };
        if (!try_submit_water_pass(recording,oom,record,submit)) main.push_back(7);
        check(!recording && main==std::vector<unsigned>{9,mode?7u:slot+1},
              "failed auxiliary list changed the root or skipped the native draw");
    }
}
void check_optional_shader_load() {
    unsigned attempts=0;
    bool spans=try_load_water_span_shader([&](std::string&) -> bool {
        ++attempts;
        throw std::bad_alloc{};
    });
    check(attempts==1 && !spans,"optional shader staging failure escaped or enabled spans");
    check(!try_load_water_span_shader([](std::string& error) {
        error="missing shader";
        return false;
    }),"missing optional shader enabled spans");
    check(try_load_water_span_shader([](std::string&) { return true; }),"valid span shader disabled");
}
constexpr unsigned dim=64,width=481,height=321,quads=12;
struct Fixture {
    std::array<unsigned char,dim*dim*4> image{};
    std::array<std::uint16_t,6*quads> index{};
    std::array<MeshVertex,4*quads> vertices{};
    UploadResource atlas,indices;
    DrawFrameUniform frame;
    Fixture() {
        atlas.data=image.data();atlas.bytes=image.size();
        atlas.texture.width=atlas.texture.height=dim;
        indices.data=reinterpret_cast<const unsigned char*>(index.data());
        indices.bytes=sizeof(index);indices.element_bytes=2;
        frame.right[0]=frame.up[1]=1;frame.forward[2]=-1;
        frame.projection[0]=frame.projection[1]=1;frame.projection[2]=.1F;
        // Adjacent transparent texels, a periodic atlas edge and isolated
        // nonzero texels near a tile boundary exercise the linear footprint.
        for(unsigned at:{0U,dim-1,31*dim+32,dim*(dim-1)+27})image[at*4+3]=255;
        for(unsigned q=0;q<quads;++q) {
            constexpr unsigned order[]={0,1,2,0,2,3};
            for(unsigned i=0;i<6;++i)index[6*q+i]=std::uint16_t(4*q+order[i]);
            for(unsigned i=0;i<4;++i) {
                auto& v=vertices[4*q+i];const bool right=i==1||i==2,bottom=i>=2;
                v.px=(right?2.F:-2.F)+float(q)*.01F;v.py=bottom?-2.F:2.F;v.pz=2;
                v.u=(right?63.5F:.5F)/dim;v.v=(bottom?63.5F:.5F)/dim;
            }
        }
    }
};
void check_quarter_span_boundary() {
    using Plan=RaceParticleSpans;
    constexpr int pixels=504; // eight pixels per texel
    Plan plan;
    // Include interior, opposite atlas corner and wrapped horizontal/vertical taps.
    const std::array<std::array<int,2>,4> texels{{{16,20},{511,511},{511,11},{12,511}}};
    const auto occupied=[&](int l,int t,int r,int b) {
        for (auto texel:texels) for (int y:{texel[1],texel[1]-512}) for (int x:{texel[0],texel[0]-512})
            if (x>=l && x<r && y>=t && y<b) return true;
        return false;
    };
    const double below=std::nextafter(.24,0.),above=std::nextafter(.24,1.);
    const auto verify=[&](double eu,double ev,int first,int last) {
        plan.reset();
        Plan::Projection mapping{0,0,pixels,pixels,0,0,63,63,eu,ev};
        check(plan.append(0,{0,0,pixels,pixels},&mapping,occupied),"boundary plan refused");
        std::vector<unsigned char> mask(pixels*pixels);
        for (auto box:plan.boxes()) for(int y=box.y;y<box.bottom;++y) for(int x=box.x;x<box.right;++x)
            check(++mask.at(y*pixels+x)==1,"quarter span overlap");
        check(plan.kept_pixels()==std::count(mask.begin(),mask.end(),1),
              "estimated water workload differs from submitted rectangles");
        for(int x=0;x<pixels;++x)
            check(bool(mask[160*pixels+x])==(x>=first && x<last),"wrong guard at residual boundary");
        for(int y=0;y<pixels;++y) for(int x=0;x<pixels;++x) for(double sy:{-ev,ev}) for(double sx:{-eu,eu}) {
            const int u=int(std::floor((x+.5)/8+sx)), v=int(std::floor((y+.5)/8+sy));
            if(occupied(u,v,u+2,v+2)) check(mask[y*pixels+x],"quarter span omitted bilinear tap");
        }
    };
    verify(below,below,118,138);
    verify(.24,below,112,144);
    verify(below,above,112,144);
    verify(.5,1.,112,144);
    verify(std::nextafter(1.,2.),.5,104,152);
    verify(below,below,118,138); // Reuse the quarter pattern after both whole-texel entries.
}


void check_span_retry(unsigned w,unsigned h,unsigned rows=512) {
    constexpr unsigned capacity=900;
    Fixture f;
    std::vector<unsigned char> atlas(512*rows*4);
    for (int y=8;y<=48;y+=4) for (int x=8;x<=48;x+=4)
        atlas[4*(512*y+x)+3]=255;
    f.atlas.data=atlas.data();f.atlas.bytes=atlas.size();
    f.atlas.texture.width=512;f.atlas.texture.height=rows;
    std::vector<MeshVertex> vertices(4*capacity);
    std::vector<std::uint16_t> indices(6*capacity);
    for (unsigned q=0;q<capacity;++q) {
        for (unsigned k=0;k<4;++k) {
            auto& v=vertices[4*q+k];
            v=f.vertices[k];
            v.u=(k==1||k==2?63.5F:.5F)/512;
            v.v=(k>=2?63.5F:.5F)/rows;
        }
        for(unsigned k=0;k<6;++k) indices[6*q+k]=std::uint16_t(q*4+f.index[k]);
    }
    f.indices.data=reinterpret_cast<const unsigned char*>(indices.data());
    f.indices.bytes=indices.size()*sizeof(indices[0]);
    RaceParticleTiles tiles;
    check(tiles.initialize(f.atlas,f.indices,vertices.size()),"retry fixture refused");
    std::array<unsigned,17> group_bytes{};
    for(unsigned k=1;k<=16;++k)group_bytes[k]=28+12*k;
    RaceParticleSpans::CommandBudget budget{1024*1024,1216,group_bytes};
    const auto prepare=[&](unsigned quads) {
        return tiles.prepare_spans(f.frame,vertices.data(),quads,w,h,&budget);
    };
    check(prepare(8) && tiles.spans().used_quarter(),"quarter control did not fit");
    const auto fine_bytes=tiles.spans().command_bytes(budget.fixed,group_bytes);
    budget.available=fine_bytes;
    check(prepare(8) && tiles.spans().used_quarter(),"exact quarter byte limit refused");
    --budget.available;
    check(prepare(8) && !tiles.spans().used_quarter(),"command pressure lost the whole-texel fallback");
    const auto coarse_bytes=tiles.spans().command_bytes(budget.fixed,group_bytes);
    budget.available=coarse_bytes;
    check(prepare(8) && !tiles.spans().used_quarter(),"exact whole-texel byte limit refused");
    --budget.available;
    check(!prepare(8),"oversize whole-texel commands accepted");
    budget.available=1024*1024;
    check(prepare(capacity) && !tiles.spans().used_quarter(),"rectangle pressure lost the whole-texel fallback");
    check(prepare(capacity) && !tiles.spans().used_quarter(),"capacity estimate rejected the fitting whole grid");
    check(prepare(8) && tiles.spans().used_quarter(),"previous refusal disabled a fitting frame");
    // A zero command budget leaves all quads for the footprint predicate.
    // Fourteen full-screen projections qualify exactly. Invalid or absent
    // geometry cannot contribute coverage inherited from a preceding call.
    budget.available=0;
    bool dense=false;
    check(!tiles.prepare_spans(f.frame,vertices.data(),13,w,h,&budget,&dense) && !dense,
          "light refused batch selected compact water");
    check(!tiles.prepare_spans(f.frame,vertices.data(),14,w,h,&budget,&dense) && dense,
          "fourteen-screen refused batch missed compact water");
    vertices[4].pz=0;
    check(!tiles.prepare_spans(f.frame,vertices.data(),14,w,h,&budget,&dense) && !dense,
          "invalid projection leaked a preceding heavy decision");
    check(!tiles.prepare_spans(f.frame,vertices.data(),15,w,h,&budget,&dense) && dense,
          "invalid projection discarded later valid footprints");
    check(!tiles.prepare_spans(f.frame,nullptr,15,w,h,&budget,&dense) && !dense,
          "empty input inherited a previous footprint");
    budget.available=1024*1024;
    check(!tiles.prepare_spans(f.frame,vertices.data(),15,w,h,&budget,&dense) && dense,
          "partial span prefix lost the dense suffix");
    vertices[4].pz=2;
    check(tiles.prepare_spans(f.frame,vertices.data(),8,w,h,&budget,&dense) && !dense,
          "ready span plan inherited a dense refusal");
}




void check_spans(unsigned w,unsigned h) {
    constexpr unsigned size=512,n=8;
    Fixture f;
    std::vector<unsigned char> atlas(size*size*4);
    // Include disconnected islands inside the stamp and a texel on the
    // opposite side of the periodic atlas. Both enter the guarded mask.
    for (unsigned y=448;y<size;y+=9)
        for (unsigned x=448;x<size;x+=9) atlas[4*(y*size+x)+3]=255;
    atlas[4*(size*500)+3]=255;
    f.atlas.data=atlas.data();f.atlas.bytes=atlas.size();
    f.atlas.texture.width=f.atlas.texture.height=size;
    for (unsigned q=0;q<n;++q) for (unsigned k=0;k<4;++k) {
        auto& v=f.vertices[4*q+k];
        const bool right=k==1||k==2;
        // One stamp with a reversed U axis must retain its entire rectangle.
        v.u=((right!=(q==0))?511.5F:448.5F)/size;
        v.v=(k>=2?511.5F:448.5F)/size;
    }
    RaceParticleTiles plan;
    check(plan.initialize(f.atlas,f.indices,f.vertices.size()),"span atlas refused");
    check(plan.prepare_spans(f.frame,f.vertices.data(),n,w,h),"two-cell span plan missing");
    const auto& spans=plan.spans();
    std::array<unsigned,RaceParticleSpans::viewport_count+1> command_sizes{};
    for (unsigned k=1;k<command_sizes.size();++k) command_sizes[k]=12*k+28;
    unsigned last_quad=0,first=0,full_groups=0;
    for (const auto& g:spans.groups()) {
        check(g.quad<n && g.quad>=last_quad && g.first==first,"span order or instance offset");
        check(g.count && g.count<=16,"instance without viewport");
        full_groups+=g.count==16;first+=g.count;last_quad=g.quad;
    }
    check(first==spans.boxes().size() && full_groups,"unexercised 16-viewport boundary");
    check(spans.command_bytes(256,command_sizes)==256+12*first+28*spans.groups().size(),
          "wrong fenced command requirement");
    unsigned contributions=0;
    std::vector<unsigned char> visits(w*h);
    for (unsigned q=0;q<n;++q) {
        std::fill(visits.begin(),visits.end(),0);
        for (const auto& g:spans.groups()) if (g.quad==q)
            for (unsigned i=g.first;i<g.first+g.count;++i) {
                const auto& box=spans.boxes().at(i);
                check(box.x>=0 && box.y>=0 && box.right<=int(w) && box.bottom<=int(h),"span outside target");
                for (int y=box.y;y<box.bottom;++y) for (int x=box.x;x<box.right;++x)
                    check(++visits[y*w+x]==1,"one sprite double-blended a sample");
            }
        const double left=(1+double(f.vertices[4*q].px)/2)*w*.5;
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            const double frac=(x+.5-left)/w;
            if (frac<0 || frac>=1) continue;
            if (!q) {check(visits[y*w+x],"unsupported UV was trimmed");continue;}
            const unsigned u=448+unsigned(63*frac),v=448+unsigned(63*(y+.5)/h);
            bool visible=false;
            for (unsigned j=0;j<2;++j) for (unsigned i=0;i<2;++i)
                visible|=atlas[4*(((v+j)%size)*size+(u+i)%size)+3]!=0;
            if (visible) {++contributions;check(visits[y*w+x],"span lost a bilinear water sample");}
        }
    }
    check(contributions>1000,"empty span reference");
    check(!plan.prepare_spans(f.frame,f.vertices.data(),n,960,540),"540p used spans");
    check(!plan.prepare_spans(f.frame,f.vertices.data(),n,1920,720),"mismatched resolution used spans");
    check(!plan.prepare_spans(f.frame,f.vertices.data(),1,w,h),"small stream used spans");
    // An invisible quad may precede or follow the visible spray in the one draw.
    // Compare all retained rectangles and source quad IDs against the visible batch.
    for (unsigned hidden : {0U, n-1}) {
        const auto saved=f.vertices;
        for (unsigned k=0;k<4;++k) f.vertices[4*hidden+k].px+=8.F;
        check(plan.prepare_spans(f.frame,f.vertices.data(),n,w,h),"outside-screen control refused");
        const auto expected_boxes=plan.spans().boxes();
        const auto expected_groups=plan.spans().groups();
        for (unsigned k=0;k<4;++k) {
            f.vertices[4*hidden+k]=saved[4*hidden+k];
            f.vertices[4*hidden+k].pz=-2.F;
        }
        const bool ready=plan.prepare_spans(f.frame,f.vertices.data(),n,w,h);
        check(ready,"one quad behind the camera disabled the visible spray plan");
        if (ready) {
            const auto& actual=plan.spans();
            check(actual.boxes().size()==expected_boxes.size() && actual.groups().size()==expected_groups.size(),
                  "hidden spray changed coverage or draw count");
            for (std::size_t i=0;i<std::min(actual.boxes().size(),expected_boxes.size());++i) {
                const auto& a=actual.boxes()[i];const auto& b=expected_boxes[i];
                check(a.x==b.x && a.y==b.y && a.right==b.right && a.bottom==b.bottom,"visible spray bounds changed");
            }
            for (std::size_t i=0;i<std::min(actual.groups().size(),expected_groups.size());++i) {
                const auto& a=actual.groups()[i];const auto& b=expected_groups[i];
                check(a.first==b.first && a.count==b.count && a.quad==b.quad,"visible spray order changed");
            }
        }
        f.vertices=saved;
    }
    f.vertices[0].pz=-2.F;
    check(!plan.prepare_spans(f.frame,f.vertices.data(),n,w,h),"quad straddling the eye plane was culled");
    f.vertices[0].pz=.05F;
    check(!plan.prepare_spans(f.frame,f.vertices.data(),n,w,h),"near-plane clipping accepted");
    f.vertices[0].pz=2;
    std::fill(atlas.begin(),atlas.end(),255);
    check(plan.initialize(f.atlas,f.indices,f.vertices.size()),"opaque span atlas refused");
    check(!plan.prepare_spans(f.frame,f.vertices.data(),n,w,h),"stale transparent stamp reused");
}

}
int main()try {
    check_optional_shader_load();
    check_water_list_failure();
    static_assert(RaceParticleTiles::dense_threshold(1920,1080)==14000000);
    static_assert(RaceParticleTiles::dense_threshold(1280,720)==6222222);
    check_span_retry(1920,1080);
    check_span_retry(1280,720);
    check_span_retry(1280,720,576);
    check_span_retry(1920,1080,576);
    check_quarter_span_boundary();
    check_spans(1920,1080);
    check_spans(1280,720);
    Fixture f;
    RaceParticleTiles plan;
    check(plan.initialize(f.atlas,f.indices,f.vertices.size()),"valid atlas refused");
    check(plan.prepare(f.frame,f.vertices.data(),quads,width,height,1000000),"transparent interior was drawn in full");
    std::array<unsigned char,width*height> visited{};
    std::array<std::array<bool,quads>,RaceParticleTiles::columns*RaceParticleTiles::rows> retained{};
    for(unsigned i=0;i<plan.tile_count();++i) {
        auto t=plan.tiles()[i];unsigned last=0;
        for(unsigned k=t.first/6;k<(t.first+t.count)/6;++k) {
            const auto& ix=plan.indices().at(k);
            const unsigned q=ix[0]/4;
            check(q<quads&&(k==t.first/6||q>last),"blending order changed");
            for(unsigned j=0;j<6;++j)check(ix[j]==f.index[q*6+j],"source triangle changed");
            retained[i][q]=true;last=q;
        }
        for(unsigned y=t.y;y<t.y+t.height;++y)for(unsigned x=t.x;x<t.x+t.width;++x)
            check(++visited.at(y*width+x)==1,"scissors overlap");
    }
    unsigned contributions=0;
    for(unsigned q=0;q<quads;++q)for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
        const double u=(double(x)+.5)/width-double(f.vertices[4*q].px+2.F)/4;
        if(u<0||u>1)continue;
        const unsigned tx=unsigned(u*63),ty=unsigned((double(y)+.5)*63/height);
        bool nonzero=false;
        for(unsigned j=0;j<2;++j)for(unsigned k=0;k<2;++k)
            nonzero|=f.image[4*(((ty+j)%dim)*dim+(tx+k)%dim)+3]!=0;
        if(!nonzero)continue;
        ++contributions;
        bool present=false;
        for(unsigned i=0;i<plan.tile_count();++i) {
            const auto& t=plan.tiles()[i];
            if(x>=t.x&&x<t.x+t.width&&y>=t.y&&y<t.y+t.height)present=retained[i][q];
        }
        check(present,"a nonzero bilinear footprint was removed");
    }
    check(contributions>100,"empty pixel reference");
    check(!plan.prepare(f.frame,f.vertices.data(),1,width,height,1000000),"small batch fragmented");
    check(!plan.prepare(f.frame,f.vertices.data(),quads,width,height,0),"unavailable index storage used");
    f.vertices[0].pz=.05F;
    check(!plan.prepare(f.frame,f.vertices.data(),quads,width,height,1000000),"near-plane clipping admitted");
    Fixture opaque;opaque.image.fill(255);RaceParticleTiles solid;
    check(solid.initialize(opaque.atlas,opaque.indices,opaque.vertices.size()),"opaque atlas refused");
    check(!solid.prepare(opaque.frame,opaque.vertices.data(),quads,width,height,1000000),"opaque batch changed");
    f.index[4]=4;RaceParticleTiles bad;
    check(!bad.initialize(f.atlas,f.indices,f.vertices.size()),"cross-quad indices admitted");
    f.atlas.texture.mip_count=2;check(!bad.initialize(f.atlas,opaque.indices,f.vertices.size()),"mip chain admitted");
    std::cout<<"particle tile order, filter footprint, clipping and fallbacks passed\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
