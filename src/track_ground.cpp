#include "nfsu/track_ground.h"
#include "nfsu/vehicle_track.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace nfsu {
#include "car_shadow_ground.inc"
float track_bottom_out(const TrackContactWorld* world,const VehicleVec3& position,
                      TrackGroundCache& cache,unsigned& surface,float impulse) {
    if(!(impulse>.6F) || !std::isfinite(impulse))return 0;
    if(!surface && world && world->valid) {
        TrackContact hit;
        // 440C48 returns road material 1 when both terrain projections miss.
        surface=query_track_ground(*world,position,cache,hit)
            ? world->collision.polygons[hit.polygon].unknown0[2] : 1U;
    }
    if(surface>28)return 0;
    const bool soft=surface==13 || surface==14 || surface>=17;
    const float low=surface==0?50.F:soft?.6F:1.F;
    const float high=surface==0?100.F:soft?3.F:2.F;
    return std::clamp((impulse-low)/(high-low),0.F,1.F);
}
} // namespace nfsu
