#include "nfsu/race_hud.h"
#include "nfsu/lan_scene.h"
#include "nfsu/arg_path.h"
#include "nfsu/image.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>

using namespace nfsu;
namespace {
void need(bool ok,const std::string& message) {
    if(!ok)throw std::runtime_error(message);
}
GamepadFrame input(unsigned buttons=0) {
    GamepadFrame pad;pad.pads[0].connected=true;pad.pads[0].buttons=buttons;return pad;
}
bool same(const RaceHudFrame& a,const RaceHudFrame& b) {
    return a.quads==b.quads&&!std::memcmp(a.vertices.data(),b.vertices.data(),a.quads*4*sizeof(TrackVertex));
}
void same_pose(const RaceSession& a,const RaceSession& b) {
    const auto& p=a.car();const auto& q=b.car();
    need(p.position.x==q.position.x&&p.position.y==q.position.y&&p.position.z==q.position.z&&
        p.orientation.w==q.orientation.w&&p.orientation.x==q.orientation.x&&
        p.orientation.y==q.orientation.y&&p.orientation.z==q.orientation.z,"rear input changed the car pose");
}
RaceHudFrame map(const RaceSession& world,const RaceHudAtlas& atlas,RaceMinimapState& state,
                 unsigned width,unsigned height,unsigned player) {
    RaceHudFrame frame;
    need(append_race_minimap(world,atlas,width,height,state,frame,player),"map submission refused");
    need(frame.quads>0,"map submission empty");return frame;
}
void focused() {
    VehicleTrackCourse course;std::string error;
    need(build_vehicle_proving_ground(course,error),error);
    RaceHudAtlas atlas;atlas.map.valid=true;atlas.map.hash=0xA4F2F595;
    atlas.map.width=atlas.map.height=256;atlas.map.world_span=1202;
    const auto table=stock_240sx_chase_camera_table();
    unsigned compared=0;
    for(bool retail_mover:{false,true})for(bool split:{false,true})for(unsigned local=0;local<(split?2U:1U);++local)for(int pov=0;pov<3;++pov) {
        if(split&&!retail_mover)continue;
        auto ordinary=std::make_unique<RaceSession>(course),rear=std::make_unique<RaceSession>(course);
        for(auto* world:{ordinary.get(),rear.get()}) {
            need(world->set_camera_table(table,error),error);
            if(retail_mover)world->use_retail_race_camera();
            auto pose=course.start;pose.ground.x+=8;
            RaceRivalSetup rival{stock_240sx_vehicle_spec(),pose,stock_240sx_hull(),"OTHER"};
            if(split)need(world->set_human_rival(rival,error,&table),error);
            else need(world->set_rivals({rival},error),error);
            need(world->start(error),error);
        }
        const auto advance=[&](RaceSession& world,unsigned buttons) {
            if(split) {std::array<GamepadFrame,2> pads{{input(),input()}};pads[local]=input(buttons);
                need(world.advance_humans(pads,error),error);}
            else need(world.advance(input(buttons),error),error);
        };
        advance(*ordinary,0);advance(*rear,0);
        for(int i=0;i<pov;++i)for(unsigned button:{gamepad_button_bit(GamepadButton::face_north),0U}) {
            advance(*ordinary,button);advance(*rear,button);
        }
        const auto start=(local?ordinary->rival(0):*ordinary).car().position;
        std::array<RaceMinimapState,2> normal_state{},rear_state{};
        for(unsigned tick=0;tick<48;++tick) {
            const bool held=tick>=3&&tick<36;
            advance(*ordinary,0);advance(*rear,held?gamepad_button_bit(GamepadButton::stick_right):0U);
            for(unsigned actor=0;actor<(split?2U:1U);++actor) {
                const auto& a=actor?ordinary->rival(0):*ordinary;
                const auto& b=actor?rear->rival(0):*rear;
                same_pose(a,b);
                need(b.camera().look_back==(actor==local&&held),"published rear-view state must belong to the displayed local camera");
                if(actor==local) {
                    need(a.car().position.x==start.x&&a.car().position.y==start.y&&a.car().position.z==start.z,
                         "countdown fixture must keep the exact car position");
                    need(a.camera().pov==pov&&b.camera().pov==pov,"wrong active camera POV");
                    const double dot=a.camera().forward.x*b.camera().forward.x+a.camera().forward.y*b.camera().forward.y;
                    need(held?dot<-.5:dot>.5,"R3 must actually reverse and restore the camera");
                }
                const unsigned width=split?640:1280,height=720;
                const auto a_map=map(*ordinary,atlas,normal_state[actor],width,height,actor);
                const auto b_map=map(*rear,atlas,rear_state[actor],width,height,actor);
                for(unsigned k=0;k<2;++k) {
                    // The pitched bumper and clearance can slightly change
                    // horizontal length. Check the filter against a reversal,
                    // then require EXACT final route and marker geometry below.
                    const auto delta=std::abs(normal_state[actor].direction[k]-rear_state[actor].direction[k]);
                    const auto speed=std::abs(normal_state[actor].velocity[k]-rear_state[actor].velocity[k]);
                    need(delta<.003F&&speed<.003F,"rear view contaminated the native direction filter: mover="+
                        std::to_string(retail_mover)+" split="+std::to_string(split)+" actor="+std::to_string(actor)+
                        " pov="+std::to_string(pov)+" tick="+std::to_string(tick)+" delta="+std::to_string(delta)+" speed="+std::to_string(speed));
                }
                need(same(a_map,b_map),"rear view rotated route or car markers: split="+std::to_string(split)+
                    " local="+std::to_string(local)+" actor="+std::to_string(actor)+" pov="+std::to_string(pov)+
                    " tick="+std::to_string(tick));
                ++compared;
            }
        }
    }
    // A camera can lag or look sideways while the body stays still. Do not
    // replace the native camera dependency with body yaw to hide the bug.
    RaceSession control(course);need(control.start(error),error);
    RaceMinimapState state;
    const auto initial=map(control,atlas,state,1280,720,0);
    auto& view=const_cast<ChaseCameraView&>(control.camera());view.forward={0,1,0};state={};
    const auto sideways=map(control,atlas,state,1280,720,0);
    need(state.direction==MapPoint{{0,1}}&&!same(initial,sideways),"ordinary camera orientation must still rotate the map");
    const auto saved=state;
    view.forward={-1,0,0};(void)map(control,atlas,state,1280,720,0);
    need(state.direction==saved.direction&&state.velocity==saved.velocity,"same-tick map must retain native filter history");
    // The roadside view is not a rear chase mover, even if it replaced one.
    view.look_back=true;CrashCameraShot shot;shot.eye={{20,30,5}};shot.end_progress=1;
    ChaseCameraView cinematic;
    need(crash_camera_view(shot,6,control.car(),.5F,view,cinematic)&&!cinematic.look_back,
         "cinematic must not inherit the replaced rear-view correction");
    std::printf("PASS: fixed-pose single/two-human, both movers, POV0/1/2 hold/release; %u exact map comparisons\n",compared);
}
// These are exclusively local load/advance/split_frame calls. No LanLink,
// socket service, discovery, peer, netloader or network test is constructed.
void retail(const std::filesystem::path& root,const std::filesystem::path& output) {
    std::string error;LanRaceOptions options;
    auto ordinary=std::make_unique<LanRaceWorld>(),rear=std::make_unique<LanRaceWorld>();
    need(ordinary->load_local(root,1,0,QuickRaceMode::circuit,options,error),error);
    need(rear->load_local(root,1,0,QuickRaceMode::circuit,options,error),error);
    auto scene=std::make_unique<LanScene>();
    need(scene->load_local(root,1,0,QuickRaceMode::circuit,options,ordinary->models(),error),error);
    if(!output.empty()){need(!std::filesystem::exists(output),"fresh capture directory required");std::filesystem::create_directory(output);}
    unsigned comparisons=0;
    std::array<GamepadFrame,2> pads{{input(),input()}};
    for(unsigned tick=0;tick<62;++tick) {
        need(ordinary->advance(pads,error),error);
        auto back=pads;
        // Both actual local cameras are exercised independently and together.
        if(tick>=4&&tick<40)back[0]=input(gamepad_button_bit(GamepadButton::stick_right));
        if(tick>=16&&tick<52)back[1]=input(gamepad_button_bit(GamepadButton::stick_right));
        need(rear->advance(back,error),error);
        for(unsigned actor:{0U,1U})same_pose(actor?ordinary->session().rival(0):ordinary->session(),
                                           actor?rear->session().rival(0):rear->session());
        if(tick!=3&&tick!=15&&tick!=39&&tick!=51&&tick!=61)continue;
        for(auto layout:{SplitLayout::stacked,SplitLayout::side_by_side})for(unsigned actor:{0U,1U}) {
            RaceGpuFrame gpu;RaceHudFrame actual;
            need(scene->split_frame(rear->session(),actor,gpu,actual,error,false,layout),error);
            const auto viewport=split_viewport(gpu.commands.width,gpu.commands.height,layout,actor);
            // An independent normal-camera submission at the same exact pose
            // and clock checks the real split_frame map, including both arrows.
            RaceHudFrame expected;RaceMinimapState state;
            build_race_hud_frame(ordinary->session(),scene->atlas(),viewport.width,viewport.height,expected,false,actor);
            need(append_race_minimap(ordinary->session(),scene->atlas(),viewport.width,viewport.height,state,expected,actor),"normal local map");
            if(!output.empty())for(bool reference:{true,false}) {
                const auto& hud=reference?expected:actual;
                std::vector<unsigned char> rgba(viewport.width*viewport.height*4,40);
                composite_race_hud(scene->atlas(),hud,rgba.data(),viewport.width,viewport.height,viewport.width*4);
                const auto name=std::string(reference?"normal-":"rear-")+std::to_string(tick)+"-"+
                    std::to_string(unsigned(layout))+"-"+std::to_string(actor)+".tga";
                std::ofstream stream(output/name,std::ios::binary);
                need(write_tga(stream,viewport.width,viewport.height,rgba,error),error);
            }
            need(same(expected,actual),"actual split_frame changed the map at fixed car pose, tick="+std::to_string(tick));
            ++comparisons;
        }
    }
    std::printf("PASS: actual local split_frame, real retail atlas/course, both players/layouts; %u exact HUD comparisons; no network\n",comparisons);
}
}
int main(int argc,char** argv) {
    try {
        if(argc==1)focused();
        else if((argc==3||argc==4)&&!std::strcmp(argv[1],"--retail"))
            retail(argument_path(argv[2]),argc==4?argument_path(argv[3]):std::filesystem::path{});
        else throw std::runtime_error("usage: [--retail ROOT [FRESH_OUTPUT]]");
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
