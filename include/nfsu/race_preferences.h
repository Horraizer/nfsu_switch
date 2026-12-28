#pragma once
#include "nfsu/deko_scene_target.h"
#include <istream>
#include <ostream>
#include <string>

namespace nfsu {
struct RacePresentationOptions {
    bool motion_blur=true;
    bool low_car_reflections=false;
    bool road_reflections=true;
    bool metric_speed=false;
    std::uint32_t race_height=0; // Auto follows handheld/docked mode.
    bool diagnostic_logs=false;
    int camera_pov=0;
    bool manual_transmission=false;
    bool quality_mode=false;
    bool portable=false; // Determined by the frontend, never read from disk.

    void apply_platform(bool handheld_only) {
        portable=handheld_only;
        if(!portable)return;
        race_height=0;
        motion_blur=quality_mode;
        low_car_reflections=!quality_mode;
        road_reflections=true;
    }
    unsigned rows() const {return portable?4:7;}
    unsigned transmission_row() const {return portable?1:6;}
    void adjust(unsigned row,bool docked,bool backwards) {
        if(row==transmission_row())manual_transmission=!manual_transmission;
        else if(portable) {
            if(row==0) {quality_mode=!quality_mode;apply_platform(true);}
            if(row==2)metric_speed=!metric_speed;
            if(row==3)diagnostic_logs=!diagnostic_logs;
        } else switch(row) {
        case 0: motion_blur=!motion_blur;break;
        case 1: low_car_reflections=!low_car_reflections;break;
        case 2: road_reflections=!road_reflections;break;
        case 3: metric_speed=!metric_speed;break;
        case 4: race_height=cycle_race_resolution(race_height,docked,backwards);break;
        case 5: diagnostic_logs=!diagnostic_logs;break;
        }
    }
};

inline bool read_race_preferences(std::istream& file,RacePresentationOptions& options) {
    unsigned version,blur,car,road,metric,height=0;
    if(!(file>>version>>blur>>car>>road>>metric) ||
       version<1 || version>5 || blur>1 || car>1 || road>1 || metric>1)
        return false;
    if(version>=2 && (!(file>>height) || !nfsu::valid_race_resolution(height)))
        return false;
    std::string logs,extra;
    if(version>=3 && (!(file>>logs) || (logs!="0"&&logs!="1")))return false;
    int pov=0;
    if(version>=4 && (!(file>>pov) || pov<0 || pov>2))return false;
    unsigned manual=0,quality=0;
    if(version>=5 && (!(file>>manual>>quality)||manual>1||quality>1))return false;
    if(file>>extra)return false;
    options={blur!=0,car!=0,road!=0,metric!=0,height,logs=="1",pov,manual!=0,quality!=0};
    return true;
}

inline void write_race_preferences(std::ostream& file,const RacePresentationOptions& options) {
    file<<"5 "<<options.motion_blur<<' '<<options.low_car_reflections<<' '
        <<options.road_reflections<<' '<<options.metric_speed<<' '<<options.race_height<<' '
        <<options.diagnostic_logs<<' '<<options.camera_pov
        <<' '<<options.manual_transmission<<' '<<options.quality_mode<<'\n';
}

} // namespace nfsu
