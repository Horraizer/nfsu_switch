#include "nfsu/race_human_road.h"
#include "nfsu/race_session.h"
#include "nfsu/race_setup.h"
#include "nfsu/ai_powertrain.h"
#include <algorithm>
#include <cstring>

namespace nfsu {
bool RaceControllerRoads::load(const std::filesystem::path& path,int direction,const GapTarget* gaps) {
    std::vector<unsigned char> image;
    const auto track=load_race_route_track(path,image);
    if(!track.ok()||!parse_racing_line_image(image.data(),image.size(),{},lines))return false;
    // Gap timing selects its own direction from the original lane columns.
    // Reuse the parse before the controller swaps those columns for reverse.
    if(gaps&&!gaps->map.build(track,gaps->route,lines,gaps->category))return false;
    bool found=false;
    for(std::size_t pos=0;pos+8<=image.size();) {
        std::uint32_t id,size;std::memcpy(&id,image.data()+pos,4);std::memcpy(&size,image.data()+pos+4,4);pos+=8;
        if(size>image.size()-pos)return false;
        if(id==0x34122U){if(found||!ai_road_events(image.data()+pos,size,events))return false;found=true;}
        pos+=size;
    }
    if(!found)return false;
    std::string projection_error;
    if(!ai_road_initialize(track,lines,events,projection_error)) {
        return false;
    }
    if(!ai_road_orient(lines,direction))return false;
    // Keep file-order events and matching file-order point references.
    for(const auto& r:lines.routes)reverse[unsigned(r.index)]=r.reverse;
    return true;
}

VehicleRoadResetSource HumanRoadPlacement::bind(const RacingLineTrack& lines,AiRoadContext& context,int direction,bool drag) {
    if(!context.selected)return {};
    road_=lines.find(context.road.route);
    context_=&context;direction_=direction;drag_=drag;
    return {this,0,[](void* ptr,unsigned,const VehicleState& car,const RaceProgress&,std::int32_t,VehicleRoadResetPoint& target) {
        const auto& source=*static_cast<HumanRoadPlacement*>(ptr);
        const auto index=source.context_->road.point;
        if(!source.road_||index>=source.road_->points.size())return false;
        const auto& point=source.road_->points[index];
        const auto* forward=source.direction_?point.backward:point.forward;
        const float sign=source.direction_?-1.F:1.F;
        float offset=0;
        if(source.drag_) {
            const int lane=ai_road_nearest_lane(*source.road_,index,
                {float(car.position.x),float(car.position.y),float(car.position.z)});
            if(lane>=11)offset=point.lane_offset[unsigned(lane-11)];
            if(source.direction_)offset*=point.forward[0]*point.backward[0]+point.forward[1]*point.backward[1];
        }
        target.position={point.position[0]+forward[1]*offset,point.position[1]-forward[0]*offset,
                         point.height+sign*point.unknown_2c*offset};
        target.forward={sign*forward[0],sign*forward[1]};
        return true;
    },[](void* ptr,unsigned,const VehicleState&,const RaceProgress&,std::int32_t) {
        auto& source=*static_cast<HumanRoadPlacement*>(ptr);
        // RealController virtual+10 (59BD50) republishes the raw seed.
        if(!source.drag_)source.context_->human_seed=source.context_->road;
    }};
}

bool race_human_road_inputs(const RaceSession& race,int direction,int category,float half_width,
                            AiRoadContextInput& input,AiRoadPolicyInput& policy) {
    const auto& car=race.car();
    const float length=race.course().route.spline.path_length;
    const auto& coordinate=race.progress().coordinate;
    input.selection.position={float(car.position.x),float(car.position.y),float(car.position.z)};
    input.selection.progress=direction?length-coordinate.distance:coordinate.distance;
    input.closed_length=race.course().route.point_to_point?0.F:length;
    input.body_width=half_width;input.back_margin=24;
    input.controller_kind=1;input.ride_category=category;
    AiRoadHorizons horizons;
    if(!ai_road_horizons(car.owner_speeds.magnitude,2,2,horizons))return false;
    input.initial_horizon=horizons.initial;input.retained_horizon=horizons.retained;
    // 59C7B0 uses the published body axis through 10 MPH and velocity
    // above it. Actor+818/+81C already follow the race spline direction.
    const auto& q=car.orientation;
    const auto& forward=car.rigid_body_ready?car.owner_motion.axes[0]:
        AiDriverPoint{{float(1-2*(q.y*q.y+q.z*q.z)),float(2*(q.x*q.y+q.w*q.z)),float(2*(q.x*q.z-q.w*q.y))}};
    const bool moving=car.owner_speeds.magnitude*2.237F>10.F;
    const float x=moving?float(car.velocity.x):forward[0],y=moving?float(car.velocity.y):forward[1];
    const float dot=x*coordinate.tangent[0]+y*coordinate.tangent[1];
    policy.policy=AiRoadDecisionPolicy::human;policy.role=1;
    policy.direction=dot>0?direction:1-direction;
    return true;
}

bool HumanRaceRoad::start(const VehicleSpec& spec,const VehicleHull& hull) {
    float rating=0,slip=0;
    if(hull.points.empty()||!ai_setup_performance(spec.handling,rating,slip))return false;
    const auto bounds=std::minmax_element(hull.points.begin(),hull.points.end(),
        [](const auto& a,const auto& b){return a[1]<b[1];});
    half_width_=.5F*((*bounds.second)[1]-(*bounds.first)[1]);
    context_={};policy_={};context_.category=category_=int(race_performance_category(rating));
    return true;
}

bool HumanRaceRoad::update(const RaceControllerRoads& roads,int direction,RaceSession& race) {
    AiRoadContextInput input;AiRoadPolicyInput policy;AiRoadContextResult result;
    // RealController virtual44/48 decisions do not consume the world RNG.
    std::uint32_t unused=0;
    if(!race_human_road_inputs(race,direction,category_,half_width_,input,policy)||
       !ai_road_update_context(roads.lines,roads.events,roads.reverse,input,policy,policy_,unused,context_,result))return false;
    race.set_human_reset_source(placement_.bind(roads.lines,context_,direction,false));
    return true;
}
}
