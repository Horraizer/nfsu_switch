#include "nfsu/race_preferences.h"
#include <sstream>
#include "nfsu/deko_overlay_upload.h"
#include "nfsu/deko_scene_target.h"
#include <iostream>
#include <utility>

int main() {
    using namespace nfsu;
    RacePresentationOptions prefs;
    std::istringstream legacy("4 1 0 0 1 1080 1 2");
    if(!read_race_preferences(legacy,prefs)||prefs.manual_transmission||prefs.quality_mode||
       prefs.camera_pov!=2||prefs.rows()!=7||!prefs.metric_speed||prefs.road_reflections)return 1;
    prefs.adjust(6,true,false);
    if(!prefs.manual_transmission||prefs.race_height!=1080)return 1;
    if(deko_split_scene_height(prefs.race_height)!=720||prefs.race_height!=1080||
       deko_split_scene_height(0)!=720||deko_split_scene_height(540)!=540||
       deko_split_scene_height(720)!=720)return 1;
    prefs.apply_platform(true);
    if(prefs.rows()!=4||prefs.motion_blur||!prefs.low_car_reflections||
       !prefs.road_reflections||prefs.race_height)return 1;
    prefs.adjust(0,false,false);
    std::stringstream saved;
    write_race_preferences(saved,prefs);
    RacePresentationOptions loaded;
    if(!read_race_preferences(saved,loaded))return 1;
    loaded.apply_platform(true);
    if(!loaded.manual_transmission||!loaded.quality_mode||!loaded.motion_blur||
       loaded.low_car_reflections||!loaded.diagnostic_logs||loaded.camera_pov!=2)return 1;
    loaded.adjust(1,false,true);
    if(loaded.manual_transmission||!loaded.quality_mode)return 1;
    for(const char* invalid:{"5 1 0 1 1 0 1 2 1","5 1 0 1 1 0 1 2 2 1","5 1 0 1 1 0 1 2 0 1 extra"}) {
        std::istringstream malformed(invalid);
        if(read_race_preferences(malformed,loaded))return 1;
    }
    // Reproduce the post-finish image/staging pressure observed on Switch.
    // Every source row must be copied exactly once with bounded live staging.
    for(const auto size : {std::pair<unsigned,unsigned>{2048,2368},{4096,4096},{73,131},{1,1}}) {
        unsigned rows=0;std::uint64_t bytes=0;
        while(rows<size.second) {
            const auto stripe=deko_overlay_stripe(size.first,size.second,rows);
            if(stripe.first_row!=rows||!stripe.rows||stripe.rows>64||
               stripe.row_pitch!=size.first*4||stripe.bytes!=stripe.rows*stripe.row_pitch||
               stripe.bytes>1024*1024||UINT64_C(272994304)+stripe.bytes>UINT64_C(289869824))return 1;
            rows+=stripe.rows;bytes+=stripe.bytes;
        }
        if(rows!=size.second||bytes!=std::uint64_t(size.first)*size.second*4||
           deko_overlay_stripe(size.first,size.second,rows).rows)return 1;
    }
    for(const auto size : {std::pair<unsigned,unsigned>{0,1},{1,0},{4097,1},{1,4097}})
        if(deko_overlay_stripe(size.first,size.second,0).rows)return 1;
    DekoSceneTarget target;
    const auto check = [](bool ok, const char* message) {
        if (!ok) std::cerr << "FAIL: " << message << '\n';
        return ok;
    };
    for (const bool presentation : {false, true}) {
        for (const bool docked : {false, true}) {
            const auto automatic = deko_effective_scene_height(0,docked,presentation);
            if (!check(automatic == (presentation && !docked ? 540U : 720U),
                       "automatic mode target mismatch") ||
                !check(plan_deko_scene_target(1280,720,presentation,automatic,target) &&
                       target.height == automatic, "automatic mode target refused")) return 1;
            for (const auto explicit_height : {720U,540U,450U,360U})
                if (!check(deko_effective_scene_height(explicit_height,docked,presentation) ==
                           explicit_height, "CLI override changed with mode")) return 1;
        }
    }
    for (const auto docked : {false,true,false}) {
        const auto selected = deko_effective_scene_height(0,docked,true);
        if (!check(plan_deko_scene_target(1280,720,true,selected,target) &&
                   target.height == (docked ? 720U : 540U) &&
                   target.upscale == !docked, "mode transition retained stale target")) return 1;
    }
    if (!check(cycle_race_resolution(720,true,false)==1080 &&
               cycle_race_resolution(1080,true,false)==0 &&
               cycle_race_resolution(0,true,true)==1080 &&
               cycle_race_resolution(720,false,false)==0 &&
               cycle_race_resolution(1080,false,false)==540 &&
               deko_effective_scene_height(1080,false,true)==540 &&
               deko_effective_scene_height(1080,true,false)==720 &&
               deko_effective_scene_height(1080,true,true)==1080 &&
               plan_deko_scene_target(1280,720,true,1080,target) &&
               target.width==1920 && target.height==1080 && !target.upscale &&
               target.output_width==1920 && target.output_height==1080,
               "1080p must render and present natively in docked mode only")) return 1;
    for (const auto height : {720U, 540U, 450U, 360U}) {
        if (!check(plan_deko_scene_target(1280,720,true,height,target), "valid target refused") ||
            !check(target.height == height && target.width * 9 == height * 16,
                   "target changes aspect ratio") ||
            !check(target.output_width==1280 && target.output_height==720,"legacy output changed") ||
            !check(target.upscale == (height != 720), "native path gained a blit")) return 1;
    }
    // Diagnostic applications keep their original dimensions and capture
    // contract. The race's explicit 720 setting also works with --panel.
    if (!check(plan_deko_scene_target(640,480,false,0,target) &&
               target.width == 640 && target.height == 480 && !target.upscale, "offscreen default") ||
        !check(plan_deko_scene_target(1280,720,false,720,target) && !target.upscale,
               "native panel refused")) return 1;
    for (const auto height : {540U,450U,360U,1080U,1U,480U,721U,0xffffffffU}) {
        if (!check(!plan_deko_scene_target(1280,720,false,height,target), "scaled capture accepted") ||
            !check(target.width == 0 && target.height == 0 && !target.upscale,
                   "refusal retained stale target")) return 1;
    }
    if (!check(!plan_deko_scene_target(1024,768,true,540,target), "stretched camera accepted") ||
        !check(!plan_deko_scene_target(0,720,true,0,target), "empty target accepted") ||
        !check(!plan_deko_scene_target(16385,720,true,0,target), "oversized target accepted") ||
        !check(!plan_deko_scene_target(1280,720,true,480,target), "unknown scale accepted")) return 1;
    for (const char* text : {"720","540","450","360"}) {
        std::uint32_t height = 0;
        if (!check(deko_parse_scene_height(text,height) &&
                   plan_deko_scene_target(1280,720,true,height,target), "CLI target mismatch")) return 1;
    }
    for (const char* text : {"", "540x", "0540", "-360", "720 ", "0", "480"}) {
        std::uint32_t height = 720;
        if (!check(!deko_parse_scene_height(text,height) && height == 720, "invalid CLI changed mode")) return 1;
    }
    std::uint32_t height = 720;
    if (!check(!deko_parse_scene_height(nullptr,height) && height == 720, "missing CLI value accepted")) return 1;
    std::cout << "PASS: native/capture identity, scaled aspect, rejected targets and CLI\n";
    return 0;
}
