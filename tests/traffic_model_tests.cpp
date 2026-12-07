#include "nfsu/traffic_model.h"
#include "nfsu/intro_grid.h"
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
        tournament_traffic(root);
        std::cout<<"PASS original weighted traffic, duplicate retries, skin/RNG and tournament transitions: "<<index<<" rows\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
