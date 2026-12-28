#pragma once

#include "nfsu/assets.h"
#include <stdexcept>

namespace nfsu {

// Preserve the explicit nxlink override. A configured root that cannot be
// read must be reported before any fallback install is opened.
inline std::string gameplay_asset_root(FileSystemService& files,const std::string* override_root) {
    if(override_root)return *override_root;
    const ConsoleAssetSetup setup;
    const auto config=load_asset_config(files,setup.sd_root,setup.config,setup.default_root);
    if(config.state==AssetConfigState::refused)
        throw std::runtime_error(config.file+": "+config.detail+" "+config.advice);
    return config.root;
}

// Menu presentation owns these choices, including the career pause UI.
inline bool valid_race_dispatch(bool selected,bool panel,bool hud_trace,bool car_shading_seen) {
    return selected || (!panel && !hud_trace && !car_shading_seen);
}

// The NACP field is short. Retain the complete label in the SD journal.
inline std::string startup_trace_identity(const std::string& build,unsigned height,bool boost,
                                           bool profile,const std::string& path) {
    return "build="+build+" baseline=d00d897 diagnostic=r18 requested_height="+std::to_string(height)+
           " boost="+(boost?"on":"off")+" profile="+(profile?"on":"off")+
           " journal="+path+" timing_perturbed=1";
}

} // namespace nfsu
