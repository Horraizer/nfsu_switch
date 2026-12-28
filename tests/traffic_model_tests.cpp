#include "nfsu/traffic_model.h"
#include "nfsu/ab_route.h"
#include "nfsu/intro_grid.h"
#include "nfsu/track_slice.h"
#include "nfsu/race_session.h"
#include "nfsu/race_setup.h"
#include <cmath>
#include <cstring>
#include "nfsu/career.h"
#include "nfsu/part_placement.h"
#include "nfsu/arg_path.h"
#include "traffic_model_native.inc"
#include "launch_startup_random_native.inc"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <vector>
#include <stdexcept>
namespace {
// The Switch samples the temporary frame before compaction and uses these
// callbacks to service cancellation. Check each live bank, not only the roster.
struct GridProgress final : nfsu::TrackSliceLoadObserver {
    struct Cancel {};
    std::vector<std::string> phases;
    std::string cancel_at;
    void checkpoint(const char* phase) override {
        phases.emplace_back(phase);
        if(cancel_at==phase)throw Cancel{};
    }
    void check_banks(const std::string& kind,std::size_t expected) const {
        std::size_t count=0;
        for(std::size_t i=0;i<phases.size();++i)if(phases[i]==kind+" bank") {
            if(i+2>=phases.size()||phases[i+1]!=kind+" inputs"||phases[i+2]!=kind+" frame")
                throw std::runtime_error(kind+" frame checkpoint order");
            ++count;
        }
        if(!count||count!=expected)throw std::runtime_error(kind+" partial progress coverage");
    }
};

// Full preparation remains the independent, unindexed reference. Compare
// the data used by the GPU and the late exhaust query after bank destruction.
void compare_grid_payload(const nfsu::IntroGridActor& live,const nfsu::IntroGridActor& reference) {
    if(!live.frame || !reference.frame || live.assets.car_type!=reference.assets.car_type ||
       live.frame->cached_geometry || !live.frame->selected_vinyls.empty())
        throw std::runtime_error("grid actor lifetime or identity");
    const auto& a=live.frame->scene;
    const auto& b=reference.frame->scene;
    if(a.meshes.empty() || a.meshes.size()!=b.meshes.size() || a.draws.size()!=b.draws.size() ||
       a.textures.size()!=b.textures.size() || a.instances.size()!=b.instances.size() ||
       a.unresolved_hashes!=b.unresolved_hashes)
        throw std::runtime_error("grid scene shape mismatch");
    const auto same=[](const auto& x,const auto& y) {
        return x.size()==y.size() && (x.empty() || !std::memcmp(x.data(),y.data(),x.size()*sizeof(x[0])));
    };
    for(std::size_t i=0;i<a.meshes.size();++i) {
        const auto& x=a.meshes[i];const auto& y=b.meshes[i];
        if(x.name!=y.name || !same(x.vertices,y.vertices) || !same(x.triangles,y.triangles))
            throw std::runtime_error("grid mesh mismatch: "+x.name);
    }
    for(std::size_t i=0;i<a.textures.size();++i) {
        const auto& x=a.textures[i];const auto& y=b.textures[i];
        if(x.hash!=y.hash || x.width!=y.width || x.height!=y.height || x.storage!=y.storage || x.payload()!=y.payload())
            throw std::runtime_error("grid texture mismatch");
    }
    if(live.config.role==nfsu::Event0Role::opponent) {
        const auto x=nfsu::collect_car_exhaust_anchors(*live.frame);
        const auto y=nfsu::collect_car_exhaust_anchors(*reference.frame);
        for(std::size_t i=0;i<x.size();++i) {
            const auto& u=x[i].marker;const auto& v=y[i].marker;
            if(x[i].slot!=y[i].slot || u.present!=v.present ||
               u.slot.x!=v.slot.x || u.slot.y!=v.slot.y || u.slot.z!=v.slot.z)
                throw std::runtime_error("grid exhaust marker mismatch");
        }
    }
}
void quick_traffic(const std::filesystem::path& root) {
    using namespace nfsu;
    QuickRaceOptions options;options.mode=QuickRaceMode::circuit;options.traffic=1;
    std::string error;
    auto load=[&](unsigned opponents,std::optional<std::uint32_t> roster_seed={}) {
        options.opponents=opponents;
        IntroGrid grid;
        if(!load_race_grid(root,1,"CIVIC",options.difficulty,grid,error,nullptr,nullptr,0,
                           GridPlayerVisuals::load_with_scene,&options,roster_seed))throw std::runtime_error(error);
        std::vector<int> ids;
        for(const auto& actor:grid.traffic)ids.push_back(int(actor.assets.car_type));
        if(ids.size()!=6||grid.startup_random)throw std::runtime_error("Quick Race roster or campaign state");
        return std::make_pair(ids,unsigned(grid.setup->desired_player_grid));
    };
    // With zero rivals the launch seed reaches 4B3AC0 unchanged. A new
    // menu launch supplies a new seed, a retry keeps the previous one.
    options.seed=0x12345678U;
    const auto first=load(0);
    options.seed=0x60000000U;
    const auto second=load(0);
    if(first==second||load(0)!=second)throw std::runtime_error("Quick Race launch or retry traffic seed");
    for(const auto& row:kNativeTrafficModels)if(row[0]==1003&&row[2]<6) {
        if((row[1]==0x12345678U&&first.first[row[2]]!=int(row[4]))||
           (row[1]==0x60000000U&&second.first[row[2]]!=int(row[4])))
            throw std::runtime_error("Quick Race traffic did not continue the launch stream");
    }
    SupportedRaceSelection selection;
    std::vector<IntroGridActor> solo;
    if(!supported_race_selection(1,0,selection)||
       !load_quick_race_traffic(root,selection,1,solo,error,0x12345678U)||solo.size()!=first.first.size())
        throw std::runtime_error("Free Run traffic setup "+error);
    for(unsigned i=0;i<solo.size();++i)if(int(solo[i].assets.car_type)!=first.first[i])
        throw std::runtime_error("Free Run did not use the supplied launch seed");
    solo.clear();
    const auto free_run=[&](std::uint64_t tick,bool record,bool replay) {
        const auto seed=quick_race_launch_seed(tick,record,replay);
        std::vector<IntroGridActor> traffic;
        if(!load_quick_race_traffic(root,selection,1,traffic,error,seed))throw std::runtime_error(error);
        std::vector<int> ids;
        for(const auto& actor:traffic)ids.push_back(int(actor.assets.car_type));
        return ids;
    };
    constexpr auto early=0x112345678ULL,late=0x260000000ULL;
    if(free_run(early,false,false)!=first.first||free_run(late,false,false)!=second.first)
        throw std::runtime_error("Free Run live traffic lost the launch tick");
    const auto recorded=free_run(early,true,false);
    if(recorded.empty()||recorded!=free_run(late,false,true))
        throw std::runtime_error("Free Run AB traffic changed with menu timing");
    const auto rivals=load(3);
    if(rivals.first==second.first||load(3)!=rivals)
        throw std::runtime_error("Quick Race rival draws or grid retry");
    // Supplied post-rival seed. After six traffic configs the first stream
    // selects config 2. Knockout omits 4B4610 and leaves the player last.
    const auto circuit=load(3,0x12345678U);
    options.mode=QuickRaceMode::lap_knockout;
    const auto knockout=load(3,0x12345678U);
    if(circuit.first!=first.first||knockout.first!=first.first||circuit.second!=2||knockout.second!=4)
        throw std::runtime_error("Quick Race traffic and grid swap order");
}
void tournament_traffic(const std::filesystem::path& root) {
    // The original PC keeps these same CarConfig slots through two changes
    // of track and direction. The capture includes the first settings seed.
    const std::vector<int> expected{23,31,28,27,21,24,24,21,27,21};
    std::uint32_t global=4098296493U;
    nfsu::TournamentTrafficRoster roster;
    std::string error;
    nfsu::CareerCatalog career;
    if(!career.load(root,error))throw std::runtime_error(error);
    nfsu::CareerProfile profile;
    profile.name="test";profile.car="RSX";profile.difficulty=2;
    profile.selected_event=69;profile.page=nfsu::CareerPage::map;
    std::fill_n(profile.status.begin(),69,nfsu::kEventStatusWon);
    if(!career.begin_event(profile,error))throw std::runtime_error(error);
    const auto load=[&](unsigned round,nfsu::TournamentTrafficRoster& active) {
        nfsu::IntroGrid grid;
        if(!nfsu::load_race_grid(root,69,profile.car,profile.difficulty,grid,error,nullptr,nullptr,round,
            nfsu::GridPlayerVisuals::load_with_scene,nullptr,std::nullopt,global,&active))throw std::runtime_error(error);
        // Compare shared-image record lookup to the independent file reader.
        const auto check_spec=[&](const nfsu::IntroGridActor& actor) {
            nfsu::VehicleSpec expected_spec;
            const auto& actual=actor.placement_spec.handling;
            if(!nfsu::load_race_vehicle_spec(root/"Global/GLOBALB.BUN",actor.assets.car_type_name,
                    actor.config.performance.value_or(nfsu::VehicleUpgradeLevels{}),expected_spec,error) ||
               expected_spec.handling.mass!=actual.mass || expected_spec.handling.torque!=actual.torque ||
               expected_spec.handling.gear_ratios!=actual.gear_ratios)
                throw std::runtime_error("grid record mismatch: "+actor.assets.car_type_name+" "+error);
        };
        if(!round) {
            for(const auto& actor:grid.traffic)check_spec(actor);
            for(const auto& actor:grid.actors)if(actor.config.role==nfsu::Event0Role::human)check_spec(actor);
        }
        std::vector<int> actual;
        for(const auto& actor:grid.traffic)actual.push_back(int(actor.assets.car_type));
        if(active.event!=69||active.car_types!=actual||!grid.startup_random)
            throw std::runtime_error("original tournament traffic slots on round "+std::to_string(round+1));
        return *grid.startup_random;
    };
    for(unsigned round=0;round<3;++round) {
        if(profile.tournament.event!=69||profile.tournament.round!=round)throw std::runtime_error("career tournament transition");
        const auto startup=load(profile.tournament.round,roster);
        // None of these tracks consumes a TrackStreamer variant draw.
        if(roster.car_types!=expected||startup.sound_seed!=(round?global:3094055150U))
            throw std::runtime_error("tournament settings or roster draws repeated on round "+std::to_string(round+1));
        if(round==1) {
            // Restart Race and Restart Tournament both reuse the active settings.
            for(const unsigned retry:{1U,0U})
                if(load(retry,roster).sound_seed!=global||roster.car_types!=expected)
                    throw std::runtime_error("tournament restart selected another roster");
        }
        if(!nfsu::apply_career_race_result(career,profile,1,{{1,2,3,4}},0,error))throw std::runtime_error(error);
        global=startup.next_global;
    }
    nfsu::TournamentTrafficRoster new_event;
    if(load(0,new_event).sound_seed==global||new_event.car_types==expected)
        throw std::runtime_error("new tournament did not build fresh settings");
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=2)throw std::runtime_error("retail root required");
        const auto root=nfsu::argument_path(argv[1]);
        const auto types=nfsu::load_car_type_table(root/"Global/GLOBALB.BUN");
        if(!types.ok()||types.records.size()!=35)throw std::runtime_error("retail car table");
        std::ifstream input(root/"Global/GLOBALB.BUN",std::ios::binary);
        std::array<nfsu::TrafficModelRecord,35> records{};
        std::array<unsigned char,0xc90> bytes{};
        for(const auto& type:types.records) {
            input.seekg(static_cast<std::streamoff>(type.offset));
            input.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
            if(!input||!nfsu::decode_traffic_model_record(bytes.data(),bytes.size(),records.at(type.index))||
               records.at(type.index).id!=int(type.index))throw std::runtime_error("traffic decode");
        }
        std::uint32_t random=0;std::vector<int> used;unsigned index=0;
        for(const auto& row:kNativeTrafficModels) {
            if(row[2]==0) {used.clear();random=row[1];}
            if(random!=row[3])throw std::runtime_error("retained traffic random input");
            const auto choice=nfsu::choose_traffic_model(records.data(),records.size(),row[0],used.data(),used.size(),random);
            if(choice.id!=int(row[4])||choice.retries!=row[5]||choice.skin!=int(row[7])||random!=row[8])
                throw std::runtime_error("native traffic choice row "+std::to_string(index));
            used.push_back(choice.id);++index;
        }
        // Event 19 (track 1001). The capture records saved settings, the
        // roster IDs and sound RNG. The constructor seed comes from 41F7C9.
        random=nfsu::authored_race_roster_seed(0x1eda9271U);
        if(random!=0x53a88c2cU)throw std::runtime_error("career settings and name draws");
        used.clear();
        for(const int model:{27,28,21,23,24,31,31,24,21,23,24,27}) {
            const auto choice=nfsu::choose_traffic_model(records.data(),records.size(),1001,used.data(),used.size(),random);
            if(choice.id!=model)throw std::runtime_error("recorded career traffic roster");
            used.push_back(choice.id);
        }
        const auto startup=nfsu::race_startup_random(random,1001);
        if(startup.sound_seed!=0x3599f063U||startup.before_world%0x7fffffffU!=0x5940f6daU||
           startup.next_global!=0xa6263eecU)throw std::runtime_error("career sound/world startup draws");
        // TrackStreamer::Init runs after the roster, before sound/world.
        // Native fixture: tools/launch_startup_random.py, no function hooks.
        for(const auto& row:kNativeLaunchRandom) {
            const auto actual=nfsu::race_startup_random(row[1],row[0]);
            if(actual.sound_seed!=row[2]||actual.before_world!=row[3]||actual.next_global!=row[4])
                throw std::runtime_error("native track startup RNG: track "+std::to_string(row[0])+" seed "+std::to_string(row[1]));
        }
        // Intro career entry, before setup and after the sound/world draws.
        // Captured from PC game logic on the Vita port in an isolated profile.
        {
            nfsu::IntroGrid intro;
            std::string problem;
            GridProgress progress;
            if(!nfsu::load_race_grid(root,0,"INTEGRA",1,intro,problem,nullptr,nullptr,0,
                nfsu::GridPlayerVisuals::load_with_scene,nullptr,std::nullopt,0x27099413U,nullptr,&progress))
                throw std::runtime_error(problem);
            progress.check_banks("grid",intro.actors.size()-1);
            progress.check_banks("traffic",intro.traffic.size());
            if(progress.phases.front()!="grid setup"||progress.phases.back()!="grid prepared"||
               !intro.setup||!intro.setup->authenticated_inputs)
                throw std::runtime_error("grid progress or authenticated setup missing");
            // An abort in a solo traffic frame must not publish a partial roster.
            nfsu::SupportedRaceSelection race;
            if(!nfsu::supported_race_selection(1,0,race))throw std::runtime_error("missing solo race");
            progress.cancel_at="traffic frame";
            bool cancelled=false;
            try {
                nfsu::load_quick_race_traffic(root,race,1,intro.traffic,problem,0x60000000U,&progress);
            } catch(const GridProgress::Cancel&) {cancelled=true;}
            if(!cancelled)throw std::runtime_error("solo traffic frame cancellation missing: "+problem);
            std::vector<int> ids;
            for(const auto& actor:intro.traffic)ids.push_back(int(actor.assets.car_type));
            if(!intro.startup_random || ids!=std::vector<int>{28,27,31,23,24,21} ||
               intro.startup_random->before_world!=0x70e6692bU ||
               intro.startup_random->next_global!=0xcb6b0a13U)
                throw std::runtime_error("intro did not use the career traffic stream");
            nfsu::IntroGrid reference;
            if(!nfsu::load_race_grid(root,0,"INTEGRA",1,reference,problem,nullptr,nullptr,0,
                nfsu::GridPlayerVisuals::prepare,nullptr,std::nullopt,0x27099413U))
                throw std::runtime_error(problem);
            for(std::size_t i=0;i<intro.actors.size();++i)
                if(intro.actors[i].config.role==nfsu::Event0Role::opponent)
                    compare_grid_payload(intro.actors[i],reference.actors.at(i));
            for(std::size_t i=0;i<intro.traffic.size();++i)
                compare_grid_payload(intro.traffic[i],reference.traffic.at(i));
            // GNDE69 and the PC-derived port agree on all four standing
            // cars. Particularly sensitive to lateral drift on the slope.
            constexpr float height[]={56.323498F,56.343544F,56.374355F,56.340134F};
            if(intro.actors.size()!=4)throw std::runtime_error("intro grid size");
            for(unsigned i=0;i<4;++i) {
                const auto& car=intro.actors[i];
                auto session=std::make_unique<nfsu::RaceSession>(intro.course,car.placement_spec,
                    nfsu::RaceSteering::baseline,car.hull);
                if(!session->start(problem,&car.pose,75.F/90,0,0,215.F/30))
                    throw std::runtime_error(problem);
                const auto& parked=session->car();
                if(std::abs(parked.position.x-car.pose.ground.x)>.0002 ||
                   std::abs(parked.position.y-car.pose.ground.y)>.0002 ||
                   std::abs(parked.position.z-height[i])>.0002 ||
                   parked.velocity.x!=0||parked.velocity.y!=0||parked.angular_velocity.z!=0)
                    throw std::runtime_error("stationary intro car moved before countdown");
            }
        }
        // First launch uses the port's initial global stream, not a seed
        // captured after spending an arbitrary time in the reference menu.
        {
            nfsu::IntroGrid intro;
            std::string problem;
            auto entry=[&](std::uint32_t seed) {
                if(!nfsu::load_race_grid(root,0,"INTEGRA",1,intro,problem,nullptr,nullptr,0,
                    nfsu::GridPlayerVisuals::load_with_scene,nullptr,std::nullopt,seed))
                    throw std::runtime_error(problem);
                if(!intro.startup_random)throw std::runtime_error("intro setup stream missing");
                std::vector<int> ids;
                for(const auto& actor:intro.traffic)ids.push_back(int(actor.assets.car_type));
                return ids;
            };
            const auto first=entry(0x12345678U);
            const auto next=intro.startup_random->next_global;
            if(first!=std::vector<int>{24,31,28,21,27,23}||entry(next)==first)
                throw std::runtime_error("intro first entry or subsequent setup did not advance");
        }
        quick_traffic(root);
        tournament_traffic(root);
        std::cout<<"PASS original weighted traffic, duplicate retries, skin/RNG and tournament transitions: "<<index<<" rows\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
