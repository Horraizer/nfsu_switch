#include "nfsu/arg_path.h"
#include "nfsu/draw_execution.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/race_gpu_scene.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace nfsu;
namespace {
void need(bool value,const std::string& why){if(!value)throw std::runtime_error(why);}
constexpr std::array<unsigned,6> identities{{0x8e285cd1,0x8e285cd2,0x8e285cd3,0x8e285cd4,0x8e285cd5,0xb9b59516}};
std::vector<std::array<float,16>> source_placements(const std::filesystem::path& root) {
    std::vector<unsigned char> image;std::vector<RaceTableIssue> issues;
    need(load_race_image(root/"Tracks/TRACKB1003.LZC",image,issues),"source track unavailable");
    const auto word=[&](std::size_t at){unsigned v;std::memcpy(&v,image.data()+at,4);return v;};
    std::vector<std::array<float,16>> result;
    for(std::size_t at=0;at+8<=image.size();) {
        const auto end=at+8+word(at+4);need(end<=image.size(),"source chunk bounds");
        if(word(at)==0x3b300)for(auto p=(at+23)&~std::size_t(15);p+160<=end;p+=160) {
            if(std::find(identities.begin(),identities.end(),word(p+4))==identities.end())continue;
            need(word(p)==0x3e83cbde&&word(p+8)==0&&word(p+12)==0&&word(p+80)==0x08ddc010,
                 "original trolley type/group/model identity changed");
            for(unsigned k=128;k<=144;k+=4)need(word(p+k)==0,"static source acquired animation/skeleton");
            std::array<float,16> matrix;std::memcpy(matrix.data(),image.data()+p+16,64);result.push_back(matrix);
        }
        at=end;
    }
    need(result.size()==6,"six original static trolley records required");return result;
}
unsigned drawn(const RaceGpuFrame& frame,const RaceGpuScene& scene,const std::vector<std::array<float,16>>& expected) {
    std::array<bool,6> seen{};
    for(std::size_t d=0;d<frame.commands.draw_count();++d) {
        const auto view=frame.commands.draw_view(d);const auto& draw=view.definition;
        if(!view.submit||draw.name.rfind("world model group ",0)!=0)continue;
        if(scene.track().scene.region.meshes.at(draw.mesh).mesh_hash!=0x08ddc010)continue;
        for(unsigned i=0;i<expected.size();++i) {
            bool equal=true;
            for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)
                equal&=view.placement.rows[4*r+c]==expected[i][4*r+c];
            for(unsigned k=12;k<15;++k)equal&=view.placement.rows[k]==expected[i][k];
            seen[i]=seen[i]||equal;
        }
    }
    return unsigned(std::count(seen.begin(),seen.end(),true));
}
}
int main(int argc,char** argv){try {
    need(argc==2,"expected retail root");const auto root=argument_path(argv[1]);
    const auto expected=source_placements(root);std::string error;
    auto scene=std::make_unique<RaceGpuScene>();scene->set_start_scenes_enabled(false);
    need(scene->load(posix_file_system(),root,error,nullptr,nullptr,false,false,false,nullptr,nullptr,1),error);
    RaceRun run;need(run.set_event(1,error)&&run.set_free_drive(true,error)&&run.start(root,scene->track(),error),error);
    RaceGpuFrame frame;need(scene->frame(run.session(),frame,error),error);
    const auto count=drawn(frame,*scene,expected);
    std::cout<<"NORMAL_FRAME static_trolleys="<<count<<std::endl;
    need(count==6,"normal frame omitted authored static trolley identities");
    unsigned nodes=0;
    for(unsigned i=0;i<run.session().course().world_objects.size();++i) {
        const auto& source=run.session().course().world_objects[i];
        if(std::find(identities.begin(),identities.end(),source.name)==identities.end())continue;
        ++nodes;need(!source.fixed_collision&&!source.motion_collision&&source.hull.points.empty(),"static visual acquired collision body");
        const auto* state=run.session().world_object_state(i);need(state!=nullptr,"static visual has no live node");
        for(unsigned k=0;k<3;++k)need(state->rigid_body.position[k]==source.transform[12+k],"live node lost source translation");
    }
    need(nodes==6,"course did not retain six original identities");
    const auto uploads=frame.commands.resource_table();std::vector<const RecordedDraw*> definitions;
    for(std::size_t i=frame.commands.static_track_draw_count();i<frame.commands.draw_count();++i)
        definitions.push_back(&frame.commands.draw_view(i).definition);
    GamepadFrame pad;pad.pads[0].connected=true;
    for(unsigned i=0;i<120;++i) {
        pad.time_us=std::uint64_t(i+1)*1000000/60;
        need(run.simulate_frame(pad,1./60.,error)&&run.commit(error),error);
    }
    need(scene->frame(run.session(),frame,error),error);
    need(drawn(frame,*scene,expected)==6,"world updates moved or retired a static trolley");
    need(validate_prepared_dynamic_prefix(definitions,frame.commands,error)&&
         validate_draw_update(uploads,frame.commands,kDekoPreparedDrawCapacity,error),error);
    need(scene->frame(run.session(),frame,error,nullptr,true),error);
    need(drawn(frame,*scene,expected)==6,"reference frame omitted a static trolley");
    need(validate_recorded_commands(frame.commands,error),error);
    std::cout<<"PASS original six static trolley poses in cached/reference frames, no collision, stable renderer package"<<std::endl;
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;return 1;}}
