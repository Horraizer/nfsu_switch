#include "../switch/race_launch.h"
#include "nfsu/platform_fakes.h"
#include <iostream>

int main() {
    using namespace nfsu;
    FakeFileSystem files;
    files.add_directory("sdmc:/nfsu");
    if(gameplay_asset_root(files,nullptr)!="sdmc:/nfsu")return 1;

    FakeFileSystem moved;
    const std::string cfg="sdmc:/config/nfsu_switch/assets.cfg";
    const std::string text="root = sdmc:/games/nfsu/\r\n";
    moved.add_file(cfg,{text.begin(),text.end()});
    if(gameplay_asset_root(moved,nullptr)!="sdmc:/games/nfsu" || moved.reads().size()!=1)return 2;

    FakeFileSystem broken;
    broken.add_file(cfg,{'b','a','d'});
    const std::string override_root="sdmc:/other";
    if(gameplay_asset_root(broken,&override_root)!=override_root || !broken.reads().empty())return 3;
    try {
        gameplay_asset_root(broken,nullptr);
        return 4;
    }catch(const std::runtime_error& e) {
        if(std::string(e.what()).find(cfg)==std::string::npos)return 5;
    }
    for(bool selected:{false,true}) {
        if(!valid_race_dispatch(selected,false,false,false))return 6;
        if(valid_race_dispatch(selected,true,false,false)!=selected ||
           valid_race_dispatch(selected,false,true,false)!=selected ||
           valid_race_dispatch(selected,false,false,true)!=selected)return 7;
    }
    for(const std::string tag:{"buildA","build-with-a-long-label"}) {
        const auto entry=startup_trace_identity(tag,720,true,false,"trace.log");
        if(entry.rfind("build="+tag+" ",0)!=0 ||
           entry.find("requested_height=720 boost=on profile=off journal=trace.log timing_perturbed=1")==std::string::npos)
            return 8;
    }
    std::cout<<"PASS default, moved, invalid and overridden asset roots and direct flags\n";
}
