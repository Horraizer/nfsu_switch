#include "nfsu/race_gpu_scene.h"
#include "nfsu/handling_telemetry.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/arg_path.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace nfsu;
namespace {
void require(bool okay,const std::string& message) {
    if (!okay) throw std::runtime_error("FAIL: "+message);
}
std::string read_text(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary); require(bool(in),"recording read");
    return std::string((std::istreambuf_iterator<char>(in)),{});
}
}
int main(int argc,char** argv) {
    try {
        std::string error;
        require(argc==4 && check_arguments(argc,argv,1,error),"root, stock recording, upgraded recording required");
        const auto root=argument_path(argv[1]);
        const auto stock=read_text(argument_path(argv[2])),upgraded=read_text(argument_path(argv[3]));
        RaceReplay refused;
        require(!refused.load(stock,error,true) && !refused.load(upgraded,error),"cross-setup replay refused");
        RaceGpuScene scene;
        require(scene.load(posix_file_system(),root,error),error);
        std::FILE* stream=std::tmpfile(); require(stream!=nullptr,"temporary telemetry stream");
        struct Close { std::FILE* f; ~Close() { std::fclose(f); } } close{stream};
        std::string stock_state,upgraded_state,upgraded_steps;
        for (int pass=0;pass<3;++pass) {
            RaceRun race;
            const auto levels=pass==0 ? VehicleUpgradeLevels{} : performance1_levels();
            require(race.set_performance_levels(levels,error),error);
            require(race.prepare_metadata(root,error),error);
            require(!race.set_performance_levels(levels,error),"late setup refused");
            require(race.start(root,scene.track(),error),error);
            require(compare_vehicle_handling(race.session().spec().handling,
                    [&]() {
                        VehicleSpec spec; require(load_race_vehicle_spec(root/"Global/GLOBALB.BUN","240SX",levels,spec,error),error);
                        return spec.handling;
                    }())==kVehicleRecordSize,"RaceRun uses selected spec");
            RaceReplay replay; require(replay.load(pass==0 ? stock : upgraded,error,pass!=0),error);
            HandlingTelemetryLog log(pass==2 ? stream : nullptr);
            // Drive past the log capacity. Verify that enabling logging
            // does not affect the simulation or write beyond the limit.
            // The logger samples every sixth tick and emits multiple substeps.
            constexpr auto end=6*(HandlingTelemetryLog::kMaxRows+1);
            for(std::size_t tick=0;tick<end;++tick) {
                require(race.session().timing().step==tick &&
                        race.session().timing().outcome==RaceOutcome::running,"unexpected replay step");
                GamepadFrame pad; require(replay.next(race.session().timing().step,pad,error),error);
                require(race.simulate(pad,error),error);
                require(log.write(race.session(),pad),"telemetry write");
                require(race.commit(error),error);
            }
            const auto state=race.sequence_hash(),steps=race.steps_hash();
            require(!state.empty()&&!steps.empty(),"missing replay state");
            if(pass==0)stock_state=state;
            else if(pass==1) {
                require(stock_state!=state,"upgrade had no effect on recorded state");
                upgraded_state=state;upgraded_steps=steps;
            }else require(state==upgraded_state && steps==upgraded_steps,"logging changed the replay");
            require(pass!=2 || log.rows()==HandlingTelemetryLog::kMaxRows,"bounded replay telemetry");
        }
        std::rewind(stream); char line[4096];
        require(std::fgets(line,sizeof line,stream) && std::fgets(line,sizeof line,stream),"replay telemetry rows");
        require(std::string(line).find("unavailable")!=std::string::npos,"replay wall-clock age unavailable");
        std::cout << "PASS: stock and upgraded setup, deterministic replay with bounded logging on/off\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
