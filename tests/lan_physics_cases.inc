// Exercise both player adapters, including the guest's nested simulation.
#include <algorithm>
namespace nfsu {
struct RaceWorldContactProbe {
    using Pads=std::array<GamepadFrame,2>;
    using Plans=std::array<RaceRivalPlans,2>;
    static bool tick(RaceSession& world,const Pads& pads,Plans& plans,std::string& error) {
        for(unsigned i=0;i<2;++i) {
            plans[i].drag_steering=true;
            plans[i].step=(i?world.rival(0):world).timing().step;
        }
        return world.advance_humans(pads,error,world.is_drag()?&plans:nullptr);
    }
    static bool launch(RaceSession& world,const RaceRivalSetup& second,bool drag,std::string& error) {
        const auto table=stock_240sx_chase_camera_table();
        if(drag&&(!world.set_drag(true,error)||!world.set_camera_table(table,error)))return false;
        auto guest=second;
        auto pose=world.course().start;
        if(drag)pose.gearbox=guest.pose.gearbox=VehicleGearbox::manual;
        if(!world.set_human_rival(guest,error,drag?&table:nullptr)||!world.start(error,&pose))return false;
        Plans plans{};
        for(unsigned i=0;i<1000&&race_car_held(world.timing());++i)
            if(!tick(world,{{pad(false),pad(false)}},plans,error))return false;
        return world.timing().go_valid;
    }
    static void cross(RaceSession& world,unsigned seat) {
        // Retain a completed lap for this timing step, in both views.
        const auto mark=[](RaceSession& clock,unsigned i) {
            auto& row=clock.timing_.racers[i];
            row.highest_lap=clock.course_.route.laps;
            const auto line=std::size_t(clock.course_.route.finish);
            row.crossing_valid[line]=true;row.crossing_ticks[line]=clock.timing_.now_ticks;
        };
        mark(world,seat);
        if(seat)mark(*world.rivals_[0],0);
    }
    static bool stopped(const RaceSession& actor) {
        for(const auto& in:actor.inputs_)
            if(in.throttle!=0||in.brake!=1||in.shift!=VehicleShift::none||
               in.direction_request==VehicleDirectionRequest::reverse||in.nitrous_active)return false;
        return true;
    }
    static bool stop_case(const VehicleTrackCourse& course,const RaceRivalSetup& second,
                          unsigned seat,const GamepadFrame* stale,std::string& error) {
        RaceSession world(course,second.spec,live_race_steering(false));
        if(!launch(world,second,false,error))return false;
        auto& actor=seat?*world.rivals_[0]:world;
        Pads pads{{pad(false),pad(false)}};Plans plans{};
        if(!stale) {
            cross(world,seat);
            if(!tick(world,pads,plans,error)||!world.timing().racers[seat].finish_valid)return false;
        }
        pads[seat]=stale?*stale:pad(true);
        // Exercise both sides of the owner-pedal threshold and sustain the
        // stop at rest for longer than the reverse-assist delay.
        const float speeds[]={1.F,.5F,-.1F,0.F};
        for(unsigned i=0;i<48;++i) {
            if(i<4)const_cast<VehicleState&>(actor.car()).owner_speeds.forward=speeds[i];
            if(!tick(world,pads,plans,error)||!stopped(actor)||actor.car().gear==kVehicleGearReverse||
               !actor.animation_.braking||world.timing().outcome!=RaceOutcome::running)return false;
        }
        if(!stale)return true;
        pads[seat]=pad(true);
        if(!tick(world,pads,plans,error)||actor.inputs_[0].throttle!=1||actor.inputs_[0].brake!=0)return false;
        pads[seat]=pad(false);
        pads[seat].pads[0].buttons=gamepad_button_bit(GamepadButton::trigger_left);
        if(!tick(world,pads,plans,error))return false;
        const auto& in=actor.inputs_[0];
        return in.throttle==1&&in.brake==0&&in.direction_request==VehicleDirectionRequest::reverse;
    }
    static bool boost_case(const VehicleTrackCourse& course,RaceRivalSetup second,unsigned seat,std::string& error) {
        second.spec.nitrous={true,1.F,1.F,1};
        RaceSession world(course,second.spec,live_race_steering(false));
        if(!launch(world,second,true,error))return false;
        auto& actor=seat?*world.rivals_[0]:world;
        Pads pads{{pad(false),pad(false)}};Plans plans{};
        for(auto& frame:pads)frame.pads[0].buttons=gamepad_button_bit(GamepadButton::shoulder_left);
        auto& live=seat?world:*world.rivals_[0];
        if(!tick(world,pads,plans,error)||!actor.nitrous().active||!live.nitrous().active)return false;
        cross(world,seat);
        if(!tick(world,pads,plans,error)||!world.timing().racers[seat].finish_valid||
           !actor.inputs_[0].nitrous_active||actor.nitrous_engine_.active||actor.nitrous().active||
           !live.nitrous().active||!live.nitrous_engine_.active)return false;
        const auto charge=actor.nitrous_resource_.remaining;
        if(!charge||charge>=actor.nitrous_resource_.capacity)return false;
        // Same launches. Compare the first post-line crank torque to a
        // live driver who releases NOS and holds the service brake.
        pads[1-seat].pads[0].buttons=gamepad_button_bit(GamepadButton::trigger_left);
        for(unsigned i=0;i<75;++i) {
            if(!tick(world,pads,plans,error)||!stopped(actor)||actor.nitrous().active||
               actor.nitrous_resource_.remaining!=charge||world.timing().outcome!=RaceOutcome::running)return false;
            if(!i&&(!stopped(live)||actor.physics_telemetry()[0].model.engine_torque!=
                   live.physics_telemetry()[0].model.engine_torque))return false;
        }
        return true;
    }
    static bool wall_case(const VehicleTrackCourse& course,const RaceRivalSetup& second,
                          unsigned seat,int age,float magnitude,bool grounded,std::string& error) {
        RaceSession world(course,second.spec,live_race_steering(false));
        if(!launch(world,second,true,error))return false;
        // Retain a real wall pair from the preceding step in the owner.
        std::size_t wall=0;
        while(wall<course.world.collision.polygons.size()&&
              std::abs(course.world.triangles[2*wall].up)>=.1F)++wall;
        if(wall==course.world.collision.polygons.size())return false;
        RaceSession::WorldTrackShape shape{wall,10};
        std::array<ContactVector,4> corners;
        for(unsigned k=0;k<4;++k)std::copy_n(course.world.collision.polygons[wall].corner[k],3,corners[k].begin());
        shape.normal=race_track_polygon_normal(corners);
        world.world_shape_ids_.push_back(true);world.world_track_shapes_.push_back(shape);
        RaceSession::WorldContactPair pair;pair.a=seat;pair.polygon=wall;
        pair.record.active=true;pair.record.creation_tick=std::uint32_t(world.timing_.now_ticks-age);
        pair.record.magnitude_sum=magnitude;world.world_contact_pairs_.push_back(pair);
        Plans plans{};
        std::array<unsigned,2> expected{};
        const bool recent=age<800&&magnitude>10;
        for(unsigned i=0;i<2;++i) {
            const auto& actor=i?world.rival(0):world;
            auto& car=const_cast<VehicleState&>(actor.car());
            car.owner_motion.velocity={20,0,0};car.owner_motion.heading=0;
            car.owner_speeds.forward=car.owner_speeds.magnitude=20;
            car.wheels[0].contact=car.wheels[1].contact=grounded;
            plans[i].human_drag_lane=0;
            auto& plan=plans[i].human;
            plan.driver_category=1;plan.route_distance=10;plan.desired_speed=30;
            const float x=float(car.position.x),y=float(car.position.y),z=float(car.position.z);
            plan.path.count=2;plan.path.points[0]={x+10,y+.01F,z};
            plan.path.points[1]={x+100,y+.06F,z};
            AiDriverForwardInput in;
            in.path=plan.path;in.position={x,y,z};in.velocity={20,0,0};
            in.absolute_speed=in.forward_speed=20;in.desired_speed=30;
            in.route_distance=10;in.category=1;in.physical_selector=1;
            in.recent_wall_contact=i==seat&&recent;
            in.contact={grounded,grounded,false,false};
            AiDriverForwardState state;
            if(!ai_driver_drag_step(in,1.F/60,state))return false;
            expected[i]=state.steering.word;
        }
        if(world.driver_wall_contact(seat).recent_strong!=recent||
           !tick(world,{{pad(false),pad(false)}},plans,error))return false;
        const auto a=world.inputs_[0].road_angle_word,b=world.rivals_[0]->inputs_[0].road_angle_word;
        return (a!=b)==(recent&&grounded)&&a==expected[0]&&b==expected[1];
    }
    static void two_humans(const VehicleTrackCourse& course,const RaceRivalSetup& second,
                            const GamepadFrame& stale,std::string& error) {
        for(unsigned seat=0;seat<2;++seat) {
            check(wall_case(course,second,seat,67,20,true,error),"only the actor touching a wall corrects");
            check(wall_case(course,second,seat,804,20,true,error),"expired wall ignored by both actors");
            check(wall_case(course,second,seat,67,9,true,error),"weak wall ignored by both actors");
            check(wall_case(course,second,seat,67,20,false,error),"airborne front wheels ignore wall correction");
            check(stop_case(course,second,seat,nullptr,error),seat?"guest finish brakes":"host finish brakes");
            check(boost_case(course,second,seat,error),seat?"guest finish stops NOS":"host finish stops NOS");
        }
        check(stop_case(course,second,1,&stale,error),"stale guest stops, fresh ZL still reverses");
        if(!error.empty())std::cout<<"two-player physics: "<<error<<'\n';
    }
};
}
