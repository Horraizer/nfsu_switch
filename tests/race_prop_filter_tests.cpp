#include "nfsu/race_run.h"
#include "nfsu/race_props.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/track_visibility.h"
#include "nfsu/posix_file_system.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <iostream>
#include <memory>

namespace {
#include "race_prop_filter_native.inc"
float native_float(std::uint32_t bits) {
    float value;std::memcpy(&value,&bits,4);return value;
}
}

int main(int argc,char** argv) {
    if(argc<1||argc>2)return 2;
    using namespace nfsu;
    unsigned failures=0;
    for(const auto& row:prop_filter_native) {
        const bool actual=race_prop_excluded(int(row[0]),int(row[1]),row[2],native_float(row[3]),native_float(row[4]));
        if(actual!=bool(row[5])){
            std::cerr<<"FAIL original595B70 filter track"<<row[0]<<" direction"<<row[1]
                     <<" model"<<row[2]<<" xbits"<<row[3]<<" ybits"<<row[4]<<'\n';++failures;
        }
    }
    if(argc==1){std::cout<<"race prop filter native tests: "<<failures<<" failures\n";return failures?1:0;}
    const std::filesystem::path root(argv[1]);std::string error;
    // These two visible crossbars sit at car height; their authored bases
    // are reflected. Their collision hull and moved mesh must both stay up.
    RaceProps bridge;
    if(!bridge.load(root,error,"TRACKB1007.lzc",1007,0)){std::cerr<<error<<'\n';return 1;}
    unsigned bridge_checked=0;
    for(const auto& p:bridge.objects())if(p.section==439&&(p.instance==8||p.instance==9)) {
        const auto up=race_prop_visual_axes(p)[2];
        const auto& body=p.state.rigid_body;
        float bottom=1000,top=-1000;
        for(const auto& point:p.box.points) {
            const float z=point[0]*body.axes[0][2]+point[1]*body.axes[1][2]+point[2]*body.axes[2][2];
            bottom=std::min(bottom,z);top=std::max(top,z);
        }
        if(!(bottom<.8F&&top>.8F&&std::abs(up[2]-1.F)<.001F)){
            std::cerr<<"FAIL Port Royal crossbar "<<p.instance<<" misses painted height\n";++failures;
        }
        ++bridge_checked;
    }
    if(bridge_checked!=2){std::cerr<<"FAIL missing Port Royal crossbars\n";++failures;}
    auto run=std::make_unique<RaceRun>();auto track=std::make_unique<TrackSlice>();
    if(!run->set_event(63,error)||!run->set_car("RSX",error)||!run->set_difficulty(2,error)||
       !run->set_intro_traffic({},error)||
       !load_track_slice(posix_file_system(),root,*track,error,nullptr,nullptr,63,false,0,TrackStreamSet::zones)||
       !run->start(root,*track,error)) {
        std::cerr<<"FAIL ordinary Straight Up world: "<<error<<'\n';return 1;
    }
    if(!run->session().props()){std::cerr<<"FAIL missing ordinary prop world\n";return 1;}
    auto forward=std::make_unique<RaceProps>();
    if(!forward->load(root,error,"TRACKB1201.lzc",1201,0)){
        std::cerr<<"FAIL forward construction control: "<<error<<'\n';return 1;
    }
    unsigned retained=0;
    for(unsigned instance:{11U,16U,7U,13U}) {
        for(const auto& prop:run->session().props()->objects())if(prop.section==2601&&prop.instance==instance) {
            std::cerr<<"FAIL native1201 reverse exclusion retained section2601 instance"<<instance
                     <<" model"<<prop.model<<'\n';++failures;
        }
        for(const auto& prop:forward->objects())if(prop.section==2601&&prop.instance==instance)++retained;
    }
    if(retained!=4){std::cerr<<"FAIL forward construction control removed native props\n";++failures;}
    // Preserve each native placement ID outside the exclusion, including gaps.
    for(const auto& prop:forward->objects()) {
        const bool excluded=race_prop_excluded(1201,1,prop.model,float(prop.state.position.x),float(prop.state.position.y));
        const auto& reverse=run->session().props()->objects();
        const auto found=std::find_if(reverse.begin(),reverse.end(),[&](const RaceProp& p){
            return p.section==prop.section&&p.instance==prop.instance;
        });
        if((found==reverse.end())!=excluded||(!excluded&&found->proxy_id!=prop.proxy_id)) {
            std::cerr<<"FAIL ordinary world prop admission/ID differs section"<<prop.section
                     <<" instance"<<prop.instance<<'\n';++failures;
        }
    }
    auto scene=std::make_unique<RaceGpuScene>();auto frame=std::make_unique<RaceGpuFrame>();
    CarAssets car;
    scene->set_start_scenes_enabled(false);scene->set_particles_enabled(false);
    if(!load_car_assets(root/"Global/GLOBALB.BUN","RSX",car,error)||
       !scene->load(posix_file_system(),root,error,nullptr,nullptr,false,false,false,&car,nullptr,63)||
       !scene->frame(run->session(),*frame,error)) {
        std::cerr<<"FAIL ordinary prop scenery frame: "<<error<<'\n';return 1;
    }
    std::string refused;
    if(scene->load(posix_file_system(),root,refused,nullptr,nullptr,false,false,false,&car,nullptr,20,false,2)||
       refused!="race scene is already loaded"||!scene->frame(run->session(),*frame,error)) {
        std::cerr<<"FAIL loaded reverse scene accepted a forward reload or lost its cache: "<<error<<'\n';++failures;
    }
    unsigned scenery_checked=0;
    for(std::size_t section=0;section<scene->track().objects.sections.size();++section) {
        const auto& records=scene->track().objects.sections[section];
        if(records.number!=2601)continue;
        for(unsigned instance:{11U,16U,7U,13U}) {
            const auto flags=records.instances.at(instance).flags;
            const auto& prepared=scene->track().scene.instances;
            const auto visual=std::find_if(prepared.begin(),prepared.end(),[&](const PreparedTrackInstance& p){
                return p.section_index==section&&p.instance_index==instance;
            });
            if(!(flags&0x10U)||visual==prepared.end()||!(visual->instance_flags&0x10U)) {
                std::cerr<<"FAIL original hidden scenery flag section2601 instance"<<instance<<" flags"<<flags<<'\n';++failures;
            } else for(unsigned view:{1U,2U,4U,10U,11U,12U,13U,14U,15U}) {
                const auto pass=view==4?0x800U:view>=10?0x1000U:0x2000U;
                const auto mask=std::uint8_t(track_view_context_mask(pass,view,1,1));
                if(!track_instance_masked_out(flags,mask)||!track_instance_masked_out(visual->instance_flags,mask)) {
                    std::cerr<<"FAIL excluded prop visible in pass "<<view<<'\n';++failures;
                }
            }
            ++scenery_checked;
        }
    }
    if(scenery_checked!=4){std::cerr<<"FAIL original prop scenery controls absent\n";++failures;}
    std::cout<<"race prop filter tests: "<<failures<<" failures\n";
    return failures?1:0;
}
