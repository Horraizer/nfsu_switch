#include "nfsu/start_crowd.h"
#include "nfsu/race_events.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/arg_path.h"
#include "nfsu/drive_session.h"
#include "nfsu/player_powertrain.h"
#include "nfsu/track_ground.h"
#include "nfsu/nis_camera_ground.h"
#include "../tests/race_start_native.inc"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <cmath>
namespace {
class CrowdIoFiles final:public nfsu::FileSystemService {
public:
    std::size_t stream_reads=0,tiny_stream_reads=0,header_windows=0;
    bool reject_first=false;
    bool argument_to_path(const char* value,std::filesystem::path& path,std::string& error)override {
        return base().argument_to_path(value,path,error);
    }
    bool list_directory(const std::filesystem::path& path,std::size_t limit,std::vector<std::string>& names,std::string& error)override {
        return base().list_directory(path,limit,names,error);
    }
    bool file_size(const std::filesystem::path& path,std::uint64_t& bytes,std::string& error)override {
        return base().file_size(path,bytes,error);
    }
    bool read_file(const std::filesystem::path& path,std::uint64_t offset,unsigned char* data,std::size_t count,std::size_t& read,std::string& error)override {
        if(path.filename()=="STREAML1RA.BUN"){
            ++stream_reads;tiny_stream_reads+=count<=20;
            if(count==128*1024)++header_windows;
            if(reject_first && offset==0){error="injected short header";return false;}
        }
        return base().read_file(path,offset,data,count,read,error);
    }
private:
    static nfsu::FileSystemService& base(){return nfsu::posix_file_system();}
};
}
std::uint64_t crowd_pose_hash(const nfsu::RecordedCommands& commands) {
    std::uint64_t hash=14695981039346656037ULL;
    for(const auto& r:commands.resource_table().resources)if(r.streamed_vertices)
        for(std::size_t i=0;i<r.bytes;++i)hash=(hash^r.data[i])*1099511628211ULL;
    return hash;
}
int main(int argc,char** argv) {
    if(argc!=2)return 1;
    CrowdIoFiles files;nfsu::StartSceneIndex city;nfsu::StartCrowd crowd(&city);std::string error;
    nfsu::NisCameraGround terrain;
    for(unsigned i=0;i<sizeof(kNativeNisTerrain)/sizeof(kNativeNisTerrain[0]);++i) {
        const auto& native=kNativeNisTerrain[i];
        const auto height=terrain.sample(native[0],i);
        if(std::abs(height-native[2])>4e-6F || std::abs((height+native[1])-native[3])>4e-6F ||
           terrain.sample(native[0]+10,i)!=height) {
            std::cerr<<"FAIL: native NIS terrain history or duplicate render update\n";return 1;
        }
    }
    if(terrain.sample(12,0)!=12) {std::cerr<<"FAIL: NIS timeline restart\n";return 1;}
    // Event32 ends on a rising road. Native48E534..48E5B3 grounds the
    // animated eye, not only the start-line anchor or the staged cars.
    {
        const auto root=std::filesystem::u8path(argv[1]);
        auto& terrain_files=nfsu::posix_file_system();
        nfsu::VehicleTrackCourse course;
        if(!nfsu::load_vehicle_track_course(root/"Tracks/TRACKB1008.LZC",3,0,0,0,course,error)) {
            std::cerr<<"FAIL: event32 finish course "<<error<<"\n";return 1;
        }
        for(unsigned variant=0;variant<3;++variant) {
            unsigned scene=0;nfsu::StartCrowd ending;
            if(!nfsu::select_race_finish_scene(terrain_files,root,4,1,1008,variant,scene,error)||
               !ending.load_finish_camera(terrain_files,root,scene,"L1RA",course,error)) {
                std::cerr<<"FAIL: event32 ending load "<<error<<"\n";return 1;
            }
            for(unsigned step=0;step<=1200;++step) {
                const auto seconds=double(step)/60;
                nfsu::OrbitCamera camera,repeated;
                if(!ending.finish_camera(seconds,camera,640,480)||
                   !ending.finish_camera(seconds,repeated,640,480))return 1;
                const auto eye=nfsu::orbit_eye(camera),again=nfsu::orbit_eye(repeated);
                nfsu::TrackGroundCache cache;nfsu::TrackContact contact;
                if(!nfsu::query_track_ground(course.world,{eye.x,-eye.z,eye.y},cache,contact)||
                   eye.y<contact.point[2]-.02 || eye.y!=again.y || eye.x!=again.x || eye.z!=again.z) {
                    std::cerr<<"FAIL: event32 ending camera below road or repeated frame changed scene="<<scene
                             <<" step="<<step<<" eye_z="<<eye.y<<" road_z="<<contact.point[2]<<"\n";return 1;
                }
            }
        }
        std::cout<<"PASS: event32 finish eye follows rising road through each winning scene and loop\n";
    }
    if(!crowd.load(files,std::filesystem::u8path(argv[1]),error)) {std::cerr<<"FAIL: "<<error<<"\n";return 1;}
    if(files.tiny_stream_reads || files.stream_reads>2048) {
        std::cerr<<"FAIL: crowd metadata reopened stream for tiny headers\n";return 1;
    }
    const auto& commands=crowd.commands();
    std::size_t resource=0;
    for(const auto& r:commands.resource_table().resources) {++resource;if(r.kind==nfsu::UploadResourceKind::vertex_buffer) {
        const auto* vertices=reinterpret_cast<const nfsu::MeshVertex*>(r.data);
        for(std::size_t i=0;i<r.elements;++i) {
            const auto& v=vertices[i];
            if(!std::isfinite(v.px) || !std::isfinite(v.py) || !std::isfinite(v.pz) ||
                std::abs(v.px)>5 || std::abs(v.pz)>5 || v.py < -1 || v.py>4) {
                std::cerr<<"FAIL: resource "<<resource-1<<" posed crowd vertex "<<i<<" at "<<v.px<<","<<v.py<<","<<v.pz<<"\n";return 1;
            }
        }
    }}
    nfsu::VehicleTrackCourse course;
    if(!nfsu::load_vehicle_track_course(std::filesystem::u8path(argv[1])/"Tracks/TRACKB1003.LZC",2,0,0,0,course,error)) {
        std::cerr<<"FAIL: course "<<error<<"\n";return 1;
    }
    nfsu::RaceSession session(course);
    if(!session.start(error)) {std::cerr<<"FAIL: start "<<error<<"\n";return 1;}
    // Native 47CB50, marker angle zero. The 564B10 quarter-turn value
    // survives matrix composition. A local Z offset cannot alter world XY.
    auto& line=course.track.markers.at(course.route.boundaries.at(course.route.start).marker);
    const auto saved_angle=line.angle;
    line.angle=0;
    nfsu::RoadStartCarTransform local;
    local.position={512.F,0.F,16.F};local.forward={1.F,0.F,0.F};
    nfsu::VehicleVec3 placed;
    nfsu::PlayerRigidMatrix axes;
    if(!nfsu::place_road_start_car(course,session.spec(),local,placed,axes,error) ||
       placed.x!=float(line.position[0]+512.F*1.000003457069397F) || placed.y!=line.position[1]) {
        std::cerr<<"FAIL: native yaw-only start placement "<<error<<"\n";return 1;
    }
    line.angle=saved_angle;
    crowd.frame(session);const auto initial=crowd_pose_hash(crowd.commands());
    if(!crowd.draw_count()) {std::cerr<<"FAIL: crowd missing before countdown\n";return 1;}
    const auto* stable=commands.resource_table().resources[0].data;
    const auto original_resources=commands.resource_table().resources;
    const auto stable_streams=[&]() {
        const auto& current=commands.resource_table().resources;
        if(current.size()!=original_resources.size())return false;
        bool streamed=false;
        for(std::size_t i=0;i<current.size();++i)if(original_resources[i].streamed_vertices) {
            streamed=true;
            if(!current[i].streamed_vertices||current[i].data!=original_resources[i].data||
               current[i].bytes!=original_resources[i].bytes)return false;
        }
        return streamed;
    };
    if(!stable_streams()){std::cerr<<"FAIL: no stable streamed pose buffers\n";return 1;}
    bool moved=false;unsigned early_changes=0;auto previous=initial;
    for(unsigned tick=0;tick<600;++tick) {
        auto pad=nfsu::race_input_frame({1,0,0},tick);
        if(!session.advance(pad,error)) {std::cerr<<"FAIL: advance "<<error<<"\n";return 1;}
        crowd.frame(session);
        if(tick==59) {
            // Scene 2338. PC 5799AE and 47B290 at 4020 ticks give 15.075
            // for the starter and 12.06 for spectator 4C2F08CD (rate .8).
            // Check the skinned poses, including the spectator's fractional key.
            const float expected_z[]={-.14363584F,-.05436669F};
            unsigned stream=0;
            for(const auto& r:commands.resource_table().resources)if(r.streamed_vertices) {
                const auto* v=reinterpret_cast<const nfsu::MeshVertex*>(r.data);
                if(!v||!r.elements||!(std::abs(v[0].pz-expected_z[stream])<.0001F)) {
                    std::cerr<<"FAIL: grid animation rate for pose stream "<<stream<<"\n";return 1;
                }
                if(++stream==2)break;
            }
            if(stream!=2){std::cerr<<"FAIL: starter or spectator pose missing\n";return 1;}
        }
        const auto& timing=session.timing();
        const bool expected=!timing.go_valid ||
            (std::int64_t(timing.now_ticks)-timing.go_ticks)*30<140LL*nfsu::kRaceTicksPerSecond;
        if((crowd.draw_count()!=0)!=expected) {std::cerr<<"FAIL: crowd scene-end lifecycle\n";return 1;}
        const auto sample=crowd_pose_hash(crowd.commands());
        if(!session.timing().go_valid)moved|=sample!=initial;
        if(tick<4&&sample!=previous)++early_changes;
        previous=sample;
        crowd.frame(session);
        if(sample!=crowd_pose_hash(crowd.commands()) || stable!=commands.resource_table().resources[0].data || !stable_streams()) {
            std::cerr<<"FAIL: paused sample or upload changed\n";return 1;
        }
    }
    if(!moved || early_changes<3 || !session.timing().go_valid || crowd.draw_count()) {std::cerr<<"FAIL: no animation or GO\n";return 1;}
    nfsu::RaceSession restarted(course);
    if(!restarted.start(error)) {std::cerr<<"FAIL: restart "<<error<<"\n";return 1;}
    crowd.frame(restarted);
    if(!crowd.draw_count() || crowd_pose_hash(crowd.commands())!=initial || !stable_streams()) {std::cerr<<"FAIL: restart crowd\n";return 1;}
    // Production road camera path, both marker directions, every grid family.
    for(const auto& row:kNativeStartPlaylist)
        if(nfsu::road_start_playlist(row[0],row[1])!=row[2]){std::cerr<<"FAIL: native playlist family\n";return 1;}
    // Original 47BD0E, five PC starts. These pairs bracket the scene draw,
    // before 420C8A promotes the three rivals to full physics.
    constexpr std::uint32_t launches[][4]={
        {1,0xcd4eb88cU,0x9e864c9eU,2303},{1,0xe64ea6f8U,0xa7de4c6dU,2303},
        {4,0xa3119166U,0xb5f4b5d1U,2309},{3,0x96681d63U,0x9c5f79b1U,2317},
        {4,0x6ebf4d0fU,0xe399c332U,2319}};
    for(const auto& row:launches) {
        auto state=row[1];unsigned scene=0;
        if(!nfsu::draw_road_start_scene(files,std::filesystem::u8path(argv[1]),4,row[0],state,scene,error) ||
           state!=row[2] || scene!=row[3]) {std::cerr<<"FAIL: live road scene RNG\n";return 1;}
    }
    for(const auto& row:kNativeStartLens)
        if(2U*nfsu::player_velocity_angle(2*float(row[0]),36.0099983215332F)!=row[1]){std::cerr<<"FAIL: native authored lens\n";return 1;}
    {
        const auto cold=files.header_windows;
        if(!cold || !city.size()){std::cerr<<"FAIL: missing cold city directory\n";return 1;}
        city.retain_cameras();
        if(!city.size() || city.size()>256){std::cerr<<"FAIL: city camera directory budget\n";return 1;}
        nfsu::StartCrowd opening(&city);
        nfsu::RaceStartClock clock;
        if(!opening.load_camera(files,std::filesystem::u8path(argv[1]),2303,"L1RA",clock,error)) {
            std::cerr<<"FAIL: four-car opening "<<error<<"\n";return 1;
        }
        if(files.header_windows!=cold){std::cerr<<"FAIL: camera walked city twice\n";return 1;}
        // An index never crosses services, even when path and length match.
        CrowdIoFiles other;
        other.reject_first=true;
        nfsu::StartCrowd retry(&city);
        nfsu::RaceStartClock ignored;
        if(retry.load_camera(other,std::filesystem::u8path(argv[1]),2303,"L1RA",ignored,error) ||
           !other.header_windows || city.size()) {
            std::cerr<<"FAIL: camera trusted stale or partial city directory\n";return 1;
        }
        other.reject_first=false;
        if(!retry.load_camera(other,std::filesystem::u8path(argv[1]),2303,"L1RA",ignored,error) ||
           ignored.release!=clock.release || ignored.go!=clock.go || ignored.end!=clock.end) {
            std::cerr<<"FAIL: camera retry "<<error<<"\n";return 1;
        }
        city.retain_cameras();
        // 634180 on the final position keys of all four slots, x87 PC=24.
        constexpr float release_xy[][2]={{-1.8139054775238037F,-2.6597046852111816F},
            {1.7299213409423828F,-2.576282262802124F},{-5.280231475830078F,-2.635817050933838F},
            {4.967737197875977F,-2.626124143600464F}};
        for(unsigned slot=0;slot<4;++slot) {
            const auto& p=clock.release_cars[slot].position;
            if(p[0]!=release_xy[slot][0] || p[1]!=release_xy[slot][1]) {
                std::cerr<<"FAIL: native release translation for slot "<<slot<<"\n";return 1;
            }
        }
    }
    for(unsigned grid=1;grid<=4;++grid)for(unsigned variant=0;variant<3;++variant) {
        unsigned selected=0;nfsu::StartCrowd camera;nfsu::RaceStartClock clock;
        if(!nfsu::select_road_start_scene(files,std::filesystem::u8path(argv[1]),4,grid,variant,selected,error) ||
           !camera.load_camera(files,std::filesystem::u8path(argv[1]),selected,"L1RA",clock,error)) {
            std::cerr<<"FAIL: road camera grid="<<grid<<" variant="<<variant<<": "<<error<<"\n";return 1;
        }
        if(camera.actor_count() || camera.draw_count() || !camera.commands().resource_table().resources.empty()) {
            std::cerr<<"FAIL: camera adds GPU resources\n";return 1;
        }
        if(!camera.bytes() || camera.bytes()>16U*1024U*1024U) {
            std::cerr<<"FAIL: camera motion payload missing or over budget\n";return 1;
        }
        for(unsigned reverse=0;reverse<2;++reverse) {
            // Production creates a fresh scene for each course/direction.
            // Reload here too, so the cached forward anchor cannot mask a
            // missing BackwardStartLine binding in the reverse witness.
            if(reverse && !camera.load_camera(files,std::filesystem::u8path(argv[1]),selected,"L1RA",clock,error)) {
                std::cerr<<"FAIL: reverse camera reload "<<error<<"\n";return 1;
            }
            nfsu::VehicleTrackCourse road;
            if(!nfsu::load_vehicle_track_course(std::filesystem::u8path(argv[1])/"Tracks/TRACKB1003.LZC",2,int(reverse),0,0,road,error)) {std::cerr<<"FAIL: camera road "<<error<<"\n";return 1;}
            nfsu::RaceSession race(road);
            const float countdown=float((double(clock.go)/30-double(clock.release)/30)*double(1.F/3.F));
            if(!race.start(error,nullptr,countdown,float(double(clock.release)/30))) {std::cerr<<"FAIL: camera start "<<error<<"\n";return 1;}
            nfsu::OrbitCamera first;bool changed=false;
            const unsigned release_ticks=unsigned(std::ceil(double(float(double(clock.release)/30))*nfsu::kRaceTicksPerSecond));
            for(unsigned tick=0;tick<release_ticks/67U+2;++tick) {
                camera.frame(race);nfsu::OrbitCamera view;
                if(!nfsu::drive_render_camera(race.camera(),nfsu::ChaseFovMode::retail,1280,720,view,error)) {std::cerr<<"FAIL: projection "<<error<<"\n";return 1;}
                const bool authored=camera.camera(race,view);
                if(authored!=race.start_cinematic() || !nfsu::validate_camera(view,error)) {std::cerr<<"FAIL: camera lifecycle "<<error<<"\n";return 1;}
                if(tick==0)first=view;
                else changed|=std::abs(first.target.x-view.target.x)+std::abs(first.target.z-view.target.z)>0.01;
                if(!race.advance(nfsu::race_input_frame({0,0,0},tick),error)) {std::cerr<<"FAIL: road advance "<<error<<"\n";return 1;}
            }
            if(!changed || race.start_cinematic()){std::cerr<<"FAIL: camera motion or release\n";return 1;}
            std::cout<<"PASS: road camera scene="<<selected<<" grid="<<grid<<" reverse="<<reverse<<" release="<<clock.release<<"\n";
        }
    }
    for(unsigned track:{1003U,1002U,1102U})for(unsigned variant=0;variant<3;++variant) {
        nfsu::StartCrowd road;unsigned selected=0;
        if(!nfsu::select_road_start_scene(files,std::filesystem::u8path(argv[1]),4,1,variant,selected,error) ||
           !road.load(files,std::filesystem::u8path(argv[1]),error,selected,track,"L1RA")) {
            std::cerr<<"FAIL: full road crowd track="<<track<<" scene="<<selected<<" "<<error<<"\n";return 1;
        }
        if(!road.actor_count() || road.bytes()>48U*1024U*1024U) {std::cerr<<"FAIL: full road crowd missing/oversize\n";return 1;}
        if(track==1003&&variant==2) {
            // Event 10, reverse start. The plane at the line misses the
            // surface by almost half a metre at the distant spectators.
            nfsu::VehicleTrackCourse reverse_course;
            if(!nfsu::load_vehicle_track_course(std::filesystem::u8path(argv[1])/"Tracks/TRACKB1003.LZC",
                    3,1,0,0,reverse_course,error)) {std::cerr<<error<<"\n";return 1;}
            nfsu::RaceSession reverse_race(reverse_course);
            if(!reverse_race.start(error)) {std::cerr<<error<<"\n";return 1;}
            road.frame(reverse_race);
            unsigned supported=0;
            const auto& draws=road.commands();
            for(const auto& d:draws.owning_draws()) {
                const auto* matrix=d.placement.rows;
                nfsu::TrackGroundCache cache;
                nfsu::TrackContact floor;
                if(!nfsu::query_track_ground(reverse_course.world,{matrix[12],matrix[13],matrix[14]},cache,floor))continue;
                ++supported;
                const auto& buffer=draws.resource_table().resources.at(d.vertex_resource);
                const auto* vertices=reinterpret_cast<const nfsu::MeshVertex*>(buffer.data)+d.first_vertex;
                for(unsigned i=0;i<d.vertex_count;++i) {
                    if(nfsu::placed_vertex(vertices[i],matrix).y<floor.point[2]-.10) {
                        std::cerr<<"FAIL: spectator below reverse start surface\n";return 1;
                    }
                }
            }
            if(supported<20) {std::cerr<<"FAIL: reverse start footprint coverage\n";return 1;}
        }
        std::cout<<"PASS: full road crowd track="<<track<<" scene="<<selected<<" actors="<<road.actor_count()<<" bytes="<<road.bytes()<<"\n";
    }
    // Exercise the same lazy anchor path as production for every campaign
    // time trial. The race-only checks do not own the start presentation.
    const auto retail=std::filesystem::u8path(argv[1]);
    for(unsigned reverse=0;reverse<2;++reverse) {
        nfsu::VehicleTrackCourse road;
        if(!nfsu::load_vehicle_track_course(retail/"Tracks/TRACKB1003.LZC",2,int(reverse),0,0,road,error)) {
            std::cerr<<"FAIL: finish scene course "<<error<<"\n";return 1;
        }
        nfsu::RaceSession race(road);
        if(!race.start(error)){std::cerr<<"FAIL: finish scene vehicle "<<error<<"\n";return 1;}
        for(unsigned place:{1U,4U})for(unsigned variant=0;variant<3;++variant) {
            nfsu::StartCrowd ending(&city);
            unsigned id=0;
            if(!nfsu::select_race_finish_scene(files,retail,4,place,1003,variant,id,error)||
               id!=2320+2*variant+(place!=1)||
               !ending.load_finish_camera(files,retail,id,"L1RA",road,error)) {
                std::cerr<<"FAIL: ending scene "<<id<<" place="<<place<<" "<<error<<"\n";return 1;
            }
            nfsu::OrbitCamera first,later;
            if(!ending.finish_camera(0,first,1280,720)||!ending.finish_camera(1,later,1280,720)||
               !nfsu::validate_camera(first,error)||!nfsu::validate_camera(later,error)||
               std::abs(first.target.x-later.target.x)+std::abs(first.target.z-later.target.z)<.01) {
                std::cerr<<"FAIL: ending camera motion "<<id<<" "<<error<<"\n";return 1;
            }
            for(unsigned slot=0;slot<4;++slot) {
                auto car=race.car();auto animation=race.animation();
                if(!ending.finish_car(slot,1,road,race.spec(),car,animation)||
                   !std::isfinite(car.position.z)||
                   std::hypot(car.position.x-road.start.ground.x,car.position.y-road.start.ground.y)>100) {
                    std::cerr<<"FAIL: ending car pose "<<id<<" slot="<<slot<<"\n";return 1;
                }
            }
            std::cout<<"PASS: ending scene "<<id<<" place="<<place<<" reverse="<<reverse<<"\n";
        }
    }
    for(unsigned event:{3U,65U}) {
        nfsu::SupportedRaceSelection selection;
        nfsu::VehicleTrackCourse road;
        if(!nfsu::supported_race_selection(event,0,selection)||
           !nfsu::load_vehicle_track_course(retail/"Tracks"/("TRACKB"+std::to_string(selection.slot.track)+".LZC"),
               selection.slot.laps,selection.slot.direction,selection.lap_skip,0,road,error)) {
            std::cerr<<"FAIL: ending car test course "<<error<<"\n";return 1;
        }
        nfsu::RaceSession race(road);
        nfsu::StartCrowd ending;
        if(!race.start(error)||!ending.load_finish_camera(files,retail,2326,selection.region,road,error)) {
            std::cerr<<"FAIL: solo loss pose setup "<<error<<"\n";return 1;
        }
        auto car=race.car();auto animation=race.animation();
        if(!ending.finish_car(0,5,road,race.spec(),car,animation)) {
            std::cerr<<"FAIL: solo loss pose unavailable\n";return 1;
        }
        const auto& q=car.orientation;
        if(event==65&&std::abs(q.x)+std::abs(q.y)<.01) {
            std::cerr<<"FAIL: solo loss pose did not follow sloped road\n";return 1;
        }
        const auto rotate=[&](const nfsu::VehicleVec3& v) {
            const nfsu::VehicleVec3 a{q.y*v.z-q.z*v.y,q.z*v.x-q.x*v.z,q.x*v.y-q.y*v.x};
            const nfsu::VehicleVec3 b{q.y*a.z-q.z*a.y,q.z*a.x-q.x*a.z,q.x*a.y-q.y*a.x};
            return nfsu::VehicleVec3{v.x+2*(q.w*a.x+b.x),v.y+2*(q.w*a.y+b.y),v.z+2*(q.w*a.z+b.z)};
        };
        const auto& handling=race.spec().handling;
        for(const auto& wheel:handling.wheels) {
            const auto offset=rotate({wheel.longitudinal-handling.centre_of_mass[0],
                wheel.lateral-handling.centre_of_mass[1],wheel.vertical-handling.centre_of_mass[2]-wheel.radius});
            const nfsu::VehicleVec3 bottom{car.position.x+offset.x,car.position.y+offset.y,car.position.z+offset.z};
            nfsu::TrackGroundCache cache;nfsu::TrackContact hit;
            if(!nfsu::query_track_ground(road.world,bottom,cache,hit)||std::abs(bottom.z-hit.point[2])>.10) {
                std::cerr<<"FAIL: solo loss wheel ground clearance event="<<event<<" z="<<bottom.z<<" ground="<<hit.point[2]<<"\n";return 1;
            }
        }
        std::cout<<"PASS: solo loss car rests on the road event="<<event<<"\n";
    }
    std::vector<unsigned char> event_bytes;
    const auto events=nfsu::load_race_event_table(retail/"FrontEnd/FrontB.lzc",event_bytes);
    if(!events.ok()){std::cerr<<"FAIL: challenge catalog\n";return 1;}
    for(unsigned event:{7U,15U,26U,47U,68U,77U,97U}) {
        const auto* entry=nfsu::find_race_event(events,event);
        if(!entry||entry->races.size()!=1){std::cerr<<"FAIL: challenge event absent\n";return 1;}
        const auto& slot=entry->races[0];nfsu::VehicleTrackCourse road;
        if(!nfsu::load_vehicle_track_course(retail/"Tracks"/("TRACKB"+std::to_string(slot.track)+".LZC"),
            slot.laps,slot.direction,1,0,road,error)){std::cerr<<"FAIL: challenge course "<<event<<" "<<error<<"\n";return 1;}
        unsigned scene=0;nfsu::StartCrowd camera;nfsu::RaceStartClock clock;
        if(!nfsu::select_road_start_scene(files,retail,1,1,3,scene,error)||
           !camera.load_camera(files,retail,scene,"L1RA",clock,error)){std::cerr<<"FAIL: challenge camera "<<error<<"\n";return 1;}
        nfsu::RaceSession race(road);
        if(!race.start(error,nullptr,1.F,float(double(clock.release)/30))){std::cerr<<"FAIL: challenge start "<<error<<"\n";return 1;}
        try {camera.frame(race);}catch(const std::exception& e){std::cerr<<"FAIL: challenge anchor event="<<event<<" track="<<slot.track<<" "<<e.what()<<"\n";return 1;}
        nfsu::OrbitCamera view;
        if(!camera.camera(race,view)||!nfsu::validate_camera(view,error)){std::cerr<<"FAIL: challenge view "<<event<<" "<<error<<"\n";return 1;}
        std::cout<<"PASS: challenge start event="<<event<<" track="<<slot.track<<" direction="<<int(slot.direction)<<" scene="<<scene<<"\n";
    }
    std::cout<<"PASS: fractional animation, stable streamed pointers, original post-GO disappearance and restart\n";
    std::cout<<"PASS: crowd actors="<<crowd.actor_count()<<" draws="<<commands.draw_count()
        <<" resources="<<commands.resource_table().resources.size()<<" bytes="<<crowd.bytes()<<"\n";
}
