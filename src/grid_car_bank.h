#pragma once
#include "nfsu/stock_frame.h"

namespace nfsu {
// Short-lived, synchronous and bound to one immutable installation.
// A deferred wheel or vinyl selection is materialized by preparation.
bool read_race_car_inputs(const std::filesystem::path&,const CarAssets&,
                          StockFrameInputs&,bool tuned,bool dressed,std::string& error);

// Frontend callers publish immutable sources. Borrow common inputs only
// during preparation; the new selection owns its own copy.
bool read_browser_inputs(const std::filesystem::path&,const CarAssets&,StockFrameInputs&,
                         const StockFrameInputs* common,std::string& error);

class GridCarBank {
    const std::filesystem::path root_;
    const bool tuned_;
public:
    explicit GridCarBank(const std::filesystem::path& root,bool tuned):root_(root),tuned_(tuned){}
    GridCarBank(const GridCarBank&)=delete;
    GridCarBank& operator=(const GridCarBank&)=delete;
    StockFrameInputs inputs;
    StockFrameGeometryCache geometry;
    bool load(const CarAssets&,std::string& error);
};
}
