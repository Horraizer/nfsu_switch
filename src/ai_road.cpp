#include "nfsu/ai_road.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace nfsu {
void AiRoadPolicy::pass_racer_event(const AiRoadEvent& event,unsigned id) noexcept {
    // 462A00 uses the marker byte at +08, independently of the event type at +0B.
    if(event.marker==1)speed_override_ticks=10000; // retail6B735C: 2.5 seconds
    if(marker==static_cast<int>(id))marker=-1;
}
bool AiRoadPolicy::speed_override_active() const noexcept {
    return speed_override_ticks!=0&&speed_override_ticks!=std::numeric_limits<int>::max();
}
void AiRoadPolicy::advance_speed_override(float frame_seconds) noexcept {
    if(!speed_override_active())return;
    // 586640 truncates after multiplying with the game's single-precision x87 control word.
    const float ticks=frame_seconds*4000.F;
    if(ticks>=speed_override_ticks)speed_override_ticks=0;
    else if(ticks>0)speed_override_ticks-=static_cast<int>(ticks);
}
namespace {
void reverse_point(RoutePoint& p) {
    for(unsigned k=0;k<2;++k)std::swap(p.forward[k],p.backward[k]);
    std::swap(p.distance_to_next,p.distance_to_previous);
    std::swap(p.unknown_24,p.unknown_28);
    p.unknown_2c=-p.unknown_2c;
    std::swap(p.unknown_30,p.unknown_34);
    for(unsigned k=0;k<5;++k) {
        std::swap(p.driving_offset[k],p.driving_offset[k+5]);
        std::swap(p.speed[k],p.speed[k+5]);
    }
    for(unsigned k=0;k<6;++k) {
        std::swap(p.lane_offset[k],p.lane_offset[k+6]);
        std::swap(p.speed[k+11],p.speed[k+17]);
    }
}
bool opposite_geometry(const Route& route,const AiRoadPolicyInput& policy) {
    return policy.policy==AiRoadDecisionPolicy::human&&route.category_columns_reversed!=(policy.direction==1);
}
void load_cell(const Route& route,unsigned point,bool reverse,const AiRoadPolicyInput& policy,AiPathRoadPoint& cell) {
    const bool flip=opposite_geometry(route,policy);
    cell.point=route.points[point];cell.point_index=static_cast<std::uint16_t>(point);
    cell.reverse=reverse!=flip;cell.category_columns_reversed=route.category_columns_reversed!=flip;
    if(flip)reverse_point(cell.point);
}
}
bool ai_road_orient(RacingLineTrack& track,int direction) noexcept {
    if(direction!=0 && direction!=1)return false;
    if(!direction)return true;
    for(auto& route:track.routes) {
        // Reverse virtual5A7020 traverses opposite to5A6F50; no reindexing
        // of event targets or authored route point identities is involved.
        route.reverse=!route.reverse;
        route.category_columns_reversed=!route.category_columns_reversed;
        for(unsigned k=0;k<5;++k)std::swap(route.category_enabled[k],route.category_enabled[k+5]);
        for(unsigned k=0;k<6;++k)std::swap(route.lane_enabled[k],route.lane_enabled[k+6]);
        for(auto& p:route.points)reverse_point(p);
    }
    return true;
}
namespace {
float random_unit(std::uint32_t& state) {
    //4216F0 returns the old seed modulo INT_MAX before publishing the xor step.
    const auto sample=state%0x7fffffffU;
    const auto x=state^0x1d872b41U;
    const auto y=(x>>5)^x;
    state=(y<<27)^y^x;
    return static_cast<float>(sample)*4.656612873077393e-10F;
}
}
bool ai_road_events(const unsigned char* data,std::size_t size,std::vector<AiRoadEvent>& out) noexcept {
    if((size&&!data)||size%32||size/32>255)return false;
    try {
        std::vector<AiRoadEvent> next;next.reserve(size/32);
        for(std::size_t at=0;at<size;at+=32) {
            AiRoadEvent e;std::uint32_t bits=0;
            for(unsigned k=0;k<4;++k)bits|=std::uint32_t(data[at+k])<<(8*k);
            std::memcpy(&e.progress,&bits,4);
            e.target_point=std::uint16_t(data[at+4]|(unsigned(data[at+5])<<8));
            e.source_point=std::uint16_t(data[at+6]|(unsigned(data[at+7])<<8));
            e.source_route=data[at+10];
            e.marker=data[at+8];e.target_route=data[at+9];e.type=data[at+11];
            e.traffic_type=data[at+12];
            e.direction=data[at+13];e.disabled=data[at+15];
            e.context_flag=data[at+16];
            const auto word=[&](unsigned off){std::uint32_t value=0;for(unsigned k=0;k<4;++k)value|=std::uint32_t(data[at+off+k])<<(8*k);return value;};
            e.obstacle_type=word(20);
            const auto enter=word(24),leave=word(28);
            std::memcpy(&e.obstacle_enter,&enter,4);std::memcpy(&e.obstacle_leave,&leave,4);
            if(!std::isfinite(e.progress)||e.target_route>127)return false;
            next.push_back(e);
        }
        out=std::move(next);return true;
    }catch(...){return false;}
}
bool ai_road_initialize(const RaceRouteTrack& track,RacingLineTrack& lines,
                        std::vector<AiRoadEvent>& events,std::string& error) {
    TrackPathSpline spline;
    if(!build_track_path_spline(track,false,spline,error))return false;
    auto next_lines=lines;auto next_events=events;
    for(auto& route:next_lines.routes) {
        if(route.points.empty()){error="AI route has no points";return false;}
        TrackPathCoordinate coordinate; // native null node pointer
        update_track_path_coordinate(spline,track,coordinate,route.points.front().position);
        float previous=coordinate.distance;
        float low[2]={spline.path_length,spline.path_length},high[2]={0,0};
        unsigned bucket=0;bool wrapped=false;
        for(std::size_t i=1;i<route.points.size();++i) {
            update_track_path_coordinate(spline,track,coordinate,route.points[i].position);
            const float distance=coordinate.distance;
            if(!std::isfinite(distance)){error="AI road projection is not finite";return false;}
            if(std::abs(distance-previous)>spline.path_length*.5F){bucket^=1;wrapped=true;}
            previous=distance;low[bucket]=std::min(low[bucket],distance);high[bucket]=std::max(high[bucket],distance);
        }
        route.progress_begin=wrapped?std::max(low[0],low[1]):low[0];
        route.progress_end=wrapped?std::min(high[0],high[1]):high[0];
    }
    TrackPathCoordinate coordinate;
    for(auto& event:next_events) {
        const auto* route=next_lines.find(event.source_route);
        if(!route||event.source_point>=route->points.size()){error="AI event source point is absent";return false;}
        update_track_path_coordinate(spline,track,coordinate,route->points[event.source_point].position);
        if(!std::isfinite(coordinate.distance)){error="AI event projection is not finite";return false;}
        event.progress=coordinate.distance;
    }
    lines=std::move(next_lines);events=std::move(next_events);return true;
}
bool ai_traffic_road_decide(unsigned type,std::uint32_t& rng) noexcept {
    if(type==2)return true;
    return type==4&&random_unit(rng)<.5F;
}
bool ai_road_decide(const AiRoadEvent& event,unsigned id,const AiRoadPolicyInput& input,
                    AiRoadPolicy& state,std::uint32_t& rng,bool& take) noexcept {
    if(id>=255)return false;
    const bool human=input.policy==AiRoadDecisionPolicy::human;
    if(input.policy!=AiRoadDecisionPolicy::racer&&input.policy!=AiRoadDecisionPolicy::traffic&&!human)return false;
    const bool traffic=input.policy==AiRoadDecisionPolicy::traffic;
    if(!traffic) {
        if(!std::isfinite(input.race_seconds))return false;
        for(float v:input.probabilities)if(!std::isfinite(v))return false;
    }
    if((input.direction==1)!=(event.direction==1)||event.type==3){take=false;return true;}
    for(auto slot:state.cache)if((slot&1)&&((slot>>2)&255)==id){take=(slot&2)!=0;return true;}
    // Racer type9 creates a separate action. Traffic's accepted-event virtual
    //549130 is a no-op; its type9 callback is evaluated but never cached.
    if(event.type==9&&!traffic&&!human)return input.obstacle_decision&&input.obstacle_decision(input.obstacle_context,event,take);
    auto next=state;auto next_rng=rng;bool selected=false;
    // RealController virtual44 (59C820) has no random or obstacle read.
    if(human)selected=event.type==2||event.type==8;
    else if(traffic)selected=ai_traffic_road_decide(event.traffic_type,next_rng);
    else if(event.type==2||(event.type==8&&input.role==1))selected=true;
    else if(event.type==5||event.type==7||event.disabled)selected=false;
    else if(input.decision_start==-1?input.race_time_hold:
            static_cast<float>(input.decision_start)>=input.race_seconds)selected=false;
    else {
        const float sample=random_unit(next_rng);
        if(event.type==4)selected=sample<.5F;
        else if(sample<=input.probabilities[0])selected=event.type==1;
        else if(sample<=input.probabilities[1]||sample>input.probabilities[2])selected=event.type==0;
    }
    if(!traffic&&!human&&selected&&event.marker==2)next.marker=static_cast<int>(id);
    if(event.type==9){state=next;rng=next_rng;take=selected;return true;}
    auto slot=std::find_if(next.cache.begin(),next.cache.end(),[](auto value){return !(value&1);});
    // Source relies on expiration keeping a free slot; never write before the
    // cache array if that caller contract is violated.
    if(slot==next.cache.end())return false;
    *slot=(*slot&0xfffffc01U)|(id<<2)|(selected?2U:0U)|1U;
    state=next;rng=next_rng;take=selected;return true;
}
bool ai_road_expire(const std::vector<AiRoadEvent>& events,float progress,float length,
                    bool circuit,bool same_direction,float retain_distance,AiRoadPolicy& state) noexcept {
    if(!std::isfinite(progress)||!std::isfinite(length)||!std::isfinite(retain_distance)||
       (circuit&&length<=0))return false;
    auto next=state;
    for(auto& slot:next.cache)if(slot&1) {
        const auto id=(slot>>2)&255;if(id>=events.size())return false;
        float delta=events[id].progress-progress;
        if(circuit) {
            if(delta<length*-.5F)delta+=length;
            else if(delta>length*.5F)delta-=length;
        }
        if(!same_direction)delta=-delta;
        if(delta< -retain_distance)slot&=~1U;
    }
    state=next;return true;
}
AiRoadAdvance ai_road_next(const RacingLineTrack& track,const std::vector<AiRoadEvent>& events,
                          bool reverse,const AiRoadPolicyInput& input,AiRoadPolicy& policy,
                          std::uint32_t& rng,AiRoadCursor& cursor,bool& junction) noexcept {
    if(cursor.route<0||cursor.route>=128)return AiRoadAdvance::unsupported;
    const auto* route=track.find(cursor.route);
    if(!route||cursor.point>=route->points.size())return AiRoadAdvance::unsupported;
    const auto& point=route->points[cursor.point];auto next_policy=policy;auto next_rng=rng;
    for(auto id:{point.event_a,point.event_b}) {
        if(id==255)break; // original list ends at the first sentinel
        if(id>=events.size())return AiRoadAdvance::unsupported;
        const auto& event=events[id];
        // 5A53C0 compares the endpoint against the direction virtual.
        if(event.type==3&&event.direction==input.direction){policy=next_policy;rng=next_rng;return AiRoadAdvance::end;}
        bool take=false;
        if(!ai_road_decide(event,id,input,next_policy,next_rng,take))return AiRoadAdvance::unsupported;
        if(take) {
            if(event.target_route>=128)return AiRoadAdvance::unsupported;
            const auto* target=track.find(event.target_route);
            if(!target||event.target_point>=target->points.size())return AiRoadAdvance::unsupported;
            cursor={event.target_route,event.target_point};junction=true;
            policy=next_policy;rng=next_rng;return AiRoadAdvance::advanced;
        }
    }
    const int next=int(cursor.point)+(reverse?-1:1);
    policy=next_policy;rng=next_rng;
    if(next<0||next>=static_cast<int>(route->points.size()))return AiRoadAdvance::end;
    cursor.point=static_cast<std::uint16_t>(next);junction=false;return AiRoadAdvance::advanced;
}

namespace {
bool road_category(int category) {return (category>=0&&category<5)||(category>=11&&category<=16);}
unsigned road_slot(int category) {return category<5?0:unsigned(category-10);}
float authored_lane(const RoutePoint& p,int category) {
    return category<5?p.driving_offset[category]:p.lane_offset[category-11];
}
float clamp_offset(const RoutePoint& p,int category,float value) {
    const float margin=category<5?3.F:1.F;
    const float lateral=authored_lane(p,category);
    const float lower=static_cast<float>(margin-(p.unknown_24+lateral));
    const float upper=static_cast<float>((p.unknown_28-lateral)-margin);
    return std::min(upper,std::max(lower,value));
}
float junction_offset(const RoutePoint& from,const RoutePoint& to,int category) {
    // 5A5F80 projects the old authored lane into the new point's basis.
    const float lane=authored_lane(from,category);
    const float x=static_cast<float>(from.position[0]+lane*from.forward[1]);
    const float y=static_cast<float>(from.position[1]-lane*from.forward[0]);
    return (x-to.position[0])*to.forward[1]-
           (y-to.position[1])*to.forward[0]-authored_lane(to,category);
}
float projected_distance(const RoutePoint& from,const RoutePoint& to) {
    return static_cast<float>((to.position[1]-from.position[1])*from.forward[1]+
                             (to.position[0]-from.position[0])*from.forward[0]);
}
}
int ai_road_nearest_lane(const Route& route,unsigned point,const AiDriverPoint& position,
                         int first,int last) noexcept {
    if(point>=route.points.size())return -1;
    for(float value:position)if(!std::isfinite(value))return -1;
    const auto& p=route.points[point];
    const float lateral=(position[0]-p.position[0])*p.forward[1]-(position[1]-p.position[1])*p.forward[0];
    int selected=-1;float best=9.0e9F; //native50061C46
    for(unsigned i=0;i<6;++i) {
        const int category=int(i)+11;
        if(!route.lane_enabled[i]||(first!=255&&last!=255&&category>=first&&category<=last))continue;
        const float distance=std::abs(p.lane_offset[i]-lateral);
        if(distance<best){best=distance;selected=category;}
    }
    return selected;
}
bool ai_road_lane_transition(const AiLaneTransitionInput& in,int from,int to,
                              bool available,bool& output) noexcept {
    if(!((to>=0&&to<=4)||(to>=11&&to<=16))||!available){output=false;return true;}
    if(from<11||from>16||to<11||to>16||(in.track_number!=1206&&in.track_number!=1214)||from==to||
       (in.direction!=0&&in.direction!=1)){output=true;return true;}
    if(!std::isfinite(in.progress))return false;
    struct Barrier {int from,to;float low,high;int direction;};
    static constexpr Barrier rows1206[]={
        {11,12,895.F,1122.F,0},
        {12,11,895.F,1122.F,0},
        {13,14,895.F,1122.F,0},
        {14,13,895.F,1122.F,0},
        {12,13,1277.F,1508.F,0},
        {13,12,1277.F,1508.F,0},
        {13,14,1046.F,1285.F,1},
        {14,13,1046.F,1285.F,1},
        {14,15,1434.F,1663.F,1},
        {15,14,1434.F,1663.F,1},
        {12,13,1434.F,1663.F,1},
        {13,12,1434.F,1663.F,1},
    };
    static constexpr Barrier rows1214[]={
        {11,12,882.F,1128.F,0},
        {12,11,882.F,1128.F,0},
        {13,14,882.F,1128.F,0},
        {14,13,882.F,1128.F,0},
        {12,13,1262.F,1517.F,0},
        {13,12,1262.F,1517.F,0},
        {13,14,1038.F,1294.F,1},
        {14,13,1038.F,1294.F,1},
        {14,15,1426.F,1665.F,1},
        {15,14,1426.F,1665.F,1},
        {12,13,1426.F,1665.F,1},
        {13,12,1426.F,1665.F,1},
    };
    const auto* rows=in.track_number==1206?rows1206:rows1214;
    int current=from;
    while(current!=to) {
        const int next=current+(current<to?1:-1);
        for(unsigned j=0;j<std::size(rows1206);++j) {
            const auto& row=rows[j];
            if(row.from==current&&row.to==next&&row.direction==in.direction&&
               row.low<=in.progress&&in.progress<=row.high){output=false;return true;}
        }
        current=next;
    }
    output=true;return true;
}
bool drag_lane_step(const RacingLineTrack& track,const AiRoadCursor& raw,const AiDriverPoint& position,
                    const AiRoadChain& chain,const std::array<bool,7>& available,
                    int held,float travelled_distance,DragLaneState& state,const AiLaneTransitionInput& transition) noexcept {
    return held>=-1&&held<=1&&drag_lane_step(track,raw,position,chain,available,
        drag_lane_command(held),travelled_distance,state,transition);
}
bool drag_lane_step(const RacingLineTrack& track,const AiRoadCursor& raw,const AiDriverPoint& position,
                    const AiRoadChain& chain,const std::array<bool,7>& available,
                    const DragLaneEvents& events,float travelled_distance,DragLaneState& state,
                    const AiLaneTransitionInput& transition,bool* input_rebuild) noexcept {
    if(!std::isfinite(travelled_distance)||chain.count==0)return false;
    const auto* route=track.find(raw.route);
    if(!route)return false;
    const int nearest=ai_road_nearest_lane(*route,raw.point,position);
    if(nearest<11)return false;
    auto next=state;
    const auto shifted=[&](int direction) {
        // 45D970 finds the closest lane at the raw point, then uses 5A6700
        // to obtain the compact cell used by 5A7700 for destination admission.
        AiRoadLocation location;
        if(!ai_road_locate_actor(chain,position,nearest,location))return -1;
        const auto* destination_route=track.find(chain.cells[location.cell].point.route_index);
        if(!destination_route)return -1;
        int lane=nearest;
        for(unsigned i=0;i<6;++i) {
            const int candidate=lane+direction;
            if(candidate<11||candidate>16)break;
            const bool destination=destination_route->lane_enabled[unsigned(candidate-11)]&&
                (transition.controller_kind==2||available[unsigned(candidate-10)]);
            bool allowed=false;
            if(!ai_road_lane_transition(transition,lane,candidate,destination,allowed))return -1;
            if(!allowed)break;
            lane=candidate;
        }
        return lane;
    };
    //Input events run before the controller update. Original4605F9..46060D
    //reads actor3B8 travel distance, not actor3D4 speed. Equality admits input.
    //Neutral does not reset the bounds.
    bool dirty=false;
    if(travelled_distance>=2)for(auto event:events) {
        if(event==DragLaneEvent::none)continue;
        if(event==DragLaneEvent::release) {
            next.mode=2;dirty=true; // 4606B6 dirties the path even if already neutral.
            continue;
        }
        const bool left=event==DragLaneEvent::left;
        const int mode=left?0:1;
        if(mode==next.mode)continue;
        next.mode=mode;
        next.exclude_first=next.exclude_last=255;
        next.category=shifted(left?-1:1);
        if(next.category<11)return false;
        if(next.category!=nearest) {
            next.exclude_first=left?nearest:11;
            next.exclude_last=left?16:nearest;
            dirty=true;
        }
    }
    if(next.exclude_first!=255||next.exclude_last!=255) {
        if(nearest<next.exclude_first||nearest>next.exclude_last) {
            AiRoadLocation at;
            if(!ai_road_locate_actor(chain,position,nearest,at))return false;
            if(std::abs(at.lateral)<.5F)next.exclude_first=next.exclude_last=255;
        }
    }
    next.category=next.mode==2?ai_road_nearest_lane(*route,raw.point,position,next.exclude_first,next.exclude_last):
        shifted(next.mode==0?-1:1);
    //45D920 stores456E90's -1 when the retained exclusion covers every
    //enabled lane.45D800 still runs the common context update afterwards.
    //A failed shifted-lane calculation remains an unsupported input.
    if(next.category<11&&next.mode!=2)return false;
    if(input_rebuild)*input_rebuild=dirty;
    state=next;return true;
}
bool ai_road_extend(const RacingLineTrack& track,const std::vector<AiRoadEvent>& events,
                    const std::array<bool,128>& reverse,int category,float horizon,
                    const AiRoadPolicyInput& input,AiRoadPolicy& policy,std::uint32_t& rng,
                    AiRoadChain& chain) noexcept {
    if(!road_category(category)||chain.count==0||chain.count>40||!std::isfinite(horizon))return false;
    auto next=chain;auto decisions=policy;auto random=rng;
    auto last=next.cells[next.count-1];
    AiRoadCursor cursor{last.point.route_index,last.point_index};
    if(cursor.route<0||cursor.route>=128||!std::isfinite(last.distance))return false;
    auto offsets=last.offset;unsigned attempts=0;
    while((last.distance<=horizon||next.count<10)&&next.count<40) {
        const auto old=cursor;bool junction=false;
        auto advance=[&](){
            bool backwards=reverse[unsigned(cursor.route)];
            if(input.policy==AiRoadDecisionPolicy::human) {
                const auto* route=track.find(cursor.route);if(!route)return AiRoadAdvance::unsupported;
                backwards=backwards!=opposite_geometry(*route,input);
            }
            return ai_road_next(track,events,backwards,input,decisions,random,cursor,junction);
        };
        auto result=advance();if(result==AiRoadAdvance::unsupported)return false;
        if(result==AiRoadAdvance::end)break;
        const auto* from_route=track.find(old.route);
        const auto& from=opposite_geometry(*from_route,input)?last.point:from_route->points[old.point];
        AiPathRoadPoint cell;
        const auto read_next=[&](){load_cell(*track.find(cursor.route),cursor.point,reverse[unsigned(cursor.route)],input,cell);};
        read_next();const auto& to=cell.point;
        float distance=from.distance_to_next;
        const bool connected=junction;
        if(connected) {
            distance=projected_distance(from,to);
            while(distance<=.1F) {
                result=advance();if(result==AiRoadAdvance::unsupported)return false;
                if(result==AiRoadAdvance::end){policy=decisions;rng=random;chain=next;return true;}
                read_next();distance=projected_distance(from,to);
                if(++attempts>100){policy=decisions;rng=random;chain=next;return true;}
            }
        }
        for(unsigned k=0;k<7;++k) {
            const int lane=k==0?category:static_cast<int>(k)+10;
            if(connected)offsets[k]=static_cast<float>(junction_offset(from,to,lane)+offsets[k]);
            else {
                const float delta=.04F*distance;
                offsets[k]=static_cast<float>(offsets[k]>0?std::max(0.F,offsets[k]-delta):std::min(0.F,offsets[k]+delta));
            }
            offsets[k]=clamp_offset(to,lane,offsets[k]);
            if(!std::isfinite(offsets[k]))return false;
        }
        cell.offset=offsets;cell.distance=last.distance+distance;
        if(!std::isfinite(cell.distance)||!ai_path_road_bounds(cell,category))return false;
        next.junction[next.count]=connected;next.cells[next.count++]=cell;last=cell;
        if(++attempts>100)break;
    }
    policy=decisions;rng=random;chain=next;return true;
}
bool ai_road_stop_event_reached(const AiRoadChain& chain,bool event_flag,float distance,bool& reached) noexcept {
    if(chain.count>chain.cells.size()||!std::isfinite(distance))return false;
    unsigned first=chain.count;
    for(unsigned i=0;i<chain.count;++i) {
        if(!std::isfinite(chain.cells[i].distance))return false;
        if(first==chain.count&&distance<=chain.cells[i].distance)first=i;
    }
    reached=event_flag&&(first==chain.count||chain.count-first<2);return true;
}
bool ai_road_propagate_bounds(AiRoadChain& chain,int category,float curvature) noexcept {
    if(chain.count==0||chain.count>40||!road_category(category)||!std::isfinite(curvature))return false;
    auto next=chain;
    if(!ai_path_road_bounds(next.cells[next.count-1],category))return false;
    for(unsigned n=next.count-1;n>0;--n) {
        auto& cell=next.cells[n-1];const auto& ahead=next.cells[n];
        if(!ai_path_road_bounds(cell,category))return false;
        const float distance=(ahead.distance-cell.distance)*.1F;
        if(!std::isfinite(distance))return false;
        float lower_delta=distance,upper_delta=distance;
        const float width=cell.upper[0]-cell.lower[0];
        if(curvature<=-.12F) {
            if(cell.lower[0]>-4.F&&width>=15.F)cell.lower[0]=0;
            upper_delta=3.F*distance;
        }
        if(curvature>=.12F) {
            if(cell.upper[0]<4.F&&width>=15.F)cell.upper[0]=0;
            lower_delta=3.F*distance;
        }
        for(unsigned k=0;k<7;++k) {
            cell.lower[k]=std::max(cell.lower[k],ahead.lower[k]-(k==0?lower_delta:distance));
            cell.upper[k]=std::min(cell.upper[k],ahead.upper[k]+(k==0?upper_delta:distance));
        }
    }
    chain=next;return true;
}
bool ai_road_nearest(const AiRoadChain& chain,const AiDriverPoint& position,int start,
                     unsigned flags,int& result) noexcept {
    if(chain.count>40||!std::isfinite(position[0])||!std::isfinite(position[1]))return false;
    int selected=-1;float best=1.0e14F;
    for(unsigned j=static_cast<unsigned>(std::max(0,start));j<chain.count;++j) {
        const auto& cell=chain.cells[j];const auto& p=cell.point;
        const float dx=p.position[0]-position[0],dy=p.position[1]-position[1];
        const float distance=std::sqrt(dy*dy+dx*dx);
        const float projected=(position[1]-p.position[1])*p.forward[1]+(position[0]-p.position[0])*p.forward[0]+cell.distance;
        if(!std::isfinite(distance)||!std::isfinite(projected))return false;
        if((!(flags&1)||projected<cell.distance)&&(!(flags&2)||projected>cell.distance)&&distance<best) {
            best=distance;selected=static_cast<int>(j);
        }
        const float skip_distance=distance*-.0416666679084301F;
        if(skip_distance<=static_cast<float>(std::numeric_limits<int>::min()))return false;
        const int skip=-2-static_cast<int>(skip_distance);
        if(skip>0) {
            if(static_cast<unsigned>(skip)>=chain.count-j)break;
            j+=static_cast<unsigned>(skip);
        }
    }
    result=selected;return true;
}
bool ai_road_curvature(const AiRoadChain& chain,unsigned first,int category,
                       float lookahead,float& result) noexcept {
    if(chain.count>40||first>=chain.count||(category!=-1&&!road_category(category))||!std::isfinite(lookahead))return false;
    if(chain.count-first<2){result=0;return true;}
    unsigned middle=chain.count,end=chain.count;
    if(lookahead>=0) {
        const float base=chain.cells[first].distance;
        for(unsigned j=first;j<chain.count;++j)if(chain.cells[j].distance-base>=lookahead*.5F){middle=j;break;}
        for(unsigned j=middle==chain.count?0:middle+1;j<chain.count;++j)
            if(chain.cells[j].distance-base>=lookahead){end=j;break;}
    }
    if(end==chain.count||middle==chain.count) {middle=(chain.count-first)/2;end=chain.count-1;}
    auto sample=[&](unsigned i) {
        const auto& c=chain.cells[i];const auto& p=c.point;
        const float offset=ai_path_lateral_origin(c,category);
        return std::array<float,2>{p.position[0]+offset*p.forward[1],p.position[1]-offset*p.forward[0]};
    };
    const auto a=sample(first),b=sample(middle),c=sample(end);
    auto unit=[](float x,float y) {
        const float length=std::sqrt(x*x+y*y);
        if(length==0)return std::array<float,2>{1,0};
        const float inverse=1.F/length;return std::array<float,2>{inverse*x,inverse*y};
    };
    const auto u=unit(a[0]-b[0],a[1]-b[1]);const auto v=unit(b[0]-c[0],b[1]-c[1]);
    const float cross=u[0]*v[1]-u[1]*v[0];
    float value=std::sqrt(cross*cross);if(cross<0)value=-value;
    if(!std::isfinite(value))return false;
    result=value;return true;
}
bool ai_road_refresh(const RacingLineTrack& track,const std::vector<AiRoadEvent>& events,
                     const std::array<bool,128>& reverse,AiRoadCursor selected,int category,
                     const AiDriverPoint& position,bool keep_previous,float initial_horizon,float retained_horizon,
                     const AiRoadPolicyInput& input,AiRoadPolicy& policy,std::uint32_t& rng,AiRoadChain& chain,
                     int bounds_category) noexcept {
    if(chain.count>40||(category!=-1&&!road_category(category))||selected.route<0||selected.route>=128||
       !std::isfinite(initial_horizon)||!std::isfinite(retained_horizon))return false;
    if(bounds_category==-1)bounds_category=category;
    if(!road_category(bounds_category))return false;
    const auto* route=track.find(selected.route);
    if(!route||selected.point>=route->points.size())return false;
    auto next=chain;auto decisions=policy;auto random=rng;
    unsigned found=next.count;
    for(unsigned j=0;j<next.count;++j)if(next.cells[j].point.route_index==selected.route&&next.cells[j].point_index==selected.point){found=j;break;}
    float horizon=initial_horizon;
    if(found<next.count) {
        const unsigned remove=keep_previous?(found>20?found-20:0):found;
        const float origin=next.cells[remove].distance;
        const float base=next.cells[found].distance-origin;
        next.count-=remove;
        for(unsigned j=0;j<next.count;++j) {
            next.cells[j]=next.cells[j+remove];next.junction[j]=next.junction[j+remove];
            next.cells[j].distance-=origin;
        }
        horizon=base+retained_horizon;
        next.search_origin=static_cast<int>(found);
    }else{
        next={};next.count=1;
        load_cell(*route,selected.point,reverse[unsigned(selected.route)],input,next.cells[0]);
    }
    if(!ai_road_extend(track,events,reverse,bounds_category,horizon,input,decisions,random,next))return false;
    int nearest=-1;float curvature=0;
    if(!ai_road_nearest(next,position,0,1,nearest))return false;
    if(nearest>=0&&!ai_road_curvature(next,static_cast<unsigned>(nearest),bounds_category,-1,curvature))return false;
    if(!ai_road_propagate_bounds(next,bounds_category,curvature))return false;
    chain=next;policy=decisions;rng=random;return true;
}
bool ai_road_select(const RacingLineTrack& track,const AiRoadSelectionInput& in,
                    bool& found,AiRoadCursor& selected) noexcept {
    if(in.first_route<0||in.last_route>=128||in.first_route>in.last_route||
       !std::isfinite(in.progress)||!std::isfinite(in.maximum_distance)||in.maximum_distance<0)return false;
    for(float v:in.position)if(!std::isfinite(v))return false;
    float best=in.maximum_distance;bool have=false;AiRoadCursor result;
    for(unsigned pass=0;pass<2&&!have;++pass)for(int rid=in.first_route;rid<=in.last_route;++rid) {
        const auto* route=track.find(static_cast<std::int16_t>(rid));if(!route)continue;
        if(pass==0) {
            const bool after=in.progress>=route->progress_begin,before=in.progress<=route->progress_end;
            if(route->progress_begin<route->progress_end?!(after&&before):!(after||before))continue;
        }
        if(in.require_enabled_lane) {
            bool enabled=false;const unsigned first=in.direction==0?0:6;
            for(unsigned k=first;k<first+6;++k)enabled|=route->lane_enabled[k];
            if(!enabled)continue;
        }
        const auto& b=route->bounds;const float range=in.maximum_distance;
        if(b[0]-range>in.position[0]||b[2]+range<in.position[0]||
           b[1]-range>in.position[1]||b[3]+range<in.position[1])continue;
        // 442690 and 44AF7A read the raw point, even when the compact
        // chain uses reversed geometry. Only the stored view was swapped.
        const auto authored_forward=[&](const RoutePoint& p) {
            return route->category_columns_reversed?p.backward:p.forward;
        };
        float nearest=range;int point=-1;
        for(std::size_t j=0;j<route->points.size();++j) {
            const auto& p=route->points[j];
            const float dx=p.position[0]-in.position[0],dy=p.position[1]-in.position[1];
            const float distance=std::sqrt(dy*dy+dx*dx);
            const auto* forward=authored_forward(p);
            const float ahead=-((in.position[1]-p.position[1])*forward[1]+(in.position[0]-p.position[0])*forward[0]);
            const std::uint32_t flags=p.unknown_84[0]|(std::uint32_t(p.unknown_84[1])<<8)|
                (std::uint32_t(p.unknown_84[2])<<16)|(std::uint32_t(p.unknown_84[3])<<24);
            const bool eligible=(in.role!=2||(flags&0x40))&&(in.role!=3||(flags&0x2000000))&&(in.role!=1||(flags&0x8000000));
            if(!std::isfinite(distance)||!std::isfinite(ahead))return false;
            if(ahead>.1F&&distance<nearest&&eligible){nearest=distance;point=static_cast<int>(j);}
            const float skip_distance=distance*-.0416666679084301F;
            if(skip_distance<=static_cast<float>(std::numeric_limits<int>::min()))return false;
            const int skip=-2-static_cast<int>(skip_distance);
            if(skip>0){if(static_cast<std::size_t>(skip)>=route->points.size()-j)break;j+=static_cast<std::size_t>(skip);}
        }
        if(point<0||rid==in.excluded_route)continue;
        const auto& p=route->points[static_cast<unsigned>(point)];
        const float dx=in.position[0]-p.position[0],dy=in.position[1]-p.position[1],dz=in.position[2]-p.height;
        const float distance=std::sqrt((dx*dx+dy*dy)+dz*dz);
        if(!in.allow_outside_width) {
            const auto* forward=authored_forward(p);
            const float lateral=dx*forward[1]-dy*forward[0];
            const float left=route->category_columns_reversed?p.unknown_28:p.unknown_24;
            const float right=route->category_columns_reversed?p.unknown_24:p.unknown_28;
            if((lateral>0?lateral-right:-(lateral+left))>=0)continue;
        }
        if(distance<best){best=distance;result={static_cast<std::int16_t>(rid),static_cast<std::uint16_t>(point)};have=true;}
    }
    found=have;if(have)selected=result;return true;
}
bool ai_road_locate(const AiRoadChain& chain,const AiDriverPoint& position,int category,
                    AiRoadLocation& result) noexcept {
    if(chain.count>40||(category!=-1&&!road_category(category)))return false;
    for(float v:position)if(!std::isfinite(v))return false;
    if(!chain.count){result={};return true;}
    auto along=[&](unsigned i) {
        const auto& c=chain.cells[i];const auto& p=c.point;
        return ((position[1]-p.position[1])*p.forward[1]+
                (position[0]-p.position[0])*p.forward[0])+c.distance;
    };
    unsigned selected=chain.count-1,previous=selected;
    for(unsigned j=0;j<chain.count;++j) {
        const float projection=along(j);
        if(!std::isfinite(projection))return false;
        if(projection<chain.cells[j].distance){selected=j;previous=j?j-1:0;break;}
    }
    const auto& c=chain.cells[selected];const auto& p=c.point;
    const float cross=(position[0]-p.position[0])*p.forward[1]-
                      (position[1]-p.position[1])*p.forward[0];
    const float lateral=cross-ai_path_lateral_origin(c,category);
    const float distance=along(previous);
    if(!std::isfinite(distance)||!std::isfinite(lateral))return false;
    result={selected,distance,lateral};return true;
}
bool ai_road_locate_actor(const AiRoadChain& chain,const AiDriverPoint& position,int category,
                          AiRoadLocation& result) noexcept {
    AiRoadLocation location;
    if(!ai_road_locate(chain,position,category,location)||!chain.count)return false;
    const auto& c=chain.cells[location.cell?location.cell-1:0];const auto& p=c.point;
    const float cross=(position[0]-p.position[0])*p.forward[1]-(position[1]-p.position[1])*p.forward[0];
    location.lateral=cross-ai_path_lateral_origin(c,category);
    if(!std::isfinite(location.lateral))return false;
    result=location;return true;
}
bool ai_road_context_ready(const AiRoadContext& context,const AiDriverPoint& position,
                           bool& ready,AiRoadLocation& location) noexcept {
    if(context.chain.count>context.chain.cells.size())return false;
    for(float x:position)if(!std::isfinite(x))return false;
    if(!context.selected||!context.chain.count){ready=false;location={};return true;}
    AiRoadLocation projected;
    if(!ai_road_locate_actor(context.chain,position,context.category,projected))return false;
    const float end=context.chain.cells[context.chain.count-1].distance;
    if(!std::isfinite(end))return false;
    ready=projected.distance<=end;location=projected;return true;
}
bool ai_traffic_speed(const AiRoadChain& chain,const AiTrafficSpeedInput& in,
                      std::array<float,3>& output) noexcept {
    if(!chain.count||chain.count>chain.cells.size()||in.first>=chain.count||!road_category(in.category)||
       !std::isfinite(in.distance)||!std::isfinite(in.absolute_speed)||in.absolute_speed<0||!std::isfinite(in.cap))return false;
    for(float value:in.action)if(!std::isfinite(value))return false;
    for(unsigned i=0;i<chain.count;++i) {
        const auto& cell=chain.cells[i];
        if(!std::isfinite(cell.distance)||!std::isfinite(cell.point.unknown_30)||
           (i&&cell.distance<=chain.cells[i-1].distance))return false;
    }
    float limit=std::min(in.cap,24.58650016784668F);
    const float scaled=in.absolute_speed*1.3F;
    if(!std::isfinite(scaled))return false;
    const float shape_horizon=std::max(scaled,20.F);
    float drop=99999.F,drop_at=99999.F;
    //5A6BC0 passes the RAW road record to virtual18.4550C0 reads its+30
    // longitudinal slope; compact-cell+30 is unrelated temporary geometry.
    for(unsigned i=in.first;i+1<chain.count;++i) {
        if(shape_horizon<chain.cells[i].distance)break;
        const float delta=chain.cells[i+1].point.unknown_30-chain.cells[i].point.unknown_30;
        if(!std::isfinite(delta))return false;
        if(delta<drop){drop=delta;drop_at=chain.cells[i].distance;}
    }
    if(drop<-.1F) {
        // Original7044A0/6F0908 and454F30, then583910's cap blend.
        const float curve=drop_at<10.F?1.F:drop_at>=40.F?0.F:
            (1.F-(drop_at-10.F)/30.F);
        limit=(1.F-curve)*(limit-10.F)+10.F;
    }
    const auto speed_at=[&](float distance) {
        unsigned next=0;
        while(next<chain.count&&chain.cells[next].distance<=distance)++next;
        if(!next)return float(chain.cells[0].point.speed[unsigned(in.category)]);
        if(next==chain.count)return float(chain.cells[chain.count-1].point.speed[unsigned(in.category)]);
        const auto& a=chain.cells[next-1];const auto& b=chain.cells[next];
        const float blend=(b.distance-distance)/(b.distance-a.distance);
        return float(a.point.speed[unsigned(in.category)])*blend+
            (1.F-blend)*float(b.point.speed[unsigned(in.category)]);
    };
    const float ahead=in.distance+std::max(scaled,8.F);
    if(!std::isfinite(ahead))return false;
    limit=std::min(limit,speed_at(in.distance));
    const float forward=speed_at(ahead);if(forward<=limit)limit=forward;
    if(in.stopped)limit=0;
    auto next=in.route_speed?std::array<float,3>{{limit,0,0}}:in.action;
    if(limit<=next[0])next[0]=limit;
    if(!std::isfinite(next[0]))return false;
    output=next;return true;
}

bool ai_road_category_available(const RacingLineTrack& track,AiRoadCursor cursor,int category) noexcept {
    const auto* route=track.find(cursor.route);
    return route&&cursor.point<route->points.size()&&road_category(category)&&(category<5?route->category_enabled[category]:route->lane_enabled[unsigned(category-11)]);
}
bool ai_road_flags(const RacingLineTrack& track,const std::vector<AiRoadEvent>& events,
                   const AiRoadChain& chain,int category,AiRoadFlags& result) noexcept {
    if(chain.count>40||!road_category(category))return false;
    AiRoadFlags next;
    for(unsigned j=static_cast<unsigned>(std::max(0,chain.search_origin));j<chain.count;++j) {
        const auto& p=chain.cells[j].point;
        if(j==0||p.route_index!=chain.cells[j-1].point.route_index) {
            const auto* route=track.find(p.route_index);if(!route)return false;
            const bool opposite=chain.cells[j].category_columns_reversed!=route->category_columns_reversed;
            const unsigned lanes=opposite?6U:0U;
            next.enabled[0]=next.enabled[0]&&(category<5?route->category_enabled[(opposite?5U:0U)+category]:
                                               route->lane_enabled[lanes+unsigned(category-11)]);
            for(unsigned k=0;k<6;++k)next.enabled[k+1]=next.enabled[k+1]&&route->lane_enabled[lanes+k];
        }
        const auto flags=std::uint32_t(p.unknown_84[0])|(std::uint32_t(p.unknown_84[1])<<8)|
            (std::uint32_t(p.unknown_84[2])<<16)|(std::uint32_t(p.unknown_84[3])<<24);
        if((flags&0x1f00000U)!=0x1f00000U&&next.first_limited<0)next.first_limited=static_cast<int>(j);
        for(auto id:{p.event_a,p.event_b}) {
            if(id==255||next.first_obstacle>=0)break;
            if(id>=events.size())return false;
            if(events[id].type==9)next.first_obstacle=static_cast<int>(j);
            if(events[id].context_flag)next.event_flag=true;
        }
    }
    result=next;return true;
}
bool ai_road_horizons(float speed,float maneuver,float prediction,AiRoadHorizons& out) noexcept {
    if(!std::isfinite(speed)||speed<0||!std::isfinite(maneuver)||!std::isfinite(prediction))return false;
    const float seconds=std::max(std::max(maneuver,prediction),2.F);
    const AiRoadHorizons next{std::max(50.F,seconds*20.F),std::max(50.F,seconds*speed)};
    if(!std::isfinite(next.initial)||!std::isfinite(next.retained))return false;
    out=next;return true;
}
namespace {
// 59BD90 looks on the retained seed road first, then calls 4561D0 with
// 8E4 and 24. Unlike a rival's 44ADC0, neither search requires a point ahead.
bool real_road_seed(const RacingLineTrack& track,const AiRoadContextInput& in,const AiRoadPolicyInput& policy,AiRoadContext& out) {
    const auto& pos=in.selection.position;
    const auto search=[&](const Route& road,float limit,float& nearest,int& point) {
        const auto& b=road.bounds;
        if(pos[0]<b[0]-limit||pos[0]>b[2]+limit||pos[1]<b[1]-limit||pos[1]>b[3]+limit)return;
        for(std::size_t i=0;i<road.points.size();++i) {
            const auto& p=road.points[i];
            const float dx=p.position[0]-pos[0],dy=p.position[1]-pos[1];
            float delta=p.path_distance-in.selection.progress;
            if(in.closed_length>0) {
                if(delta<-.5F*in.closed_length)delta+=in.closed_length;
                else if(delta>.5F*in.closed_length)delta-=in.closed_length;
            }
            const float distance=std::max(std::sqrt(dy*dy+dx*dx),std::abs(delta)-24.F);
            if((p.unknown_84[0]&0x40)&&distance<nearest) {nearest=distance;point=int(i);}
            const float stride=distance*.0416666679084301F;
            if(stride>=float(road.points.size()+2))break;
            const int skip=int(stride)-2;
            if(skip>0)i+=std::size_t(skip);
        }
    };
    const auto width=[&](const RoutePoint& p,bool opposite) {
        const auto& forward=opposite?p.backward:p.forward;
        const float lateral=(pos[0]-p.position[0])*forward[1]-(pos[1]-p.position[1])*forward[0];
        return lateral>0?lateral-(opposite?p.unknown_24:p.unknown_28):-(lateral+(opposite?p.unknown_28:p.unknown_24));
    };
    if(const auto* road=track.find(out.human_seed.route)) {
        float nearest=24;int point=-1;
        search(*road,nearest,nearest,point);
        if(point>=0&&width(road->points[point],opposite_geometry(*road,policy))<=5.F) {
            out.human_seed={road->index,std::uint16_t(point)};out.road=out.human_seed;return true;
        }
    }
    out.human_seed={-1,0};
    for(bool restricted:{true,false}) {
        float best=restricted?48.F:999999.F;
        for(const auto& road:track.routes) {
            // 456222 walks manager+0, in file order. 442B88 adds kind 1
            // to the separate manager+8 list, regardless of its route id.
            if(road.kind!=RouteKind::racing)continue;
            if(restricted&&std::none_of(road.lane_enabled.begin(),road.lane_enabled.begin()+6,
                [](bool v){return v;}))continue;
            float nearest=best;int point=-1;search(road,best,nearest,point);
            if(point>=0&&(!restricted||width(road.points[point],false)<0.F)) {
                best=nearest;out.human_seed={road.index,std::uint16_t(point)};
            }
        }
        if(out.human_seed.route>=0){out.road=out.human_seed;return true;}
    }
    return false;
}
}
bool ai_road_update_context(const RacingLineTrack& track,const std::vector<AiRoadEvent>& events,
    const std::array<bool,128>& reverse,const AiRoadContextInput& in,const AiRoadPolicyInput& input,
    AiRoadPolicy& policy,std::uint32_t& rng,AiRoadContext& context,AiRoadContextResult& result) noexcept {
    const bool traffic=input.policy==AiRoadDecisionPolicy::traffic;
    const bool human=input.policy==AiRoadDecisionPolicy::human;
    if((context.category!=-1&&!road_category(context.category))||context.chain.count>40||
       (in.ride_category!=-1&&!road_category(in.ride_category))||
       (in.category_probe!=AiRoadCategoryProbe::retain&&in.ride_category<0)||
       !std::isfinite(in.body_width)||!std::isfinite(in.back_margin))return false;
    auto next=context;auto decisions=policy;auto random=rng;AiRoadContextResult output;
    if(human) {
        // 59C223..59C292 changes the chain virtuals before expiration.
        // The previous +2C seed survives both a direction change and GO.
        if(next.human_direction!=input.direction) {
            next.chain={};next.human_direction=input.direction;
            for(auto& word:decisions.cache)word&=~1U;
        }
        if(!ai_road_expire(events,in.selection.progress,in.closed_length,in.closed_length>0,
                           input.direction==0,10.F,decisions))return false;
    }
    bool admitted=false;const auto& position=in.selection.position;
    for(float v:position)if(!std::isfinite(v))return false;
    if(next.chain.count) {
        //44CF87 uses local category0 when no raw road is available. An
        //admitted retained cell restores pointers without changing category.
        const int projection_category=next.selected?next.category:0;
        AiRoadLocation location;if(!ai_road_locate_actor(next.chain,position,projection_category,location))return false;
        unsigned nearest=0;float best=0;
        for(unsigned j=0;j<next.chain.count;++j) {
            const float distance=std::fabs(next.chain.cells[j].distance-location.distance);
            if(!std::isfinite(distance))return false;
            if(j==0||distance<best){nearest=j;best=distance;}
        }
        const auto& c=next.chain.cells[nearest];
        const float low=projection_category<0?0.F:c.lower[road_slot(projection_category)];
        const float high=projection_category<0?0.F:c.upper[road_slot(projection_category)];
        const float outside=location.lateral>0?location.lateral-high:low-location.lateral;
        admitted=location.distance>=next.chain.cells[0].distance-in.back_margin&&
            location.distance<=next.chain.cells[next.chain.count-1].distance&&
            (outside<=in.body_width||in.allow_wide);
        if(admitted) {
            next.selected=true;next.road={c.point.route_index,c.point_index};
            for(unsigned j=static_cast<unsigned>(std::max(0,next.nearest));j<=nearest;++j)if(j&&next.chain.junction[j]) {
                // 5A6D20 returns the first prior-point event targeting this
                // route, not the prior route itself. Null is also notified.
                const auto& previous=next.chain.cells[j-1].point;std::int16_t selected_event=-1;
                for(auto id:{previous.event_a,previous.event_b}) {
                    if(id==255)break;
                    if(id>=events.size())return false;
                    if(events[id].target_route==next.chain.cells[j].point.route_index){selected_event=id;break;}
                }
                output.passed_events[output.passed_count++]=selected_event;
                if(input.policy==AiRoadDecisionPolicy::racer&&selected_event>=0)decisions.pass_racer_event(events[selected_event],unsigned(selected_event));
            }
        }
    }else if(next.selected&&!human) {
        const auto* route=track.find(next.road.route);
        if(!route||next.road.point>=route->points.size())return false;
        const auto& p=route->points[next.road.point];
        const float dx=position[0]-p.position[0],dy=position[1]-p.position[1];
        const float along=dy*p.forward[1]+dx*p.forward[0];
        const float lateral=dx*p.forward[1]-dy*p.forward[0];
        const float outside=lateral>0?lateral-p.unknown_28:-(lateral+p.unknown_24);
        admitted=outside<=in.body_width&&along<=p.distance_to_next&&along>=-p.distance_to_previous;
    }
    if(!admitted) {
        for(auto& slot:decisions.cache)slot&=~1U;
        next.selected=false;
        if(human) {
            next.selected=real_road_seed(track,in,input,next);
            if(!next.selected)next.road={-1,0};
            next.category=next.selected?in.ride_category:-1;
        }
        else if(!ai_road_select(track,in.selection,next.selected,next.road))return false;
        if(traffic) {
            next.category=-1;
            if(next.selected) {
                const auto* route=track.find(next.road.route);
                if(!route)return false;
                next.category=std::max(0,ai_road_nearest_lane(*route,next.road.point,position));
            }
        }else if(next.selected&&in.category_probe!=AiRoadCategoryProbe::retain) {
            //44B55F clears neighbors before44BAF0. Its lane virtual can
            //therefore select directly; it must not test the retained path.
            next.category=in.ride_category;
            if(in.category_probe==AiRoadCategoryProbe::nearest_lane) {
                const auto* route=track.find(next.road.route);
                if(!route)return false;
                const int lane=ai_road_nearest_lane(*route,next.road.point,position);
                if(lane>=0)next.category=lane;
            }
        }
        next.nearest=-1;decisions.marker=-1;output.reselected=true;
    }
    if(next.selected) {
        // 44ACB0 is evaluated AFTER publishing the selected raw point.
        const auto* route=track.find(next.road.route);
        if(!route||next.road.point>=route->points.size())return false;
        const auto& p=route->points[next.road.point];
        const float lateral=(position[0]-p.position[0])*p.forward[1]-(position[1]-p.position[1])*p.forward[0];
        const float outside=lateral>0?lateral-p.unknown_28:-(lateral+p.unknown_24);
        output.clear_width=outside>in.body_width;
        const int bounds_category=in.ride_category==-1?next.category:in.ride_category;
        if(!ai_road_refresh(track,events,reverse,next.road,next.category,position,!human&&in.keep_previous,
            in.initial_horizon,in.retained_horizon,input,decisions,random,next.chain,bounds_category))return false;
        if(!ai_road_flags(track,events,next.chain,bounds_category,next.flags)||
           !ai_road_nearest(next.chain,position,0,1,next.nearest))return false;
        // 59C5D7..59C5F3 retains the refreshed chain whenever the raw
        // descriptor is valid. Adjacent-lane readmission belongs to 44CF30.
        if(!human&&next.nearest<0){next.chain={};next.flags={};}
        else if(!human) {
            const auto& c=next.chain.cells[static_cast<unsigned>(next.nearest)];
            const AiRoadCursor current{c.point.route_index,c.point_index};
            const auto available=[&](int category) {
                //44CF30 calls5A75C0 for every controller. Its owner2 bypass
                //does not extend to role2/controller3 drag rivals. Manual
                //5A7700 divider commands belong to45D970, not this query.
                return ai_road_category_available(track,current,category)&&
                    (category<11||in.controller_kind==2||next.flags.enabled[unsigned(category-10)]);
            };
            output.category_available=available(next.category);
            if(!output.category_available&&next.category>=11&&next.category<=16) {
                bool admitted_lane=false;
                for(int distance=1;distance<6&&!admitted_lane;++distance)for(int sign:{1,-1}) {
                    const int category=next.category+sign*distance;
                    if(available(category)) {
                        next.category=category;output.reset_maneuver=true;admitted_lane=true;break;
                    }
                }
                if(!admitted_lane) {
                    const auto* route=track.find(current.route);if(!route)return false;
                    const int category=ai_road_nearest_lane(*route,current.point,position);
                    if(category!=-1)next.category=category;
                }
            }
        }
    }else{next.chain={};next.flags={};}
    context=next;policy=decisions;rng=random;result=output;return true;
}
} // namespace nfsu
