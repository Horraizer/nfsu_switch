#pragma once
#include "nfsu/race_preferences.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace nfsu {
class RacePreferencesFile {
    using Path=std::filesystem::path;
    Path path_,backup_,pending_;
    std::string revision_;
    RacePresentationOptions persistent_;
    bool loaded_=false;

    // Empty means missing or structurally invalid. An I/O failure must
    // prevent a default setting from superseding a temporarily hidden file.
    static std::string read(const Path& path,RacePresentationOptions& options) {
        if(!std::filesystem::exists(path))return {};
        if(!std::filesystem::is_regular_file(path))throw std::runtime_error("Invalid options path");
        const auto size=std::filesystem::file_size(path);
        if(size>1024)return {};
        std::ifstream in(path,std::ios::binary);
        std::string bytes(static_cast<std::size_t>(size),'\0');
        if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||in.peek()!=EOF||in.bad())
            throw std::runtime_error("Cannot read options");
        std::istringstream text(bytes);
        return read_race_preferences(text,options)?bytes:std::string{};
    }
public:
    explicit RacePreferencesFile(const Path& path):path_(path),backup_(path),pending_(path) {
        backup_+=".bak";pending_+=".tmp";
    }
    RacePresentationOptions load(bool road_default) {
        RacePresentationOptions options;
        options.road_reflections=road_default;
        loaded_=false;
        try {
            revision_=read(path_,options);
            if(revision_.empty())revision_=read(backup_,options);
            persistent_=options;
            loaded_=true;
        }catch(const std::exception&) {
            // A readable backup can still drive the UI for this run.
            // Keep writes disabled until a clean reload resolves the fault.
            try {read(backup_,options);}catch(const std::exception&) {}
        }
        return options;
    }
    // Merge each edit into the last verified revision. Launch overrides
    // and unsuccessful writes must not ride along on an unrelated edit.
    bool save_option(unsigned row,const RacePresentationOptions& shown) {
        auto options=persistent_;
        if(shown.portable || row>=shown.rows())return false;
        switch(row) {
        case 0: options.motion_blur=shown.motion_blur;break;
        case 1: options.low_car_reflections=shown.low_car_reflections;break;
        case 2: options.road_reflections=shown.road_reflections;break;
        case 3: options.metric_speed=shown.metric_speed;break;
        case 4: options.race_height=shown.race_height;break;
        case 5: options.diagnostic_logs=shown.diagnostic_logs;break;
        case 6: options.manual_transmission=shown.manual_transmission;break;
        }
        return save(options);
    }
    bool save_camera(int pov) {
        auto options=persistent_;
        options.camera_pov=pov;
        return save(options);
    }
    using Rename=void (*)(const Path&,const Path&);
    bool save(const RacePresentationOptions& options,Rename move=std::filesystem::rename) {
        if(!loaded_)return false;
        try {
            RacePresentationOptions check;
            const auto primary=read(path_,check);
            const auto backup=read(backup_,check);
            if((primary.empty()?backup:primary)!=revision_)return false;
            if(!path_.parent_path().empty())std::filesystem::create_directories(path_.parent_path());
            std::ostringstream encoded;write_race_preferences(encoded,options);
            const auto bytes=encoded.str();
            std::ofstream file(pending_,std::ios::binary|std::ios::trunc);
            file<<bytes;file.close();
            if(!file||bytes.empty()||read(pending_,check)!=bytes)return false;

            // At every rename boundary one parsed-good generation survives.
            if(!primary.empty()) {
                if(std::filesystem::exists(backup_))std::filesystem::remove(backup_);
                move(path_,backup_);
            }else if(std::filesystem::exists(path_))std::filesystem::remove(path_);
            move(pending_,path_);
            if(read(path_,check)!=bytes)return false;
            revision_=bytes;
            persistent_=check;
            return true;
        }catch(const std::exception&) {return false;}
    }
};
}
