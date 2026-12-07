#include "nfsu/player_powertrain.h"
#include "nfsu/race_drift.h"

#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>

namespace {
int failures=0;
void check(bool ok,const char* label) {
    if (!ok) {std::cerr<<"test failure: "<<label<<'\n';++failures;}
}

#include "surface_native_cases.inc"
#include "launch_feedback_native.inc"
#include "gear_policy_native.inc"
#include "front_drive_torque_native.inc"
#include "drag_body_native.inc"
#include "drag_nitrous_grip_native.inc"
#include "shift_grip_native.inc"
#include "base_grip_native.inc"
#include "traction_policy_native.inc"
#include "differential_policy_native.inc"
void original_traction_policy() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:traction_policy_cases) {
        PlayerOwnerTraction p{int(c[8]),real(c[9]),real(c[10]),real(c[11])};
        std::array<float,4> load{},slip{};
        for(unsigned k=0;k<4;++k){load[k]=real(c[12+k]);slip[k]=real(c[16+k]);}
        const auto factor=player_owner_traction_update(p,real(c[0]),c[1],
            c[2]>=1&&c[2]<=3&&!c[3],c[4]!=0,real(c[5]),c[6]?.4F:0.F,real(c[7]),load,slip);
        check(std::uint32_t(p.mode)==c[20]&&bits(p.timer)==c[21]&&
            bits(p.scale)==c[22]&&bits(p.quiet)==c[23],"original479640 traction state and timers");
        for(unsigned k=0;k<4;++k)check(bits(.85F*factor[k])==c[24+k],
            "original479640 diagonal grip, limits and bypasses");
    }
    for(const auto& c:differential_policy_cases) {
        VehicleHandling h;h.rear_drive_fraction=real(c[0]);h.final_drive_rear=3.65F;
        h.final_drive_front=4.F;h.gear_ratios[c[1]]=c[1]==0?-2.3F:2.3F;
        PlayerEngineState engine;engine.feedback_torque=real(c[14]);
        std::array<PlayerWheelWork,4> wheels{};
        for(unsigned k=0;k<4;++k) {
            wheels[k].spin=real(c[6+k]);wheels[k].torque=real(c[10+k]);
            wheels[k].contact=(c[3]&(1U<<k))!=0;wheels[k].locked=(c[4]&(1U<<k))!=0;
        }
        player_distribute_torque(h,int(c[1]),engine,wheels,real(c[5]),int(c[2]));
        for(unsigned k=0;k<4;++k)check(bits(wheels[k].torque)==c[15+k],
            "original46E020 owner modes, axle split, reverse, neutral and locked wheels");
        check(bits(engine.feedback_torque)==c[19],"original46E020 owner-mode engine feedback");
    }
}

void runtime_traction_policy() {
    using namespace nfsu;
    for(bool drift:{false,true})for(bool drag:{false,true})for(bool suppressed:{false,true}) {
        auto spec=stock_240sx_vehicle_spec();spec.drift_mode=drift;spec.handling.rear_drive_fraction=0;
        const VehicleModel model(spec);VehicleState state;VehicleTelemetry t;VehiclePose pose;
        check(model.reset(state,pose),"traction context resets");
        state.owner_speeds.forward=state.owner_speeds.magnitude=1.F;
        state.owner_motion.velocity={{1,0,0}};state.owner_slip_angle=0;
        for(auto& wheel:state.wheels){wheel.prepared_load=3.F;wheel.prepared_slip=6.F;}
        VehicleInput input;input.race_active=true;input.drag_mode=drag;
        input.owner_traction_suppressed=suppressed;
        check(model.step(state,input,VehicleFlatGround{},t,0,1.F/240.F),"traction context advances");
        const bool assisted=drift&&!drag;
        const float baseline=assisted?1.F:.85F;
        check(state.owner_traction.mode==(suppressed?0:4),"original479640 runs in drift and uses previous wheel slip");
        check(state.wheels[0].owner_grip==baseline&&
            state.wheels[1].owner_grip==(suppressed?baseline:baseline*.8250000476837158F),
            "native diagonal grip reaches the production front wheels");
        if(assisted)check(state.wheels[2].owner_grip==state.wheels[1].owner_grip&&
            state.wheels[3].owner_grip==baseline,"drift omits the ordinary rear stabilizer");
        for(unsigned k=0;k<4;++k)
            check(state.wheels[k].prepared_load==t.wheels[k].skid_load_kn,
                "native wheel158 retains the completed derivative load");
    }
    const VehicleModel model(stock_240sx_vehicle_spec());VehicleState state;VehicleTelemetry t;
    check(model.reset(state,VehiclePose{}),"traction world interval resets");
    state.owner_speeds.forward=state.owner_speeds.magnitude=1;
    state.owner_motion.velocity={{1,0,0}};state.owner_slip_angle=0;
    state.owner_traction={4,.5F,.75F,0};
    for(auto& w:state.wheels){w.prepared_load=3;w.prepared_slip=6;}
    VehicleInput input;input.race_active=true;input.world_clock_valid=true;input.world_frame_seconds=.5001F;
    const bool stepped=model.step(state,input,VehicleFlatGround{},t,0,1.F/240.F);
    if(!stepped||state.owner_traction.mode!=3||state.owner_traction.timer!=.5F)
        std::cerr<<"traction interval: advanced "<<stepped<<" mode "<<state.owner_traction.mode
                 <<" timer "<<state.owner_traction.timer<<" speed "<<state.owner_speeds.forward<<'\n';
    check(stepped&&state.owner_traction.mode==3&&state.owner_traction.timer==.5F,
        "73457C frame interval drives policy, independently of derivative slice");
}
void original_drag_body() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:drag_body_torque_cases) {
        PlayerRigidBodyState body;body.torque={{.125F,-.25F,.5F}};
        PlayerOwnerMotion owner;owner.heading=std::uint16_t(c[3]);owner.velocity={{10,0,0}};
        for(unsigned k=0;k<3;++k) {
            owner.acceleration[k]=real(c[13+k]);
            for(unsigned j=0;j<3;++j)owner.axes[k][j]=real(c[4+3*k+j]);
        }
        player_drag_body_torque(body,owner,c[0],c[1],c[2]!=0);
        for(unsigned k=0;k<3;++k)check(bits(body.torque[k])==c[16+k],"original479290 drag pitch torque");
    }
    for(const auto& c:owner_acceleration_cases) {
        PlayerOwnerMotion owner;owner.acceleration={{.125F,-.25F,.5F}};
        player_publish_owner_acceleration(owner,{real(c[1]),real(c[2]),real(c[3])},
            {real(c[4]),real(c[5]),real(c[6])},real(c[0]));
        for(unsigned k=0;k<3;++k)check(bits(owner.acceleration[k])==c[7+k],"original426930 world derivative");
    }
    for(const auto& c:drag_nitrous_grip_cases) {
        const float value=real(c[4])*player_drag_nitrous_grip(c[0]!=0,c[1]!=0,c[2],real(c[3]));
        check(bits(value)==c[5],"original477B3D drag nitrous grip and clock boundary");
    }
    constexpr float initial[4]={1.F,1.1234F,.75F,2.3F};
    for(const auto& c:shift_grip_cases) {
        const float scale=player_shift_grip_scale(real(c[2]),real(c[0]),c[1]);
        for(unsigned k=0;k<4;++k)check(bits(initial[k]*scale)==c[3+k],"original479640 shift-quality grip scaling");
    }
    for(const auto& c:base_grip_cases)check(bits(player_owner_base_grip(real(c[3]),c[0],!c[1]&&c[2]))==c[4],
        "original477775 base grip, owner modes and drag/drift priority");
}

void runtime_base_grip() {
    using namespace nfsu;
    for(bool drift:{false,true})for(bool drag:{false,true}) {
        auto spec=stock_240sx_vehicle_spec();spec.drift_mode=drift;const VehicleModel model(spec);
        std::array<float,4> ordinary{};
        // actor38 collision state is independent of actor400 driving style.
        // The supported race context has driving style0, even after an impact.
        for(unsigned collision:{0U,1U,2U}) {
            VehicleState state;VehiclePose pose;VehicleTelemetry t;VehicleInput input;input.drag_mode=drag;
            check(model.reset(state,pose),"base grip context resets");
            state.collision_state=collision;
            check(model.step(state,input,VehicleFlatGround{},t,0,1.F/240.F),"base grip context runs");
            const float expected=drift&&!drag?1.F:.85F;
            for(unsigned k=0;k<2;++k)check(state.wheels[k].owner_grip==expected,
                "477775 normal driving style is independent of collision state");
            for(unsigned k=0;k<4;++k) {
                if(collision==0)ordinary[k]=state.wheels[k].owner_grip;
                else check(state.wheels[k].owner_grip==ordinary[k],
                    "collision state preserves all four normal-context grip coefficients");
            }
        }
    }
}

void runtime_shift_grip() {
    using namespace nfsu;
    for(float drive:{0.F,.5F,1.F})for(unsigned category=0;category<4;++category) {
        auto spec=stock_240sx_vehicle_spec();spec.handling.rear_drive_fraction=drive;
        const VehicleModel model(spec);VehicleState normal;VehiclePose pose;pose.speed=10;
        check(model.reset(normal,pose),"shift grip fixture reset");
        auto graded=normal;graded.transmission.shift_quality=.5F;
        VehicleInput input;input.drag_mode=true;input.drag_category=category;input.throttle=1;
        input.world_clock_valid=true;input.world_clock=input.nitrous_clock=2000;input.nitrous_active=true;
        VehicleTelemetry a,b;
        check(model.step(normal,input,VehicleFlatGround{},a,0,1.F/240.F),"base shift grip frame");
        check(model.step(graded,input,VehicleFlatGround{},b,0,1.F/240.F),"graded shift grip frame");
        const float scale=player_shift_grip_scale(.5F,drive,category);
        for(unsigned k=0;k<4;++k)check(graded.wheels[k].owner_grip==normal.wheels[k].owner_grip*scale,
            "all four shift-grip producers run after nitrous scaling across drive families and classes");
    }
}

void runtime_nitrous_grip() {
    using namespace nfsu;
    for(bool drift:{false,true})for(bool drag:{false,true}) {
        auto spec=stock_240sx_vehicle_spec();spec.drift_mode=drift;const VehicleModel model(spec);
        VehicleState normal;VehiclePose pose;pose.speed=10;check(model.reset(normal,pose),"nitrous grip fixture reset");
        auto active=normal;VehicleInput input;input.drag_mode=drag;input.throttle=1;
        input.world_clock_valid=true;input.world_clock=input.nitrous_clock=2000;
        VehicleTelemetry a,b;
        check(model.step(normal,input,VehicleFlatGround{},a,0,1.F/240.F),"ordinary grip producer");
        input.nitrous_active=true;
        check(model.step(active,input,VehicleFlatGround{},b,0,1.F/240.F),"active nitrous grip producer");
        for(unsigned k=0;k<4;++k)check(active.wheels[k].owner_grip==normal.wheels[k].owner_grip*(drag?.6F:1.F),
            "drag-only nitrous factor reaches every wheel without changing drift or ordinary mode");
    }
}

void runtime_owner_motion() {
    using namespace nfsu;
    auto spec=stock_240sx_vehicle_spec();spec.drift_mode=true;
    const VehicleModel model(spec);VehicleState base;VehiclePose pose;pose.speed=10;
    check(model.reset(base,pose),"owner epoch reset");
    base.owner_motion.axes={{{{1,0,0}},{{0,1,0}},{{0,0,1}}}};
    base.owner_motion.velocity={{10,0,0}};base.owner_motion.angular_velocity={{0,0,.5F}};
    base.owner_motion.acceleration={{1.25F,-2.5F,3.75F}};
    base.owner_motion.heading=0;
    auto turned=base;turned.owner_motion.heading=1000;
    const auto held=turned.owner_motion;
    VehicleInput input;VehicleFlatGround ground;VehicleTelemetry a,b;
    check(model.step(base,input,ground,a,0,0,false,true,true,true,1.F/240.F),"base drift refresh");
    check(model.step(turned,input,ground,b,0,0,false,true,true,true,1.F/240.F),"cached drift refresh");
    const auto drift=drift_forces(1000,.5F,spec.handling.rear_drive_fraction,spec.drift_difficulty);
    check(drift.torque!=0&&std::abs((turned.prepared_torque.z-base.prepared_torque.z)-drift.torque*spec.approx.unit_scale)<.00001,
          "drift callback uses published heading and yaw rather than live rigid data");
    check(turned.owner_motion.axes==held.axes&&turned.owner_motion.velocity==held.velocity&&
          turned.owner_motion.angular_velocity==held.angular_velocity&&turned.owner_motion.heading==held.heading,
          "component refresh preserves actor motion epoch");
    check(model.step(turned,input,ground,b,1.F/60.F,1.F/240.F),"outer actor motion publication");
    check(turned.owner_motion.axes==turned.rigid_body.axes&&
          turned.owner_motion.velocity==turned.rigid_body.velocity&&
          turned.owner_motion.angular_velocity==turned.rigid_body.angular_velocity,
          "outer publication replaces actor motion from the rigid body");
    check(turned.owner_motion.acceleration==held.acceleration,
          "physics publication leaves the world derivative to the post-contact pass");
}
void original_gear_policies() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    const auto h=stock_240sx_handling();
    for(const auto& c:gear_policy_cases) {
        int gear=2;PlayerGearState b;b.mode=int(c[0]);b.clutch=b.mode==2?1.1F:.8F;
        b.requested_gear=int(c[4]);b.feedback_scale=-.9F;b.shift_pending=true;
        b.up_offset=-12;b.down_offset=-34;
        PlayerEngineState e;e.angular_speed=500;e.throttle_multiplier=.123F;
        std::array<PlayerWheelWork,4> w{};
        for(unsigned i=0;i<4;++i){w[i].spin=10.F*float(i+1);w[i].contact=true;w[i].cached_slip=real(c[5]);}
        std::uint32_t rng=12345;
        player_gear_update(h,gear,b,e,w,real(c[3]),20.F,nullptr,&rng,c[1]!=0,c[2]!=0);
        const std::uint32_t actual[]={std::uint32_t(gear),std::uint32_t(b.mode),bits(b.clutch),
            bits(b.feedback_scale),bits(e.throttle_multiplier),bits(e.angular_speed),
            bits(b.wheel_engine_speed),std::uint32_t(b.shift_pending),bits(b.up_offset),
            bits(b.down_offset),rng,bits(w[0].spin),bits(w[1].spin),bits(w[2].spin),bits(w[3].spin)};
        for(unsigned i=0;i<15;++i)check(actual[i]==c[6+i],"original gearbox assist/override state and RNG");
    }
    for(const auto& c:shift_boundary_cases)
        check(bits(player_drag_shift_quality(real(c[0]),real(c[1]),c[2],c[3],real(c[4])))==c[5],
              "46E940 half-quality equality belongs to .85 tier");
}
void original_front_drive_torque() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:front_drive_torque_cases) {
        auto h=stock_240sx_handling();h.rear_drive_fraction=real(c[0]);h.centre_of_mass[2]=real(c[3]);
        PlayerRigidBodyState body;body.torque={{.125F,-.25F,.5F}};
        for(unsigned k=0;k<3;++k){body.velocity[k]=real(c[4+k]);for(unsigned j=0;j<3;++j)body.axes[k][j]=real(c[7+k*3+j]);}
        std::array<PlayerWheelWork,4>w{};
        for(unsigned k=0;k<2;++k){w[k].heading_x=real(c[16+k*4]);w[k].side_x=real(c[17+k*4]);w[k].force_long=real(c[18+k*4]);w[k].force_lat=real(c[19+k*4]);}
        player_front_drive_torque(h,body,w,c[1],c[2]!=0);
        for(unsigned k=0;k<3;++k)check(bits(body.torque[k])==c[24+k],"479C30 front-drive published-axis torque and boundary gates");
    }
}
void runtime_gear_policy_dispatch() {
    using namespace nfsu;
    for(bool drift:{false,true})for(bool drag:{false,true})for(bool handbrake:{false,true}) {
        auto spec=stock_240sx_vehicle_spec();spec.drift_mode=drift;const VehicleModel model(spec);
        VehiclePose pose;pose.speed=2;pose.gearbox=VehicleGearbox::manual;VehicleState state;VehicleTelemetry t;
        check(model.reset(state,pose),"runtime gearbox policy fixture reset");
        state.transmission.mode=3;state.transmission.clutch=1;state.transmission.requested_gear=state.gear;
        VehicleInput input;input.throttle=1;input.drag_mode=drag;input.handbrake=handbrake;
        check(model.step(state,input,VehicleFlatGround{},t,0,0,false,true,true,true),"runtime policy reaches component callback");
        check(state.transmission.feedback_scale==(drift&&!drag?-.7F:0.F),"vehicle mode dispatches original assisted feedback");
        check((state.transmission.mode==1)==(drift&&!drag&&handbrake),"only assisted handbrake overrides clutch phase");
    }
}
void original_launch_feedback() {
    using namespace nfsu;
    const auto scalar=[](unsigned w){float f;std::memcpy(&f,&w,4);return f;};
    const auto bits=[](float f){unsigned w;std::memcpy(&w,&f,4);return w;};
    const auto h=stock_240sx_handling();
    for(const auto& c:kLaunchFeedbackNative) {
        PlayerEngineState engine;engine.angular_speed=scalar(c[3]);engine.feedback_torque=scalar(c[4]);
        PlayerGearState box;box.mode=int(c[1]);box.feedback_scale=scalar(c[2]);
        std::array<PlayerWheelWork,4> wheels{};for(auto&w:wheels)w.contact=true;
        const float crank=player_engine_torque(h,engine,int(c[0]),scalar(c[5]));
        player_engine_feedback_finalize(h,int(c[0]),box,engine,wheels,scalar(c[5]),crank);
        check(bits(engine.feedback_torque)==c[6],"original nonzero launch feedback curve");
    }
    PlayerEngineState engine;PlayerGearState box;box.mode=3;box.requested_gear=kVehicleGearFirst;
    std::array<PlayerWheelWork,4> wheels{};int gear=kVehicleGearNeutral;
    player_gear_update(h,gear,box,engine,wheels,1.F);
    check(box.feedback_scale==-.9F,"neutral-first retains launch feedback while clutch opens");
    box.mode=3;gear=kVehicleGearFirst;player_gear_update(h,gear,box,engine,wheels,1.F);
    check(box.feedback_scale==0,"engaged campaign restores ordinary feedback descriptor");
}
#include "drag_launch_native.inc"
void original_drag_launch() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:drag_launch_targets) {
        auto h=stock_240sx_handling();h.rear_drive_fraction=real(c[0]);
        h.idle_rpm=real(c[1]);h.redline_rpm=real(c[2]);h.shift_fraction=real(c[3]);
        check(bits(player_drag_launch_rpm(h))==c[4],"original neutral target with drive-class multiplier");
    }
    for(const auto& c:drag_launch_requests) {
        PlayerGearState box;PlayerEngineState engine;box.mode=3;
        box.requested_gear=2;box.shift_quality=player_drag_shift_quality(real(c[0]),5800.F,c[1],1,real(c[2]));
        check(bits(box.shift_quality)==c[4],"original neutral to first request quality");
        engine.throttle_multiplier=1;player_drag_shift_boost(box,engine,40000);
        check(bits(engine.throttle_multiplier)==c[5],"original launch quality reaches torque multiplier");
    }
}

void original_material_surfaces() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(unsigned i=0;i<29;++i) {
        PlayerSurfaceFactors f;check(player_surface_factors(i,f),"original material lookup");
        const std::array<float,5> actual{{f.static_grip,f.sliding_grip,f.rolling_drag,f.bump_frequency,f.bump_amplitude}};
        for(unsigned j=0;j<5;++j)check(bits(actual[j])==surface_factors[i][j],"original material table bits");
    }
    for(const auto& c:surface_bumps) {
        float value=0;check(player_surface_height(c[0],real(c[1]),real(c[2]),value),"original bump lookup");
        if(bits(value)!=c[3]) {std::cerr<<"bump material="<<c[0]<<" expected="<<c[3]<<" actual="<<bits(value)<<'\n';++failures;}
    }
    for(const auto& c:surface_wheels) {
        PlayerWheelWork w;check(player_surface_factors(c[0],w.surface),"wheel material lookup");
        w.spin=real(c[1]);w.velocity_long=real(c[2]);w.velocity_lat=real(c[3]);
        w.torque=real(c[4]);w.service=real(c[5]);w.locked=c[6]!=0;w.load=3;w.contact=true;w.owner_speed=20;
        const auto h=stock_240sx_handling();player_wheel_prepare(h,0,w);player_wheel_limit(h,0,w);
        const std::array<std::uint32_t,7> actual{{bits(w.spin),bits(w.torque),bits(w.force_long),bits(w.force_lat),bits(w.slip),unsigned(w.locked),unsigned(w.sliding)}};
        for(unsigned j=0;j<7;++j)if(actual[j]!=c[7+j]) {
            std::cerr<<"surface force material="<<c[0]<<" field="<<j<<" expected="<<c[7+j]<<" actual="<<actual[j]<<'\n';++failures;
        }
        check(bits(w.effect_slip[0])==c[16]&&bits(w.effect_slip[1])==c[17],
              "original exported wheel slip differs from raw slip outside sliding");
        const float rate=player_wheel_acceleration(h,0,w,1.F/120.F);
        check(bits(rate)==c[14]&&bits(w.history_torque)==c[15],"original surface wheel derivative and retained history");
    }
    PlayerSurfaceFactors f;f.static_grip=7;float height=9;
    check(!player_surface_factors(29,f)&&f.static_grip==7,"unknown material refuses without substitution");
    check(!player_surface_height(29,0,0,height)&&height==9,"unknown bump refuses without substitution");
}

struct DragHeatCase {std::int32_t clock;bool held;int gear;std::uint32_t quality,angular,heat,time,since,blown;};
struct DragQualityCase {std::uint32_t rpm,up,category,gear,scale,quality;};
struct DragBoostCase {int mode;std::uint32_t quality,clock,multiplier,since,after_quality;};
#include "career_drag_native_cases.inc"
void original_drag_engine() {
    using namespace nfsu;
    const auto real=[](std::uint32_t word){float value;std::memcpy(&value,&word,4);return value;};
    const auto word=[](float value){std::uint32_t result;std::memcpy(&result,&value,4);return result;};
    VehicleHandling h;h.idle_rpm=1000;h.redline_rpm=7000;h.max_rpm=8000;
    for(const auto& sequence:drag_heat_cases) {
        PlayerEngineState engine;PlayerGearState box;
        for(const auto& v:sequence) {
            engine.angular_speed=real(v.angular);box.shift_quality=real(v.quality);
            player_drag_heat_update(h,engine,box,v.gear,v.clock,v.held);
            check(word(engine.heat)==v.heat&&word(engine.heat_time)==v.time&&
                  word(engine.overheat_since)==v.since&&engine.blown==bool(v.blown),
                  "original drag heating, cooling, grid hold and failure state");
        }
    }
    // PC 1.4 46CA90, gear 3, 400 ticks after the previous update.
    PlayerEngineState limit;
    PlayerGearState box;
    limit.angular_speed=7500.F*kPlayerRpmToRadS;
    limit.heat_time=10.F;
    limit.heat=1.F;
    player_drag_heat_update(h,limit,box,3,40400,false);
    check(limit.heat==1.F&&!limit.blown,"drag heating stops at exactly one");
    limit.heat_time=10.F;
    limit.heat=.99F;
    player_drag_heat_update(h,limit,box,3,40400,false);
    check(word(limit.heat)==0x3F833334U&&!limit.blown,"last drag heating step may cross one");
    for(const auto& v:drag_quality_cases)
        check(word(player_drag_shift_quality(real(v.rpm),real(v.up),v.category,v.gear,real(v.scale)))==v.quality,
              "original drag early, good, perfect and late shift quality");
    for(const auto& v:drag_boost_cases) {
        PlayerEngineState engine;PlayerGearState box;
        box.mode=v.mode;box.shift_quality=real(v.quality);box.shift_boost_since=10.F;
        player_drag_shift_boost(box,engine,std::int32_t(v.clock));
        check(word(engine.throttle_multiplier)==v.multiplier&&word(box.shift_boost_since)==v.since&&
              word(box.shift_quality)==v.after_quality,"original drag shift pulse expiration and clutch gate");
    }
}

#include "drag_mechanics_native.inc"
#include "drag_world_rng_native.inc"
void original_drag_mechanics() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& v:drag_clutch_native) {
        VehicleHandling h;h.clutch_rate=real(v[4]);PlayerGearState box;
        box.clutch=.5F;box.mode=int(v[0]);box.requested_gear=int(v[1]);box.shift_quality=real(v[2]);
        player_gear_integrate(h,box,real(v[5]),real(v[3]));
        check(bits(box.clutch)==v[6],"original drag quality/profile clutch derivative");
    }
    {
        const auto h=stock_240sx_vehicle_spec().handling;
        PlayerGearState boxes[2];PlayerEngineState engines[2];int gears[2]={2,2};
        std::array<PlayerWheelWork,4> wheels{};std::uint32_t world=drag_world_draws[0][1];
        for(const auto& v:drag_world_draws) {
            const auto actor=v[0];auto& box=boxes[actor];
            const auto& b=drag_world_bounds[actor];
            const std::array<float,4> bounds{{real(b[0]),real(b[1]),real(b[2]),real(b[3])}};
            check(world==v[1],"original next actor sees prior shared-world RNG");
            box.mode=1;box.shift_pending=true;box.requested_gear=3;
            player_gear_update(h,gears[actor],box,engines[actor],wheels,1.F,0.F,&bounds,&world);
            check(bits(box.up_offset)==v[2]&&bits(box.down_offset)==v[3]&&world==v[4],
                  "original interleaved A/B/A gear commits consume shared world draws");
        }
        const auto before=world;boxes[0].mode=3;boxes[0].requested_gear=gears[0];
        player_gear_update(h,gears[0],boxes[0],engines[0],wheels,1.F,0.F,nullptr,&world);
        check(world==before,"ordinary completed clutch does not consume random draws");
    }
    for(const auto& v:drag_shift_rng_native) {
        PlayerGearState box;box.rng_state=v[1];
        const std::array<float,4> bounds{{real(v[2]),real(v[3]),real(v[4]),real(v[5])}};
        player_gear_randomize(box,&bounds);
        check(bits(box.up_offset)==v[6]&&bits(box.down_offset)==v[7]&&box.rng_state==v[8],
              "original selected-context drag shift randomization");
    }
}

void publication_and_reset() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    VehicleState a,b;VehiclePose pose;pose.speed=25.0;
    check(model.reset(a,pose),"moving reset");b=a;
    check(a.transmission.mode==3&&a.transmission.clutch==1.0F&&
          a.transmission.requested_gear==a.gear&&a.transmission.previous_slip_rpm==0.0F,
          "original completed reset closes the clutch with matching current/requested gear");
    // 46DB60 samples the wheels before committing the requested gear.
    auto launch=a;
    launch.gear=kVehicleGearNeutral;
    launch.transmission.mode=1;
    launch.transmission.requested_gear=kVehicleGearFirst;
    launch.transmission.shift_pending=true;
    launch.transmission.clutch=0.F;
    launch.forces_prepared=true;
    VehicleInput launch_input;
    launch_input.throttle=1;
    VehicleTelemetry shift_step;
    check(model.step(launch,launch_input,VehicleFlatGround{},shift_step,0,1.0/240,false,false)&&
          launch.gear==kVehicleGearFirst&&launch.transmission.mode==2&&
          launch.transmission.wheel_engine_speed==0.F&&launch.wheels[0].spin>1.F,
          "shift commit retains the wheel speed sampled in neutral until the next gearbox update");
    PlayerGearState neutral{};
    neutral.mode=0;neutral.clutch=.25F;
    PlayerEngineState revving{};
    revving.angular_speed=776.44744873046875F;
    const float neutral_torque=player_clutch_torque(model.spec().handling,revving,neutral,
                                                    kVehicleGearNeutral,0,0);
    check(neutral_torque==0.F&&neutral.previous_slip_rpm==-7414.53271484375F,
          "neutral retains the original clutch slip while transmitting no torque");
    a.engine_rpm=7000.0;b.engine_rpm=3000.0;
    VehicleInput input;input.brake=1.0;
    VehicleTelemetry ta,tb;
    const auto cached=a.owner_speeds;
    for (unsigned step=0;step<48;++step) {
        check(model.step(a,input,VehicleFlatGround(),ta,0.0),"unpublished first solver slice");
        check(model.step(b,input,VehicleFlatGround(),tb,0.0),"unpublished twin slice");
        check(a.engine_rpm==7000.0&&b.engine_rpm==3000.0,"suppressed publication retains actor values");
        check(a.owner_speeds.forward==cached.forward&&a.owner_speeds.magnitude==cached.magnitude,
              "solver slices retain previous outer-frame actor speed fields");
        check(a.engine.angular_speed==b.engine.angular_speed&&a.velocity.x==b.velocity.x&&
              a.transmission.clutch==b.transmission.clutch&&a.gear==b.gear&&
              a.wheels[2].spin==b.wheels[2].spin,"actor RPM does not feed physical engine or gearbox");
    }
    const float previous=static_cast<float>(a.engine_rpm);
    check(model.step(a,input,VehicleFlatGround(),ta,1.0/60.0),"unsplit publication slice");
    const float maximum_drop=(2.5F/model.spec().handling.engine_inertia)*(1.0F/60.0F);
    check(a.engine_rpm>=previous-maximum_drop-0.001F,"falling actor RPM respects original unsplit slope");
    check(a.engine_rpm!=a.wheel_rpm,"falling publication remains distinct from mechanical wheel RPM");
    check(a.owner_speeds.magnitude!=cached.magnitude,"outer publication refreshes completed body speed");
    a.wheels[2].history_torque=9.0F;a.transmission.shift_pending=true;a.engine.cutoff_until=99.0F;
    check(model.reset(a,VehiclePose()),"reset after mechanical history");
    check(a.wheels[2].history_torque==0.0F&&a.wheels[2].spin_direction==1&&
          !a.transmission.shift_pending&&a.engine.cutoff_until==0.0F,
          "reset clears wheel history, shift request and cutoff");
    check(a.transmission.mode==3&&a.transmission.clutch==1.0F,
          "stopped reset also uses authentic completed gearbox state");
    check(std::fabs(a.engine.angular_speed*kPlayerRadSToRpm-model.spec().handling.idle_rpm)<0.001F,
          "reset initializes physical angular speed once");
    const auto before=a;
    check(!model.step(a,input,VehicleFlatGround(),ta,std::numeric_limits<double>::quiet_NaN()),
          "nonfinite publication interval refused");
    check(a.step==before.step&&a.engine.angular_speed==before.engine.angular_speed,"refusal preserves state");
}

void wheel_history_and_player_brake() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    PlayerWheelWork wheel;wheel.spin=26.0F;wheel.contact=true;wheel.load=3.0F;
    wheel.service=1.0F;wheel.velocity_long=8.316501835256739F;wheel.owner_speed=wheel.velocity_long;
    player_wheel_prepare(h,0,wheel);
    check(!wheel.locked&&wheel.spin==26.0F,"player full service does not apply selector3 front26 pin");
    PlayerWheelWork slow;slow.spin=16.0F;slow.contact=true;slow.load=3.0F;
    slow.service=1.0F;slow.velocity_long=8.316501835256739F;slow.owner_speed=slow.velocity_long;
    player_wheel_prepare(h,2,slow);
    check(!slow.locked&&slow.spin==16.0F,
          "capacity includes longitudinal velocity demand, preserving original rear16 rolling state");
    PlayerWheelWork rear;rear.spin=26.0F;rear.contact=true;rear.load=3.0F;
    rear.service=1.0F;rear.velocity_long=8.316501835256739F;rear.velocity_lat=4.0F;
    rear.owner_speed=9.227F;
    player_wheel_prepare(h,2,rear);
    check(!rear.sliding&&rear.force_lat<0.0F,
          "original radians threshold retains standing rear26 tyre in lateral4 fixture");
    auto twin=wheel;twin.history_torque=0.25F;
    const float rate=player_wheel_acceleration(h,0,wheel,1.0F/120.0F);
    const float twin_rate=player_wheel_acceleration(h,0,twin,1.0F/120.0F);
    player_wheel_integrate(wheel,rate,1.0F/120.0F);
    player_wheel_integrate(twin,twin_rate,1.0F/120.0F);
    check(twin.spin!=wheel.spin,"same current spin and force with different torque history has different future");
    VehicleTelemetry ta,tb;ta.wheels[0].spin=tb.wheels[0].spin=26.0;
    tb.wheel_history_torque[0]=0.25F;
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> ba{},bb{};
    encode_vehicle_telemetry(ta,ba);encode_vehicle_telemetry(tb,bb);
    check(ba!=bb,"canonical telemetry identifies torque-history futures");
    tb=ta;tb.transmission.requested_gear=3;
    encode_vehicle_telemetry(tb,bb);check(ba!=bb,"canonical telemetry identifies pending gear request");
}

void service_brake_routing() {
    using namespace nfsu;
    const auto spec=stock_240sx_vehicle_spec();
    const VehicleModel model(spec);
    const auto wheel_torques=[&](bool grid,float gas,float brake,float speed) {
        VehicleState state;VehicleTelemetry telemetry;
        check(model.reset(state,VehiclePose{}),"service brake fixture resets");
        state.gear=state.published_gear=state.transmission.requested_gear=kVehicleGearNeutral;
        state.owner_speeds.forward=speed;state.owner_speeds.magnitude=std::abs(speed);
        VehicleInput input;input.on_start_grid=grid;input.race_active=!grid;
        input.throttle=gas;input.brake=brake;
        check(model.step(state,input,VehicleFlatGround{},telemetry,0,0,false,false,true,true),
              "prepare wheel forces without integrating or turning the wheels");
        std::array<float,4> torque{};
        for(unsigned k=0;k<torque.size();++k)torque[k]=state.wheels[k].prepared_torque;
        return torque;
    };
    const auto parked=wheel_torques(true,1,1,0);
    const auto normal=wheel_torques(false,.8F,1,0);
    check(parked[0]==normal[0] && parked[1]==normal[1] && normal[0]>0,
          "grid hold keeps the front service brakes");
    check(parked[2]==0 && parked[3]==0 && normal[2]>0 && normal[3]>0,
          "grid hold releases both rear service brakes until GO");
    const auto overlap=wheel_torques(false,1,1,0);
    check(overlap==parked,"stationary active racer with both pedals releases the rear axle");
    const auto slow=wheel_torques(false,1,1,2);
    const float rear=(spec.handling.service_brake*((2.F*2.237F)*.05F))*4.F;
    check(slow[2]==rear && slow[3]==rear,"overlapping pedals use signed road speed for rear braking");
    check(wheel_torques(false,1,1,5)==normal,"ordinary axle bias resumes at road speed");
    check(wheel_torques(false,1,.5F,0)[2]>0,"half brake remains in ordinary axle bias");
}

void shift_cycle_and_differential_sync() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    PlayerEngineState engine;player_engine_reset(engine,5000.0F);
    PlayerGearState box;box.mode=3;box.clutch=1.0F;box.requested_gear=3;player_gear_seed(box,12345U);
    std::array<PlayerWheelWork,4> wheels{};
    for (auto& w:wheels) {w.spin=30.0F;w.contact=true;}
    int gear=2;
    player_gear_update(h,gear,box,engine,wheels,1.0F);
    check(gear==2&&box.mode==0&&box.shift_pending,"shift request starts disengagement before gear changes");
    unsigned ticks=0;
    while (gear==2&&ticks<120) {
        player_gear_integrate(h,box,1.0F/120.0F);
        player_gear_update(h,gear,box,engine,wheels,1.0F);++ticks;
    }
    check(gear==3&&box.mode==2&&ticks>1&&!box.shift_pending,"gear changes through open clutch before engagement");
    check(box.rng_state!=808147100U&&box.up_offset>=-100.0F&&box.up_offset<=0.0F,
          "completed shift consumes deterministic RNG offset");
    for (const float speed:{0.0F,30.0F}) {
        player_engine_reset(engine,6000.0F);box.mode=3;box.requested_gear=gear;
        wheels[2].spin=20.0F;wheels[3].spin=40.0F;
        wheels[2].cached_slip=wheels[3].cached_slip=1.0F;
        player_gear_update(h,gear,box,engine,wheels,1.0F,speed);
        check(speed==0.0F?wheels[2].spin==wheels[3].spin:
              std::fabs((wheels[3].spin-wheels[2].spin)-20.0F)<0.0001F,
              "wheel synchronization respects low versus high owner forward-speed branch");
    }
    player_engine_reset(engine,6000.0F);wheels[2].spin=20.0F;wheels[3].spin=40.0F;
    wheels[2].contact=wheels[3].contact=false;
    player_gear_update(h,gear,box,engine,wheels,1.0F,30.0F);
    check(wheels[2].spin==wheels[3].spin,"airborne driven pair uses averaged synchronization");
}

void gearbox_contact_transition() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    VehiclePose pose;pose.speed=25;
    VehicleInput input;input.throttle=1;
    for(bool lifting:{true,false}) {
        VehicleState state;VehicleTelemetry t;
        check(model.reset(state,pose),"contact transition resets moving car");
        state.forces_prepared=true;
        for(auto& w:state.wheels) w.contact=false;
        state.wheels[3].contact=lifting;
        state.wheels[2].spin=70;state.wheels[3].spin=80;
        for(unsigned k=2;k<4;++k) {
            state.wheels[k].prepared_slip=1.F;
            state.wheels[k].prepared_sliding=true;
        }
        const VehicleFlatGround ground(lifting?-10.0:0.0);
        check(model.step(state,input,ground,t,0,1.0/240.0,false),
              "contact transition completes an ordinary solver slice");
        // 46D8B0 reads the last 4783C0 wheel flags, before the new flags
        // reach the tyre force callback in this same slice.
        check(lifting?state.wheels[2].spin<state.wheels[3].spin:
                      state.wheels[2].spin==state.wheels[3].spin,
              "high-speed driven pair synchronizes against prior contact");
        check(t.grounded_wheels==(lifting?0U:4U) &&
              state.wheels[3].contact==!lifting && (state.wheels[3].prepared_load>0)==!lifting,
              "tyre force and published contact consume the new strut result");
    }
}

void retained_wheel_slip_epoch() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    // Actual complete46DB60 on ordinary builtin acceleration callback inputs
    // at b706e3a, steps102/103, genuine stock constructors and explicit007F.
    //586E3F cleared160;46D830 still reads the prior58747D copy at164.
    const std::array<float,2> engine_speed{{83.98503112792969F,84.5802993774414F}};
    const std::array<float,2> left_spin{{6.012031555175781F,5.998802661895752F}};
    const std::array<float,2> right_spin{{6.012565612792969F,5.999026298522949F}};
    const std::array<float,2> prior_left{{0.014585733413696289F,0.015639781951904297F}};
    const std::array<float,2> prior_right{{0.014148116111755371F,0.016367316246032715F}};
    const std::array<float,2> original_spin{{6.193748950958252F,6.237648963928223F}};
    for(unsigned k=0;k<2;++k) {
        PlayerEngineState engine;engine.angular_speed=engine_speed[k];
        PlayerGearState box;box.mode=3;box.clutch=1;box.requested_gear=kVehicleGearFirst;
        int gear=kVehicleGearFirst;std::array<PlayerWheelWork,4> wheels{};
        wheels[2].spin=left_spin[k];wheels[3].spin=right_spin[k];
        wheels[2].contact=wheels[3].contact=true;
        wheels[2].cached_slip=prior_left[k];wheels[3].cached_slip=prior_right[k];
        player_gear_update(h,gear,box,engine,wheels,1,1.8732101917266846F);
        check(wheels[2].spin==original_spin[k]&&wheels[3].spin==original_spin[k]&&
              box.wheel_engine_speed==engine_speed[k]&&engine.angular_speed==engine_speed[k],
              "original launch synchronizes driven spins using retained164 with cleared160");
        check(wheels[2].slip==0&&wheels[3].slip==0&&
              wheels[2].cached_slip==prior_left[k]&&wheels[3].cached_slip==prior_right[k],
              "gear update preserves both slip epochs until the wheel producer");
        wheels[2].spin=left_spin[k];wheels[3].spin=right_spin[k];
        wheels[2].slip=wheels[3].slip=1;
        wheels[2].cached_slip=wheels[3].cached_slip=-1;
        player_gear_update(h,gear,box,engine,wheels,1,0);
        check(wheels[2].spin==left_spin[k]&&wheels[3].spin==right_spin[k],
              "positive current160 cannot override nonpositive retained164 at gearbox update");
        player_wheel_prepare(h,2,wheels[2]);
        check(wheels[2].cached_slip==wheels[2].slip&&wheels[2].cached_slip>0,
              "wheel producer replaces160 and164 together before feedback");
    }
    const VehicleModel model(stock_240sx_vehicle_spec());
    for(const double dt:{1.0/120.0,1.0/240.0}) {
        VehiclePose pose;pose.speed=2;pose.gearbox=VehicleGearbox::manual;
        VehicleState positive,negative;VehicleTelemetry a,b;
        check(model.reset(positive,pose),"retained slip runtime reset");
        positive.transmission.mode=3;positive.transmission.clutch=1;
        positive.transmission.requested_gear=positive.gear;
        positive.engine.angular_speed=120;
        for(auto& w:positive.wheels) w.prepared_slip=.01F;
        negative=positive;for(auto& w:negative.wheels) w.prepared_slip=-.01F;
        VehicleInput gas;gas.throttle=1;
        // Check the first component callback itself. A whole solver step
        // performs another wheel producer and gearbox callback, so equality
        // there does not identify the retained-slip consumer's epoch.
        check(model.step(positive,gas,VehicleFlatGround{},a,0,0,false,true,true,true)&&
              model.step(negative,gas,VehicleFlatGround{},b,0,0,false,true,true,true),
              "both saved slip histories complete the initial runtime callback");
        check(positive.wheels[2].spin!=negative.wheels[2].spin&&
              positive.transmission.wheel_engine_speed==positive.engine.angular_speed,
              "runtime wires saved prepared slip into gearbox before new force preparation");
        check(model.step(positive,gas,VehicleFlatGround{},a,0,dt,true)&&
              model.step(negative,gas,VehicleFlatGround{},b,0,dt,true),
              "both retained-slip histories advance after the isolated callback");
        std::array<std::uint8_t,kVehicleTelemetryRecordBytes> ba{},bb{};
        encode_vehicle_telemetry(a,ba);encode_vehicle_telemetry(b,bb);
        check(ba!=bb,"retained slip changes the recorded completed mechanical future");
        auto saved=positive;VehicleTelemetry resumed;
        for(unsigned slice=0;slice<4;++slice) {
            const double publication=slice==3?dt*4:0;
            check(model.step(positive,gas,VehicleFlatGround{},a,publication,dt,slice==0)&&
                  model.step(saved,gas,VehicleFlatGround{},resumed,publication,dt,slice==0),
                  "saved slip epoch resumes across four solver slices");
            encode_vehicle_telemetry(a,ba);encode_vehicle_telemetry(resumed,bb);
            check(ba==bb,"completed saved state supplies identical next slip epochs and publication");
        }
    }
}

void owner_speed_domains() {
    using namespace nfsu;
    const VehicleVec3 forward{1.0,0.0,0.0};
    const auto reverse=player_publish_owner_speeds({-8.0,0.0,0.0},forward);
    const auto lateral=player_publish_owner_speeds({0.0,4.0,0.0},forward);
    check(reverse.forward==-8.0F&&reverse.magnitude==8.0F,
          "original owner390 is signed forward and owner394 is magnitude on reverse");
    check(lateral.forward==0.0F&&lateral.magnitude==4.0F,
          "lateral velocity separates original speed fields");
    const auto diagonal=player_publish_owner_speeds({-8.0,4.0,0.0},{0.6,0.8,0.0});
    check(diagonal.forward==-1.6000001430511475F&&diagonal.magnitude==8.944272041320801F,
          "original publisher float order matches rotated-heading witness");
    VehicleTelemetry a,b;b.owner_speeds=lateral;
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> ba{},bb{};
    encode_vehicle_telemetry(a,ba);encode_vehicle_telemetry(b,bb);
    check(ba!=bb,"canonical telemetry retains actor speed inputs across solver slices");
}

void steered_constraint_witness() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    for (const bool rotated_body:{false,true}) {
    std::array<PlayerWheelWork,4> wheels{};
    for (std::size_t k=0;k<4;++k) {
        auto& w=wheels[k];
        w.spin=26.0F;w.contact=true;w.load=3.0F;w.service=1.0F;w.owner_speed=8.3165F;
        const float hx=k<2?0.96F:1.0F,hy=k<2?0.28F:0.0F;
        w.heading_x=hx;w.heading_y=hy;w.side_x=-hy;w.side_y=hx;
        const float bx=rotated_body?0.6F:1.0F,by=rotated_body?0.8F:0.0F;
        const float vx=rotated_body?4.9899F:8.316501835256739F,vy=rotated_body?6.6532F:0.0F;
        const float global_hx=bx*hx-by*hy,global_hy=by*hx+bx*hy;
        const float global_sx=bx*(-hy)-by*hx,global_sy=by*(-hy)+bx*hx;
        w.velocity_long=vy*global_hy+vx*global_hx;
        w.velocity_lat=vy*global_sy+vx*global_sx;
        w.position_x=h.wheels[k].longitudinal-h.centre_of_mass[0];
        w.position_y=h.wheels[k].lateral;
        player_wheel_prepare(h,k,w);
    }
    for (unsigned pass=0;pass<5;++pass) player_body_wheel_constraints(h,wheels,0.0F,0.0F);
    for (std::size_t k=0;k<4;++k) player_wheel_limit(h,k,wheels[k]);
    // Original full478570/587830: neutral, initial spin26, supplied front
    // relative basis(0.96,0.28), body identity or(0.6,0.8), stock geometry,
    // load3/service1. Each explicit original fixture pins these force bits.
    // B0/C0 and B0/B4 differ in this fixture; straight cases cannot expose it.
    const std::array<float,4> original_long{{-2.1532840728759766F,-2.481177806854248F,
                                          -3.9759674072265625F,-3.482743263244629F}};
    const std::array<float,4> original_lat{{4.617764949798584F,4.421684741973877F,0.0F,0.0F}};
    for (std::size_t k=0;k<4;++k)
        check(wheels[k].force_long==original_long[k]&&wheels[k].force_lat==original_lat[k],
              "steered original constraint witness retains distinct source matrix operands");
    }
}

void strut_hub_and_world_force_witness() {
    using namespace nfsu;
    const std::array<VehicleVec3,3> identity{{{1,0,0},{0,1,0},{0,0,1}}};
    const std::array<VehicleVec3,3> pitch{{{.96,0,-.28},{0,1,0},{.28,0,.96}}};
    const auto plain=player_hub_velocity(identity,{1.14,.73,-.33},{4,2,.1},{.2,-.3,.4});
    const auto pitched=player_hub_velocity(pitch,{1.14,.73,-.33},{4,2,.1},{.2,-.3,.4});
    // Original588900..5889C2, supplied current matrices and hub arm.
    check(plain.x==3.806999921798706&&plain.y==2.5220000743865967&&
          plain.z==.5880000591278076,"original hub velocity uses current rigid rotation");
    check(pitched.x==3.8987998962402344&&pitched.y==2.5279998779296875&&
          pitched.z==.5466000437736511,"pitched original hub velocity retains float order");
    const std::array<VehicleVec3,3> golf_axes{{
        {0x1.eae4f8p-1F,0x1.22f9b6p-2F,-0x1.15eb1ep-15F},
        {-0x1.22f9b6p-2F,0x1.eae4f8p-1F,0x1.bb1c76p-14F},
        {0x1.03273cp-14F,-0x1.815bdap-14F,1}}};
    const auto rear=player_hub_velocity(golf_axes,
        {-0x1.8cfd4cp+0F,-0x1.7ae148p-1F,-0x1.6d4e88p-4F},
        {0x1.3b4716p-4F,0x1.a12ac2p-6F,0x1.ef2a0ap-5F},
        {-0x1.44719ap-8F,0x1.90243cp-8F,0x1.c28774p-9F});
    check(rear.x==0x1.493d4ap-4F&&rear.y==0x1.520a6ep-6F&&rear.z==0x1.2ed44ap-4F,
          "live Golf rear hub velocity after wake");
    // 4785BC..4785E1, supplied Peugeot body force and lateral axis.
    check(player_axis_projection({0x1.9abff4p+1F,0x1.66e7c2p+1F,0x1.22d8c0p-4F},
          {-0x1.0a0376p-2F,0x1.ee6c0cp-1F,-0x1.d14a80p-12F})==0x1.dfc024p+0F,
          "external lateral force enters the five wheel constraint passes in original precision");
    const float longitudinal=player_axis_projection(
        {0x1.293766p-5F,0x1.13cf32p-6F,0x1.3cb848p-4F},
        {0x1.ec4c6ap-1F,0x1.1953bcp-2F,-0x1.2d2a1cp-19F});
    check(0x1.3acc4ep-2F*0x1.245f1ep-3F-longitudinal==0x1.1edd90p-8F,
          "live Tiburon rear tyre publishes the recorded slip at wake");
    const auto at_contact=player_hub_velocity(identity,{1.14,.73,-.63},{4,2,.1},{.2,-.3,.4});
    check(at_contact.y!=plain.y,"contact arm cannot substitute for hub velocity input");
    const std::array<VehicleVec3,3> yaw{{{.6,.8,0},{-.8,.6,0},{0,0,1}}};
    const auto snapshot=player_world_wheel_axes(yaw,identity);
    check(snapshot[0].x==static_cast<double>(.6F)&&snapshot[0].y==static_cast<double>(.8F)&&
          snapshot[1].x==static_cast<double>(-.8F),"world wheel basis uses supplied rigid snapshot");
    const std::array<VehicleVec3,3> delivery_pitch{{{.8,0,-.6},{0,1,0},{.6,0,.8}}};
    const auto force=player_world_wheel_force(delivery_pitch,1,2,3);
    // Full587830 default basis1, independently executed by the reviewer.
    check(force.x==2.6000001430511475&&force.y==2&&force.z==1.8000000715255737,
          "original full wheel force includes Fx Fy load through pitched world axes");
    // Recorded 587DCA output with all three components active, left front.
    const std::array<VehicleVec3,3> captured_axes{{
        {-0x1.53fe40p-7F,-0x1.fff79cp-1F, 0x1.28e800p-12F},
        { 0x1.ffc2acp-1F,-0x1.541ee0p-7F,-0x1.d19ba6p-6F},
        { 0x1.d1a38ep-6F,-0x1.8f8830p-17F,0x1.ffcb0ep-1F}}};
    const auto captured=player_world_wheel_force(captured_axes,0x1.036d9ap+2F,
                                                 -0x1.04d8aap+4F,0x1.6f81a8p+3F);
    check(captured.x==-0x1.002cc8p+4F&&captured.y==-0x1.f12e3cp+1F&&
          captured.z==0x1.7e3870p+3F,"live PC transform preserves wheel force rounding");
    const auto h=stock_240sx_handling();
    check(player_body_inverse_yaw(h,false)==.42239347100257874F&&
          player_body_inverse_yaw(h,true)==.21119673550128937F,
          "original normal and alternate yaw response remain distinct from wheel constraints");
}

void outer_slice_and_selection_phase() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    VehiclePose pose;pose.speed=25;
    VehicleState state;check(model.reset(state,pose),"cadence pose reset");
    const auto cached=state.owner_speeds;const double published=state.engine_rpm;
    VehicleInput input;input.brake=1;
    VehicleTelemetry t;
    for(unsigned k=0;k<4;++k) {
        check(model.step(state,input,VehicleFlatGround(),t,k==3?1.0/60.0:0.0,1.0/240.0,k==0),
              "four original-branch slices complete one outer interval");
        check(t.solver_dt==1.0/240.0,"telemetry identifies actual integration interval");
        if(k<3) check(state.engine_rpm==published&&state.owner_speeds.forward==cached.forward&&
                     state.owner_speeds.magnitude==cached.magnitude,"only last slice publishes completed owner fields");
    }
    check(state.step==4&&std::fabs(state.simulation_seconds-1.0/60.0)<1e-15,
          "four slices advance elapsed clock by one frame rather than four legacy steps");
    check(state.owner_speeds.magnitude!=cached.magnitude,"outer publication follows all four completed slices");
    check(model.reset(state,VehiclePose()),"selection phase reset");
    input={};input.throttle=1;
    check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,true),"first pre-loop selection slice");
    state.engine.angular_speed=8000.0F*kPlayerRpmToRadS;
    state.transmission.mode=3;state.transmission.clutch=1;
    const auto request=state.transmission.requested_gear;
    auto reselection=state;
    check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,false)&&
          state.transmission.requested_gear==request,
          "RPM threshold crossing between slices cannot reselect the request");
    check(model.step(reselection,input,VehicleFlatGround(),t,0,1.0/240.0,true)&&
          reselection.transmission.requested_gear==request+1,
          "same above-threshold input selects at the next outer selection boundary");
    check(model.reset(state,VehiclePose()),"manual edge reset");
    state.gearbox=VehicleGearbox::manual;input.shift=VehicleShift::up;
    for(unsigned k=0;k<4;++k)
        check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,k==0),"manual held outer edge slices");
    check(state.transmission.requested_gear==kVehicleGearFirst+1,"held outer shift is consumed only once");
    check(model.reset(state,VehiclePose()),"airborne flag reset");
    for(auto& wheel:state.wheels) wheel.contact=false;
    state.published_support=0;
    input={};
    check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,true)&&!state.alternate_yaw_active,
          "outer zero-support count selects normal yaw tensor");
    check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,false)&&!state.alternate_yaw_active,
          "support regained during a slice does not change latched outer tensor");
    check(model.step(state,input,VehicleFlatGround(),t,0,1.0/240.0,true)&&state.alternate_yaw_active,
          "next supported outer boundary selects alternate tensor");
    const auto before=state;
    check(!model.step(state,input,VehicleFlatGround(),t,0,0,false)&&state.step==before.step&&
          state.simulation_seconds==before.simulation_seconds,"invalid solver interval refusal is atomic");
    VehicleTelemetry other=t;other.simulation_seconds+=1;
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> a{},b{};
    encode_vehicle_telemetry(t,a);encode_vehicle_telemetry(other,b);
    check(a!=b,"canonical telemetry retains cutoff clock futures");
    other=t;other.alternate_yaw_active=!t.alternate_yaw_active;encode_vehicle_telemetry(other,b);
    check(a!=b,"canonical telemetry retains latched yaw tensor futures");
}

void body_derivative_epoch() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    for(const double dt:{1.0/120.0,1.0/240.0}) {
        VehicleState state;VehicleTelemetry t;
        check(model.reset(state,VehiclePose()),"body derivative rest reset");
        // Isolate the original body-only kernel from the separately recovered
        // post-refresh rest callback: supplied prepared force and input wake.
        state.forces_prepared=true;state.prepared_force={0,19460,0};
        VehicleInput wake;wake.throttle=1;
        const auto before=state;
        check(model.step(state,wake,VehicleFlatGround(),t,0,dt,true),
              "body derivative rest slice completes");
        // Actual body-only46AA40/585410 witness: zero old velocity leaves
        // position fixed even when supplied force changes the new momentum.
        check(state.position.x==static_cast<float>(before.position.x) && state.position.y==static_cast<float>(before.position.y) &&
              state.position.z==static_cast<float>(before.position.z),
              "first body position uses old velocity despite nonzero wheel force");
        check(state.velocity.y!=before.velocity.y,
              "supplied body force changes velocity when original input gate excludes rest");
        check(model.reset(state,VehiclePose()),"moving derivative reset");
        state.velocity={4,2,.1};
        const auto moving=state;
        check(model.step(state,VehicleInput{},VehicleFlatGround(),t,0,dt,true),
              "moving body derivative slice completes");
        const auto integrated_position=[dt](double position,double velocity) {
            return static_cast<float>(position)+static_cast<float>(dt)*static_cast<float>(velocity);
        };
        check(state.position.x==integrated_position(moving.position.x,moving.velocity.x) &&
              state.position.y==integrated_position(moving.position.y,moving.velocity.y) &&
              state.position.z==integrated_position(moving.position.z,moving.velocity.z),
              "position derivative keeps the pre-force velocity epoch at both intervals");
        VehiclePose pose;pose.speed=15;
        check(model.reset(state,pose),"rotation derivative moving reset");
        state.angular_velocity={.2,-.3,.4};
        state.forces_prepared=true;state.prepared_torque={0,0,1000};
        auto turning=state;
        turning.prepared_torque={0,0,-1000};
        VehicleInput turn;turn.throttle=1;turn.steer=1;
        check(model.step(state,wake,VehicleFlatGround(),t,0,dt,true) &&
              model.step(turning,turn,VehicleFlatGround(),t,0,dt,true),
              "paired force inputs complete body slices");
        check(state.orientation.w==turning.orientation.w &&
              state.orientation.x==turning.orientation.x &&
              state.orientation.y==turning.orientation.y &&
              state.orientation.z==turning.orientation.z &&
              state.angular_velocity.z!=turning.angular_velocity.z,
              "different prepared torques cannot change this slice's old-angular-velocity rotation");
    }
}

void completed_rest_phase() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    VehicleState state;VehicleTelemetry t;const VehicleFlatGround ground;
    check(model.reset(state,VehiclePose()),"rest phase reset");
    const VehicleVec3 initial{static_cast<float>(state.position.x),static_cast<float>(state.position.y),
                              static_cast<float>(state.position.z)};
    for(unsigned k=0;k<480;++k)
        check(model.step(state,{},ground,t,k%4==3?1.0/60.0:0,1.0/240.0,k%4==0),"two seconds of rest slices");
    check(state.position.x==initial.x&&state.position.y==initial.y&&state.position.z==initial.z&&
          state.velocity.x==0&&state.velocity.y==0&&state.velocity.z==0&&state.body_rest_state==2,
          "original post-refresh rest transition holds body pose despite standing forces");
    {
        auto held=state;
        for(auto& wheel:held.wheels)wheel.spin_direction=2;
        check(model.step(held,{},ground,t,0,0,false,true,true,true),
              "stationary component refresh");
        for(const auto& wheel:held.wheels)
            check(wheel.spin==0 && wheel.spin_direction==1,
                  "rest clears the previous spin direction before the next driven slice");
    }
    check(state.prepared_force.y!=0&&state.forces_prepared,
          "rest retains authentic next standing force rather than suppressing the producer");
    VehicleInput gas;gas.throttle=1;
    {
        // Remove tyre forces to measure gravity on two successive refreshes.
        const VehicleFlatGround below(-10);
        auto waking=state;
        auto awake=state;
        awake.body_gravity=true;
        awake.rigid_body.gravity=true;
        const auto refresh=[&](VehicleState& car) {
            return model.step(car,gas,below,t,0,0,false,true,true,true);
        };
        const double weight=9.8F*model.spec().handling.mass*model.spec().approx.unit_scale;
        check(refresh(waking)&&refresh(awake)&&waking.body_gravity&&awake.body_gravity,
              "both unsupported cars leave rest on the first refresh");
        check(std::fabs((waking.prepared_force.z-awake.prepared_force.z)-weight)<0.01,
              "first wake preparation retains the gravity flag at refresh entry");
        check(refresh(waking)&&refresh(awake)&&waking.prepared_force.z==awake.prepared_force.z,
              "both cars apply gravity on the following refresh");
    }
    check(model.step(state,gas,ground,t,0,1.0/240.0,true)&&state.body_rest_state==0&&state.body_gravity,
          "first-gear throttle wakes genuine rest transition and restores gravity");
    check(state.velocity.x!=0||state.velocity.y!=0,"wake preserves force-created momentum");
    VehiclePose moving;moving.speed=15;
    check(model.reset(state,moving),"coast rest phase reset");
    check(model.step(state,{},ground,t,0,1.0/240.0,true)&&state.body_rest_state==0&&state.velocity.x>14,
          "coasting at speed retains momentum and excludes sleep");
    VehiclePose airborne;airborne.ground.z=3;
    check(model.reset(state,airborne),"airborne rest phase reset");
    const double height=state.position.z;
    for(unsigned k=0;k<8;++k)
        check(model.step(state,{},ground,t,k%4==3?1.0/60.0:0,1.0/240.0,k%4==0),"airborne gravity slice");
    check(state.published_support==0&&state.body_rest_state==0&&state.body_gravity&&
          state.velocity.z<0&&state.position.z<height,"unsupported spawn adapter falls with gravity");
    check(model.reset(state,VehiclePose()),"published support phase reset");
    state.forces_prepared=true;state.published_support=0;
    check(model.step(state,{},ground,t,0,1.0/240.0,false)&&state.published_support==0&&state.body_rest_state==0,
          "new contacts do not rewrite the original published support between outer exports");
    check(model.step(state,{},ground,t,1.0/60.0,1.0/240.0,false)&&state.published_support==4,
          "outer export publishes completed support");
    state.published_gear=kVehicleGearNeutral;
    check(model.step(state,gas,ground,t,0,1.0/240.0,false)&&state.published_gear==kVehicleGearNeutral&&
          state.body_rest_state==2,"rest uses published neutral gear between exports");
    check(model.step(state,gas,ground,t,1.0/60.0,1.0/240.0,false)&&state.published_gear==state.gear,
          "outer export publishes completed gear");
    check(model.step(state,gas,ground,t,0,1.0/240.0,true)&&state.body_rest_state==0,
          "next original input gate observes the published drive gear");
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> a{},b{};
    encode_vehicle_telemetry(t,a);auto other=t;other.prepared_force.y+=1;encode_vehicle_telemetry(other,b);
    check(a!=b,"canonical record distinguishes next body force futures");
    other=t;other.engine.feedback_torque+=1;encode_vehicle_telemetry(other,b);
    check(a!=b,"canonical record distinguishes persistent next engine feedback");
    other=t;other.wheel_prepared_slip[3]+=1;encode_vehicle_telemetry(other,b);
    check(a!=b,"canonical record distinguishes next wheel derivative slip");
    check(model.reset(state,moving),"prepared future pair reset");
    state.forces_prepared=true;auto twin=state;twin.prepared_force.y=1220;
    VehicleTelemetry twin_t;
    check(model.step(state,gas,ground,t,0,1.0/240.0,true)&&
          model.step(twin,gas,ground,twin_t,0,1.0/240.0,true),"prepared future pair runs");
    check(state.position.x==twin.position.x&&state.position.y==twin.position.y&&
          std::fabs((twin.velocity.y-state.velocity.y)-1.0/240.0)<1e-9,
          "identical body pose/velocity with different cached force has the predicted next velocity");
    auto continued=state;
    for(unsigned k=0;k<80;++k) {
        VehicleInput input=gas;input.brake=k>=40?1:0;input.handbrake=k>=60;
        check(model.step(state,input,ground,t,k%4==3?1.0/60.0:0,1.0/240.0,k%4==0)&&
              model.step(continued,input,ground,twin_t,k%4==3?1.0/60.0:0,1.0/240.0,k%4==0),
              "saved prepared state continues through gas/service/parking slices");
        encode_vehicle_telemetry(t,a);encode_vehicle_telemetry(twin_t,b);
        check(a==b,"saved state retains every prepared phase/cache future during continuation");
    }
    state.gearbox=VehicleGearbox::manual;state.transmission.requested_gear=kVehicleGearReverse;
    check(model.reset(state,VehiclePose())&&!state.forces_prepared&&state.body_rest_state==0&&
          state.body_gravity&&state.published_gear==kVehicleGearFirst&&!state.rigid_body_ready&&
          state.rigid_body.momentum==PlayerRigidVector{}&&state.rigid_body.angular_momentum==PlayerRigidVector{},
          "reset clears prepared phase and pending reverse while restoring initial gravity");
}
void rest_component_refresh() {
    using namespace nfsu;
    const VehicleModel model(stock_240sx_vehicle_spec());
    const VehicleFlatGround ground;VehicleTelemetry telemetry;
    for(float speed:{0.F,.4F}) {
        VehicleState state;VehiclePose pose;pose.speed=speed;
        check(model.reset(state,pose),"rest component refresh reset");
        state.gear=state.published_gear=kVehicleGearNeutral;
        state.gearbox=VehicleGearbox::manual;
        state.published_support=4;state.forces_prepared=true;
        state.transmission.requested_gear=kVehicleGearFirst;
        state.transmission.mode=speed==0?3:0;
        state.transmission.clutch=speed==0?1.F:0.F;
        state.engine.throttle_multiplier=1.F;
        VehicleInput input;input.throttle=.5;
        auto awake=state;
        check(model.step(awake,input,ground,telemetry,0,0,false,false,true,true),
              "explicit awake component refresh completes");
        check(model.step(state,input,ground,telemetry,0,0,false,true,true,true),
              "native rest component refresh completes");
        //47AC00 returns1 for both rest states.477300 then calls46ABD0
        //again with dt0.46DB60 consumes that second component refresh even
        //though585410,46D0B0 and46D810 do not integrate another derivative.
        if(speed==0) {
            check(state.body_rest_state==2&&state.transmission.mode==0&&
                  state.engine.throttle_multiplier==0.F&&
                  awake.engine.throttle_multiplier==1.F,
                  "rest2 refresh consumes pending clutch phase before engine force");
        } else {
            check(state.body_rest_state==1&&state.gear==kVehicleGearFirst&&
                  state.transmission.mode==2&&awake.gear==kVehicleGearNeutral&&
                  awake.transmission.mode==1,
                  "rest1 refresh consumes pending gear phase without another derivative");
        }
        check(state.simulation_seconds==0&&state.step==0&&
              state.engine.angular_speed==awake.engine.angular_speed,
              "rest refresh advances components without advancing time or crank integration");
    }
}
void original_strut_bump_impulse() {
    using namespace nfsu;
    const std::uint32_t rows[][35]={
#include "player_bump_native.inc"
    };
    for(const auto& row:rows) {
        std::array<float,35> c{};std::memcpy(c.data(),row,sizeof(row));
        auto h=stock_240sx_handling();h.mass=c[0];PlayerRigidBodyState body;
        for(unsigned k=0;k<9;++k)body.axes[k/3][k%3]=c[1+k];
        for(unsigned k=0;k<3;++k) {
            body.momentum[k]=c[10+k];body.angular_momentum[k]=c[13+k];
            body.velocity[k]=c[16+k];body.angular_velocity[k]=c[19+k];
        }
        const auto before=body;
        const float scalar=player_strut_bump_impulse(h,body,
            {{c[22],c[23],c[24]}},{{c[25],c[26],c[27]}});
        const std::array<float,7> result{{scalar,body.momentum[0],body.momentum[1],
            body.momentum[2],body.angular_momentum[0],body.angular_momentum[1],body.angular_momentum[2]}};
        check(std::memcmp(result.data(),row+28,sizeof(result))==0,
              "native588AB0 inward hub impulse and584E30 caps match bit for bit");
        check(body.velocity==before.velocity&&body.angular_velocity==before.angular_velocity&&
              body.axes==before.axes,"bump impulses retain caches until the component refresh");
    }
    const VehicleModel model(stock_240sx_vehicle_spec());VehicleState hit,miss;
    VehiclePose pose;pose.ground.z=-.5;pose.speed=3;
    check(model.reset(hit,pose),"bump consumer body reset");
    hit.velocity.z=-3;hit.forces_prepared=true;
    hit.prepared_force={};hit.prepared_torque={};hit.published_support=4;
    hit.gearbox=VehicleGearbox::manual;hit.transmission.mode=0;
    hit.transmission.clutch=0;hit.transmission.requested_gear=kVehicleGearFirst+1;
    miss=hit;VehicleInput input;input.throttle=.5;
    VehicleFlatGround floor;VehicleFlatGround no_contact(-100);
    VehicleTelemetry a,b;
    check(model.step(hit,input,floor,a,0,1.0/240.0,false)&&
          model.step(miss,input,no_contact,b,0,1.0/240.0,false),"bump consumer paired slices complete");
    check(hit.body_rest_state==0&&hit.velocity.z>miss.velocity.z&&
          hit.rigid_body.momentum[2]>miss.rigid_body.momentum[2],
          "awake landing applies bump impulses before refreshing body velocity");
    check(hit.gear==kVehicleGearFirst+1&&hit.transmission.mode==2&&
          miss.gear==kVehicleGearFirst&&miss.transmission.mode==1,
          "bump callback refreshes the gearbox without adding a derivative");
    check(a.component_interval==0.F&&b.component_interval==float(1.0/240.0),
          "477300 leaves the shared interval at zero after the final bump refresh");
}
void recovered_rigid_component() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    // 58593A..585993, captured orientation with a known diagonal inertia.
    auto setup=h;setup.inertia={{1,2,4}};
    PlayerRigidBodyState launch;
    launch.axes={{{{0x1.ec4c6ap-1F,0x1.1953bcp-2F,-0x1.2d2a1cp-19F}},
                  {{-0x1.1953bcp-2F,0x1.ec4c6ap-1F,0x1.4b02aap-13F}},
                  {{0x1.7ddf4ap-15F,-0x1.3cfab2p-13F,1}}}};
    launch.angular_momentum={{0x1.9157bp-9F,0x1.621e44p-8F,0x1.3e1dp-7F}};
    player_rigid_body_refresh(setup,launch);
    check(launch.angular_velocity==PlayerRigidVector{{0x1.dfb996p-9F,0x1.b1e76cp-9F,0x1.3e2284p-9F}},
          "original dispatched inverse inertia maps momentum to angular velocity");
    PlayerRigidBodyState body;
    body.axes={{{{.8F,0,-.6F}},{{0,1,0}},{{.6F,0,.8F}}}};
    body.position={{0,0,.5F}};body.angular_momentum={{1,-2,0}};body.alternate_yaw=true;
    player_rigid_body_refresh(h,body);
    check(body.angular_velocity==PlayerRigidVector{{1.4686863422393799F,-.8903632164001465F,-.9431172013282776F}},
          "native stock pitched world tensor refresh");
    body.force[1]=19.46F;
    player_rigid_body_integrate(h,body,1.0F/120.0F);
    check(body.position==PlayerRigidVector{{0,0,.5F}}&&
          body.momentum==PlayerRigidVector{{0,.16216666996479034F,-.0996333435177803F}},
          "native rigid old velocity pose and next momentum epochs");
    check(body.angular_momentum==PlayerRigidVector{{.9995833039283752F,-1.9991666078567505F,0}}&&
          body.angular_velocity==PlayerRigidVector{{1.4750902652740479F,-.8865600824356079F,-.9417856335639954F}},
          "native zero torque damping and completed matrix refresh change omega");
    check(body.axes[0]==PlayerRigidVector{{.8044518232345581F,.001055983710102737F,-.5940642952919006F}}&&
          body.adaptive_damping==.00083333341171965F,
          "native matrix Euler and adaptive damping state");
    const auto snapshot=body.snapshot_axes;const auto cached_omega=body.angular_velocity;
    player_rigid_body_normalize(body);
    check(body.axes[0]==PlayerRigidVector{{.8044291734695435F,.001055954024195671F,-.5940476059913635F}}&&
          body.snapshot_axes==snapshot&&body.angular_velocity==cached_omega,
          "native outer normalization retains pre-normalization snapshot and omega cache");
    PlayerRigidBodyState equal,above;
    equal.alternate_yaw=true;equal.angular_momentum[2]=4;
    player_rigid_body_refresh(h,equal);equal.yaw_torque_limit=17;equal.torque[2]=17;above=equal;
    above.torque[2]=18;
    player_rigid_body_integrate(h,equal,1.0F/240.0F);
    player_rigid_body_integrate(h,above,1.0F/240.0F);
    check(equal.angular_momentum[2]==4.070000171661377F&&above.angular_momentum[2]==4.0708332061767578F,
          "native yaw cap equality retains damping and beyond cap replaces final derivative");
}
void recovered_rigid_runtime() {
    using namespace nfsu;
    const auto spec=stock_240sx_vehicle_spec();const auto& h=spec.handling;
    const VehicleModel model(spec);VehicleInput wake;wake.throttle=1;
    for(double dt:{1.0/120.0,1.0/240.0}) for(bool alternate:{false,true}) {
        VehicleState state;VehicleTelemetry telemetry;
        check(model.reset(state,{}),"rigid runtime supplied state reset");
        state.rigid_body_ready=true;state.forces_prepared=true;
        state.alternate_yaw_active=alternate;
        auto& body=state.rigid_body;
        body.axes={{{{.8F,0,-.6F}},{{0,1,0}},{{.6F,0,.8F}}}};
        body.position={{0,0,.5F}};body.angular_momentum={{1,-2,0}};
        body.alternate_yaw=alternate;body.yaw_torque_limit=h.yaw_torque_limit;
        player_rigid_body_refresh(h,body);body.force[1]=19.46F;
        state.position={body.position[0],body.position[1],body.position[2]};
        state.velocity={body.velocity[0],body.velocity[1],body.velocity[2]};
        state.angular_velocity={body.angular_velocity[0],body.angular_velocity[1],body.angular_velocity[2]};
        state.rigid_orientation=state.orientation;
        state.prepared_force={body.force[0]*1000.0,body.force[1]*1000.0,body.force[2]*1000.0};
        auto expected=body;player_rigid_body_integrate(h,expected,static_cast<float>(dt));
        player_rigid_body_normalize(expected);
        // Isolate585410/585810 from the separate588AB0 bump callback.
        check(model.step(state,wake,VehicleFlatGround(-100),telemetry,0,dt,false),"rigid runtime slice completes");
        check(state.body_rest_state==0&&state.rigid_body.position==expected.position&&
              state.rigid_body.momentum==expected.momentum&&state.rigid_body.angular_momentum==expected.angular_momentum&&
              state.rigid_body.velocity==expected.velocity&&state.rigid_body.angular_velocity==expected.angular_velocity&&
              state.rigid_body.axes==expected.axes&&state.rigid_body.snapshot_axes==expected.snapshot_axes&&
              state.rigid_body.adaptive_damping==expected.adaptive_damping,
              "runtime bridge keeps recovered momentum matrix refresh and outer normalization epochs");
        check(telemetry.rigid_body.axes==state.rigid_body.axes&&telemetry.rigid_body_ready,
              "runtime telemetry contains completed rigid state");
        std::array<std::uint8_t,kVehicleTelemetryRecordBytes> a{},b{};
        encode_vehicle_telemetry(telemetry,a);auto changed=telemetry;
        changed.rigid_body.angular_momentum[0]+=1;encode_vehicle_telemetry(changed,b);
        check(a!=b,"canonical state distinguishes angular momentum futures");
        changed=telemetry;changed.rigid_body.snapshot_axes[2][0]+=1;encode_vehicle_telemetry(changed,b);
        check(a!=b,"canonical state distinguishes retained matrix snapshots");
        changed=telemetry;changed.rigid_body.adaptive_damping+=1;encode_vehicle_telemetry(changed,b);
        check(a!=b,"canonical state distinguishes adaptive damping futures");
        auto edited=state;edited.velocity={4,2,0};
        auto imported=edited.rigid_body;
        imported.momentum={{4*h.mass,2*h.mass,0}};
        player_rigid_body_refresh(h,imported);
        const PlayerRigidVector old_position{{static_cast<float>(edited.position.x),
            static_cast<float>(edited.position.y),static_cast<float>(edited.position.z)}};
        PlayerRigidVector expected_position=old_position;
        for(int k=0;k<3;++k) expected_position[k]+=static_cast<float>(dt)*imported.velocity[k];
        check(model.step(edited,wake,VehicleFlatGround(),telemetry,0,dt,false)&&
              edited.rigid_body.position==expected_position,
              "explicit public velocity edit imports momentum and refreshes the old velocity cache");
        auto invalid=state;invalid.rigid_body.angular_momentum[0]=std::numeric_limits<float>::quiet_NaN();
        check(!model.step(invalid,wake,VehicleFlatGround(),telemetry,0,dt,false),
              "nonfinite authoritative angular momentum is refused before integration");
        invalid=state;invalid.rigid_body.snapshot_axes[2][1]=std::numeric_limits<float>::infinity();
        check(!model.step(invalid,wake,VehicleFlatGround(),telemetry,0,dt,false),
              "nonfinite retained matrix cache is refused before integration");
    }
}
void original_front_steering_epoch() {
    using namespace nfsu;const auto h=stock_240sx_handling();
    const auto axes=player_front_steering_axes(h,4096);
    check(axes[0][0].x==.9238796234130859F&&axes[0][0].y==.3826834261417389F&&
          axes[1][0].x==.9498887658119202F&&axes[1][0].y==.3125891089439392F,
          "original controls word4096 produces distinct front0/front1 matrices");
    const auto negative=player_front_steering_axes(h,61440);
    check(negative[0][0].x==.9498587250709534F&&negative[0][0].y==-.31258895993232727F&&
          negative[1][0].x==.9238796234130859F&&negative[1][0].y==-.3825950026512146F,
          "original negative word preserves native front exchange and table quantization");
    const VehicleModel model(stock_240sx_vehicle_spec());VehicleState state;VehicleTelemetry t;
    check(model.reset(state,{}),"front steering epoch reset");
    state.position={0,0,.5};state.orientation={1,0,0,0};state.velocity={15,0,0};state.forces_prepared=true;
    VehicleInput input;input.road_steering=true;input.road_angle_word_valid=true;
    input.road_angle_word=4096;input.road_angle=-1;input.throttle=1;
    check(model.step(state,input,VehicleFlatGround{},t,0,1.0/240.0,true),"original-word front steering slice runs");
    const float speed=static_cast<float>(state.velocity.x);
    const double expected0=static_cast<double>(-static_cast<float>(axes[0][0].y)*speed)/
        (static_cast<float>(axes[0][0].x)*speed);
    const double expected1=static_cast<double>(-static_cast<float>(axes[1][0].y)*speed)/
        (static_cast<float>(axes[1][0].x)*speed);
    check(t.wheels[0].slip_lateral==expected0&&t.wheels[1].slip_lateral==expected1&&expected0!=expected1,
          "runtime front velocities consume the distinct original matrices rather than one shared basis");
    check(state.steering_word==4096&&t.steering_word==4096&&state.steering_word_ready,
          "runtime consumes exact original control word rather than the radian compatibility field");
    input.road_angle_word=8192;
    for(int k=0;k<3;++k) {
        check(model.step(state,input,VehicleFlatGround{},t,k==2?1.0/60.0:0,1.0/240.0,false),
              "continuing original steering callback slice runs");
        check(state.steering_word==4096&&t.steering_word==4096,
              "strut callbacks retain the outer-selected matrices until the next selection");
    }
    check(model.step(state,input,VehicleFlatGround{},t,0,1.0/240.0,true)&&state.steering_word==8192,
          "next outer selection consumes the new processed word");
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> a{},b{};
    encode_vehicle_telemetry(t,a);auto changed=t;changed.steering_word=4096;encode_vehicle_telemetry(changed,b);
    check(a!=b,"canonical state distinguishes retained steering matrix futures");
    check(model.reset(state,{})&&!state.steering_word_ready&&state.steering_word==0,
          "reset clears the retained original steering epoch");
}
void original_contact_force_and_tyre_wrap() {
    using namespace nfsu;
    PlayerRigidBodyState body;body.force={{1,-2,-11.956000328063965F}};
    body.torque={{.3F,-.4F,.5F}};
    player_rigid_body_add_contact_force(body,{1500,0,0},{0,.075,0});
    check(body.force==PlayerRigidVector{{1201,-2,-11.956000328063965F}}&&
          body.torque==PlayerRigidVector{{.3F,-.4F,-99.5F}},
          "original force cap and independent moment cap use the uncapped supplied force");
    // Authentic full4783C0/587830 fixture: original word4096, cached V15,
    // front0 pre-limit fields and original completed force from native-r7.
    PlayerWheelWork wheel;wheel.force_long=.8601332306861877F;
    wheel.force_lat=4.417034149169922F;wheel.load=3.0000014305114746F;
    wheel.velocity_long=13.858195304870605F;wheel.velocity_lat=-5.740251541137695F;
    wheel.sliding=true;wheel.contact=true;
    player_wheel_limit(stock_240sx_handling(),0,wheel);
    check(wheel.force_long==1.7051007747650146F&&wheel.force_lat==4.417034149169922F,
          "native tyre angle wrap constants preserve the original quantized lateral drag word");
}
void original_strut_binary32_witness() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();PlayerRigidBodyState body;
    // Actual588580/587070/5889EC supplied first-brake callback. Public
    // quaternion was imported before preparation; live x87 mode is unproved.
    body.position={{0,0,0.4999089539051056F}};
    body.axes={{{{0.999945342540741F,0,-0.01045604795217514F}},
                {{0,1,0}},{{0.01045604795217514F,0,0.999945342540741F}}}};
    check(player_strut_attachment(h,0,body)==
          PlayerRigidVector{{1.1378464698791504F,0.7300000190734863F,0.2879999876022339F}},
          "original strut attachment rounds local transform before body position");
    // Live Golf front-right attachment, checked with 588580's SSE dispatch.
    auto golf=h;
    golf.centre_of_mass={0,0,0};
    golf.wheels[1].longitudinal=0x1.f0d846p-1F;
    golf.wheels[1].lateral=-0x1.7ae148p-1F;
    golf.wheels[1].vertical=-0x1.6b0748p-4F;
    PlayerRigidBodyState golf_body{};
    golf_body.position={{0x1.a5d264p+10F,-0x1.ce5e08p+8F,0x1.ff789cp+5F}};
    golf_body.axes={{{{0x1.eae602p-1F,0x1.22f226p-2F,-0x1.23820cp-10F}},
                     {{-0x1.22f23ap-2F,0x1.eae614p-1F,-0x1.c6f930p-14F}},
                     {{0x1.0f6a22p-10F,0x1.b85b5cp-12F,0x1.ffffecp-1F}}}};
    check(player_strut_attachment(golf,1,golf_body)==
          PlayerRigidVector{{0x1.a61b64p+10F,-0x1.cecd18p+8F,0x1.fec10cp+5F}},
          "Golf strut uses the original dispatched rotation at track coordinates");
    check(player_strut_nominal_force(h.struts[0],-1.5735626220703125e-5F,0,0,
          3.2054226398468018F,0,200)==3.204289674758911F,
          "original initial strut preload/spring/prior partner preserve binary32 order");
    // Actual isolated5889EC witnesses include nonlinear spring, damping,
    // different partner and overflow. Their source inputs are fixture bounds.
    check(player_strut_nominal_force(h.struts[0],.1F,1,.1F,2.989000082015991F,.02F,200)==
          17.77899932861328F,
          "original front spring damping and bump-stop grouping");
    check(player_strut_nominal_force(h.struts[1],.1F,1,.04F,2.989000082015991F,.02F,200)==
          18.319000244140625F,
          "original rear anti-roll and bump terms join together");
    check(player_strut_nominal_force(h.struts[0],-.02F,-1,-.02F,2.989000082015991F,0,0)==0,
          "original nominal force floor applies after all terms");
}

void strut_numeric_domain() {
    using namespace nfsu;
    const auto spec=stock_240sx_vehicle_spec();const VehicleModel model(spec);
    VehicleInput input;input.road_steering=true;input.road_angle_word_valid=true;
    VehicleState state;VehicleTelemetry output;output.step=987;
    check(model.reset(state,{}),"numeric domain reset");
    const auto before=state;const auto marker=output;
    std::array<std::uint8_t,kVehicleTelemetryRecordBytes> old_bytes{},new_bytes{};
    encode_vehicle_telemetry(marker,old_bytes);
    check(!model.step(state,input,VehicleFlatGround{},output,0,1e-50,true),
          "positive double step that narrows to float zero is refused");
    encode_vehicle_telemetry(output,new_bytes);
    check(old_bytes==new_bytes&&state.step==before.step&&
          state.simulation_seconds==before.simulation_seconds&&
          state.forces_prepared==before.forces_prepared,
          "unrepresentable solver time preserves caller state and telemetry");
    auto twin=before;VehicleTelemetry twin_output;
    check(model.step(state,input,VehicleFlatGround{},output,0,1.0/240.0,true)&&
          model.step(twin,input,VehicleFlatGround{},twin_output,0,1.0/240.0,true),
          "valid step after time refusal completes both futures");
    encode_vehicle_telemetry(output,old_bytes);encode_vehicle_telemetry(twin_output,new_bytes);
    check(old_bytes==new_bytes,"time refusal leaves the complete recorded future unchanged");
    const auto normal=output;

    const double smallest=std::numeric_limits<float>::denorm_min();
    check(model.reset(state,{})&&model.step(state,input,VehicleFlatGround{},output,0,smallest,true),
          "smallest positive binary32 solver time remains supported");
    for(const auto& wheel:output.wheels)
        check(wheel.contact&&std::isfinite(wheel.load)&&wheel.load>0,
              "representable tiny flat-ground step retains finite support load");
    check(model.reset(state,{}),"retained compression rate reset");
    state.forces_prepared=true;state.prepared_force={};state.prepared_torque={};
    state.wheels[0].compression=.1F;state.wheels[0].compression_rate=.25F;
    check(model.step(state,input,VehicleFlatGround{},output,0,smallest,true)&&
          state.wheels[0].compression_rate==.25F,
          "original58867F retains the previous rate below its update threshold");
    state.wheels[0].compression_rate=std::numeric_limits<float>::infinity();
    const auto rate_before=state;output=marker;encode_vehicle_telemetry(output,old_bytes);
    check(!model.step(state,input,VehicleFlatGround{},output,0,smallest,true),
          "nonfinite retained compression rate is refused");
    encode_vehicle_telemetry(output,new_bytes);
    check(old_bytes==new_bytes&&state.step==rate_before.step&&
          state.wheels[0].compression==rate_before.wheels[0].compression&&
          state.forces_prepared==rate_before.forces_prepared,
          "invalid retained-rate refusal preserves state and telemetry");

    struct BumpGround final:VehicleGround {
        double distance;
        explicit BumpGround(double value):distance(value){}
        VehicleGroundHit cast(const VehicleVec3&,const VehicleVec3&,double) const override {
            VehicleGroundHit hit;hit.hit=true;hit.distance=distance;return hit;
        }
    };
    const BumpGround bump(spec.approx.probe_lift+spec.handling.wheels[0].radius-.15);
    for(double unit:{1e-40,1e-34,1e-33}) {
        auto tiny_spec=spec;tiny_spec.approx.unit_scale=unit;const VehicleModel tiny(tiny_spec);
        check(tiny.valid()&&tiny.reset(state,{})&&
              tiny.step(state,input,VehicleFlatGround{},output,0,1.0/240.0,true),
              "tiny SI display scale with inactive bump remains accepted");
        for(unsigned k=0;k<4;++k)
            check(output.wheels[k].contact&&std::isfinite(output.wheels[k].load)&&
                  output.wheels[k].load>0&&
                  float(output.wheels[k].load/unit)==float(normal.wheels[k].load/spec.approx.unit_scale),
                  "inactive bump does not erase normalized binary32 wheel load");
    }
    auto tiny_spec=spec;tiny_spec.approx.unit_scale=1e-40;
    tiny_spec.approx.bump_stop_rate=200000; // Explicit non-native stress coefficient.
    const VehicleModel tiny(tiny_spec);
    check(tiny.reset(state,{}),"active unrepresentable bump reset");
    const auto bump_before=state;output=marker;encode_vehicle_telemetry(output,old_bytes);
    check(!tiny.step(state,input,bump,output,0,1.0/240.0,true),
          "active bump coefficient outside binary32 range is refused");
    encode_vehicle_telemetry(output,new_bytes);
    check(old_bytes==new_bytes&&state.step==bump_before.step&&
          state.simulation_seconds==bump_before.simulation_seconds&&
          state.forces_prepared==bump_before.forces_prepared,
          "active bump refusal preserves state and telemetry");
    twin=bump_before;
    check(tiny.step(state,input,VehicleFlatGround{},output,0,1.0/240.0,true)&&
          tiny.step(twin,input,VehicleFlatGround{},twin_output,0,1.0/240.0,true),
          "valid tiny-scale step after bump refusal completes both futures");
    encode_vehicle_telemetry(output,old_bytes);encode_vehicle_telemetry(twin_output,new_bytes);
    check(old_bytes==new_bytes,"bump refusal leaves the complete recorded future unchanged");
    tiny_spec.approx.bump_stop_rate=0;const VehicleModel no_stop(tiny_spec);
    check(no_stop.reset(state,{})&&no_stop.step(state,input,bump,output,0,1.0/240.0,true),
          "tiny scale with explicit zero bump coefficient supports excess compression");
    for(const auto& wheel:output.wheels)
        check(wheel.contact&&std::isfinite(wheel.load)&&wheel.load>0,
              "zero bump coefficient retains ordinary spring and preload support");
}

#include "strut_projection_native.inc"
void original_strut_projection_witness() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:strut_projection_native) {
        float gap=0;
        const auto accepted=player_strut_ground_projection(
            {{real(c[6]),real(c[7]),real(c[8]),real(c[9])}},
            {{real(c[0]),real(c[1]),real(c[2])}},
            {{real(c[3]),real(c[4]),real(c[5])}},real(c[10]),gap);
        check(bits(gap)==c[11]&&accepted==(real(c[11])!=-100.0F),
              "original tilted-road strut projection and alignment refusal");
    }
}

#include "strut_refresh_native.inc"
void original_strut_refresh_witness() {
    using namespace nfsu;
    const auto real=[](std::uint32_t v){float f;std::memcpy(&f,&v,4);return f;};
    const auto bits=[](float f){std::uint32_t v;std::memcpy(&v,&f,4);return v;};
    for(const auto& c:strut_refresh_native) {
        const auto& v=strut_refresh_setup[c[0]];
        const VehicleAxleStrut h{v[0],v[1],v[2],v[3],v[4],v[5],v[6]};
        const auto out=player_strut_compression(h,real(c[1])+real(c[2]),
            real(c[3]),real(c[4]),real(c[5]));
        const float force=out.contact?player_strut_nominal_force(h,out.compression,
            out.rate,real(c[6]),real(c[7]),out.overflow,real(c[8])):0.0F;
        check(bits(out.compression)==c[9]&&bits(out.rate)==c[10]&&
              bits(out.overflow)==c[11]&&bits(force)==c[12]&&out.contact==bool(c[13]),
              "original compression, retained rate, overflow cap, contact and force");
    }
}

void original_ground_normal_consumer() {
    using namespace nfsu;
    struct CapturedPlane final : VehicleGround {
        VehicleGroundHit cast(const VehicleVec3&, const VehicleVec3&, double) const override {
            return {};
        }
        bool strut_heights(const std::array<VehicleVec3,4>&,
                           std::array<VehicleGroundHit,4>& hits) const override {
            for (auto& hit : hits) {
                hit.hit = hit.has_plane = true;
                hit.plane = {0, 0, 0x1.fffffep-1F, 0};
                hit.normal = {0, 0, hit.plane[2]};
            }
            return true;
        }
    };
    const VehicleModel model(stock_240sx_vehicle_spec());
    VehicleState car;
    VehicleTelemetry telemetry;
    check(model.reset(car, {}), "original ground normal reset");
    check(model.step(car, {}, CapturedPlane{}, telemetry, 0, 1.0 / 240.0, true),
          "original ground normal refresh");
    // Wheel+140 in the PC launch capture stores this one-ULP-short normal.
    const PlayerRigidVector normal{0, 0, 0x1.fffffep-1F};
    std::array<VehicleVec3,3> axes;
    for (unsigned j = 0; j < axes.size(); ++j) {
        const auto& axis = car.rigid_body.snapshot_axes[j];
        axes[j] = {axis[0], axis[1], axis[2]};
    }
    const auto front = player_front_steering_axes(model.spec().handling, car.steering_word);
    for (unsigned k = 0; k < 4; ++k) {
        const auto& wheel = telemetry.wheels[k];
        const float nominal = float(wheel.load / model.spec().approx.unit_scale);
        const auto y = k < 2 ? player_world_wheel_axes(axes, front[k])[1] : axes[1];
        const PlayerRigidVector lateral{float(y.x), float(y.y), float(y.z)};
        check(wheel.contact && nominal > 0 && wheel.ground_normal.z == normal[2] &&
              car.wheels[k].prepared_load == player_wheel_contact_load(lateral, normal, nominal),
              "original cached plane reaches the contact load without a second normalization");
    }
}

void original_bump_overflow_consumer() {
    using namespace nfsu;
    struct SuppliedGround final:VehicleGround {
        double distance;
        explicit SuppliedGround(double value):distance(value) {}
        VehicleGroundHit cast(const VehicleVec3&,const VehicleVec3&,double) const override {
            VehicleGroundHit hit;hit.hit=true;hit.distance=distance;hit.normal={0,0,1};return hit;
        }
    };
    auto spec=stock_240sx_vehicle_spec();
    spec.approx.bump_stop_rate=200000; // Exercise overflow cap with a nonzero override.
    const VehicleModel model(spec);
    VehicleState deep,shallower;VehicleTelemetry a,b;
    check(model.reset(deep,{}),"bump cap consumer reset");
    deep.forces_prepared=true;deep.prepared_force={};deep.prepared_torque={};
    shallower=deep;
    VehicleInput input;input.throttle=1;input.road_steering=true;
    input.road_angle_word_valid=true;input.road_angle_word=0;
    check(model.step(deep,input,SuppliedGround(0.0),a,0,1.0/240.0,true)&&
          model.step(shallower,input,SuppliedGround(.2),b,0,1.0/240.0,true),
          "both supplied compressions beyond original overflow cap complete");
    for(unsigned k=0;k<4;++k)
        check(a.wheels[k].contact&&b.wheels[k].contact&&
              a.wheels[k].load==b.wheels[k].load,
              "original capped bump overflow cannot increase strut load past the cap");
    check(deep.prepared_force.x==shallower.prepared_force.x&&
          deep.prepared_force.y==shallower.prepared_force.y&&
          deep.prepared_force.z==shallower.prepared_force.z&&
          deep.prepared_torque.x==shallower.prepared_torque.x&&
          deep.prepared_torque.y==shallower.prepared_torque.y&&
          deep.prepared_torque.z==shallower.prepared_torque.z,
          "original bump cap reaches actual prepared body force and moment");
}

void original_strut_partner_epoch() {
    using namespace nfsu;
    auto spec=stock_240sx_vehicle_spec();
    for(auto& w:spec.handling.wheels) w.vertical=spec.handling.centre_of_mass[2]-.25F;
    const VehicleModel model(spec);VehicleState a;VehicleTelemetry ta,tb;
    check(model.reset(a,{}),"strut partner epoch reset");
    a.position={0,0,.5};a.velocity={};a.orientation={1,0,0,0};
    a.forces_prepared=true;a.prepared_force={};a.prepared_torque={};a.body_rest_state=0;
    a.wheels[0].compression=.04F;a.wheels[1].compression=0;
    auto b=a;b.wheels[1].compression=-.02F;
    auto c=a;auto d=a;d.wheels[0].compression=-.02F;
    VehicleInput input;input.throttle=1;input.road_steering=true;
    input.road_angle_word_valid=true;input.road_angle_word=0;
    check(model.step(a,input,VehicleFlatGround{},ta,0,1.0/240.0,true)&&
          model.step(b,input,VehicleFlatGround{},tb,0,1.0/240.0,true),
          "strut partner epoch twin callbacks complete");
    check(a.wheels[0].compression==b.wheels[0].compression&&
          a.wheels[1].compression==b.wheels[1].compression&&ta.wheels[0].contact&&tb.wheels[0].contact,
          "same query produces matching new compressions despite different prior partner states");
    // Actual5889EC with these completed query/rate/preload operands and
    // distinct prior partners0/-.02 supplies the two binary32 nominal pins.
    check(ta.wheels[0].load==double(3.4085021018981934F)*spec.approx.unit_scale&&
          tb.wheels[0].load==double(4.148501873016357F)*spec.approx.unit_scale,
          "first strut force consumes the previous partner rather than all-new compression");
    check(model.step(c,input,VehicleFlatGround{},ta,0,1.0/240.0,true)&&
          model.step(d,input,VehicleFlatGround{},tb,0,1.0/240.0,true),
          "second strut partner epoch twin callbacks complete");
    check(c.wheels[0].compression==d.wheels[0].compression&&
          c.wheels[1].compression==d.wheels[1].compression&&ta.wheels[1].load==tb.wheels[1].load,
          "second strut consumes its already-updated partner despite different prior first-strut states");
}
void original_wheel_contact_witness() {
    using namespace nfsu;
    // Live PC matrix dispatch 5ECE7A and contact callback 586F10, binary32.
    PlayerRigidBodyState body;body.position={{0,0,.4999089539051056F}};
    body.snapshot_axes={{{{.999945342540741F,0,-.01045604795217514F}},
                         {{0,1,0}},{{.01045604795217514F,0,.999945342540741F}}}};
    const auto h=stock_240sx_handling();
    const PlayerRigidVector local{{h.wheels[0].longitudinal-h.centre_of_mass[0],
        h.wheels[0].lateral-h.centre_of_mass[1],
        (h.wheels[0].vertical-h.centre_of_mass[2])-1.5735626220703125e-5F}};
    const auto hub=player_world_wheel_hub(body,local);
    check(hub==PlayerRigidVector{{1.1378462314605713F,.7300000190734863F,.28798428177833557F}},
          "original wheel hub translation retains snapshot matrix accumulation order");
    check(player_wheel_contact_point(hub,{{0,0,1}},h.wheels[0].radius)==
          PlayerRigidVector{{1.1378462314605713F,.7300000190734863F,-1.570582389831543e-5F}},
          "original wheel contact offsets hub by radius along ground normal");
    check(player_wheel_contact_load({{0,1.0000035762786865F,0}},{{0,0,1}},3.204289674758911F)==
          3.2043814659118652F,
          "original positive load includes unnormalized front steering basis scale");
    check(player_wheel_contact_load({{0,1,0}},{{0,0,1}},2.8125216960906982F)==2.8125216960906982F,
          "original rear unit across axis retains its nominal load");
    check(player_wheel_contact_load({{0,0,1}},{{0,0,1}},3.2F)==.9600000381469727F&&
          player_wheel_contact_load({{0,1,0}},{{0,0,1}},0)==0&&
          player_wheel_contact_load({{0,1,0}},{{0,0,1}},-2)==0,
          "original contact alignment floor and nonpositive nominal branch");
    PlayerRigidVector cached{{37,-11,4}};
    player_wheel_contact_point(cached,hub,{{0,0,1}},h.wheels[0].radius,false);
    check(cached==PlayerRigidVector{{37,-11,4}},
          "original miss retains cached contact point independently of nominal load");
    player_wheel_contact_point(cached,hub,{{0,0,1}},h.wheels[0].radius,true);
    check(cached==PlayerRigidVector{{1.1378462314605713F,.7300000190734863F,-1.570582389831543e-5F}},
          "original contact writes point even when the separate nominal-load branch is zero");
    // Live Peugeot left-front hub on the GO frame. At track coordinates
    // the matrix accumulation order is visible in the published position.
    PlayerRigidBodyState launch;
    launch.snapshot_axes={{{{0x1.ea1126p-1F,0x1.288086p-2F,0}},
                           {{-0x1.288086p-2F,0x1.ea1126p-1F,0}},{{0,0,1}}}};
    launch.position={{0x1.a59386p+10F,-0x1.cb6f76p+8F,0x1.ffd23cp+5F}};
    check(player_world_wheel_hub(launch,{{0x1.f851eap-1F,0x1.70a3d8p-1F,-0x1.3d265ap-3F}})==
          PlayerRigidVector{{0x1.a5c286p+10F,-0x1.ca7606p+8F,0x1.fe9516p+5F}},
          "live strut matrix produces the recorded hub in world coordinates");
    // Independent source row: translated/turned body and tilted surface.
    body.position={{.15F,-.3F,1000.125F}};
    body.snapshot_axes={{{{.8F,.6F,0}},{{-.6F,.8F,0}},{{0,0,1}}}};
    const auto moved=player_world_wheel_hub(body,{{1.14F,.73F,-.2F}});
    check(moved==PlayerRigidVector{{.6239999532699585F,.9680001139640808F,999.9249877929688F}}&&
          player_wheel_contact_point(moved,{{0,.8F,.6F}},.2879999876022339F)==
          PlayerRigidVector{{.6239999532699585F,.7376000881195068F,999.752197265625F}},
          "original tilted contact follows surface normal with rounded world translation");
    struct MissGround final:VehicleGround {
        VehicleGroundHit cast(const VehicleVec3&,const VehicleVec3&,double) const noexcept override {return {};}
    } miss;
    VehicleModel model(stock_240sx_vehicle_spec());VehicleState state;VehicleTelemetry telemetry;
    VehiclePose pose;pose.speed=15;VehicleInput input;
    check(model.reset(state,pose)&&model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true),
          "source contact cache populated by runtime contact callback");
    const auto wheels=state.wheels;
    check(model.step(state,input,miss,telemetry,0,1.0/240.0,true),"runtime miss callback completes");
    for(std::size_t k=0;k<4;++k)
        check(!state.wheels[k].contact&&state.wheels[k].contact_point==wheels[k].contact_point&&
              telemetry.wheels[k].load==0,
              "runtime miss retains source point cache while airborne nominal load remains zero");
}
void original_low_support_witness() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();
    // Actual full4791F0 at977ee48 ordinary drop callback142 and leave398,
    // supplied current W/pre-torque/support0, ownerstate0, explicit007F.
    PlayerRigidBodyState body;
    body.angular_velocity={{0.7440890669822693F,0.24269287288188934F,-0.03143024817109108F}};
    body.torque={{-5.455376594909467e-9F,-3.799868864007294e-6F,-5.082597454020288e-8F}};
    player_low_support_apply(h,body,0,0);
    check(body.torque==PlayerRigidVector{{-4.349423408508301F,-1.4186162948608398F,0.18371915817260742F}},
          "original selector1 drop torque uses its own705E14 table and584E00 addition");
    body.angular_velocity={{0.6981064081192017F,0.0011218998115509748F,1.848282408900559e-5F}};
    body.torque={{-0.041484713554382324F,-4.1653867810964584e-5F,5.897600203752518e-6F}};
    const auto before=body;
    player_low_support_apply(h,body,0,0);
    check(body.torque==PlayerRigidVector{{-3.2151718139648438F,-0.005141963250935078F,-7.81278358772397e-5F}},
          "original selector1 leave torque preserves source binary32 component additions");
    for(const unsigned support:{0U,1U,2U,4U}) for(const unsigned state:{0U,1U,2U,3U}) {
        auto gated=before;const auto contribution=player_low_support_apply(h,gated,support,state);
        if(support>=2||state==1||state==2)
            check(gated.torque==before.torque&&contribution==PlayerRigidVector{},
                  "original selector1 support and ownerstate1/2 gates preserve torque");
        else check(gated.torque==body.torque,"original selector1 state0/3 and support0/1 apply damping");
    }
    for(const float omega:{.3F,.4F}) {
        body.angular_velocity={{omega,0,0}};body.torque={{1,-2,3}};
        const auto contribution=player_low_support_apply(h,body,0,0);
        check(contribution==PlayerRigidVector{}&&body.torque==PlayerRigidVector{{1,-2,3}},
              "original selector1 zero-damping interval differs from selector3");
    }
    body.angular_velocity={{std::nextafter(.4F,1.0F),0,0}};body.torque={};
    check(player_low_support_apply(h,body,0,0)[0]<0,
          "selector1 damping begins at the first float above the source interval");
    struct Miss final:VehicleGround {
        VehicleGroundHit cast(const VehicleVec3&,const VehicleVec3&,double) const noexcept override {return {};}
    } miss;
    const VehicleModel model(stock_240sx_vehicle_spec());
    for(const double dt:{1.0/120.0,1.0/240.0}) {
        VehicleState state;VehicleTelemetry telemetry;
        check(model.reset(state,VehiclePose{}),"low-support runtime reset");
        state.angular_velocity={.3,0,0};state.published_support=0;
        check(model.step(state,VehicleInput{},miss,telemetry,0,dt,true)&&
              state.published_support==0&&telemetry.low_support_torque.x==0&&
              telemetry.low_support_torque.y==0&&telemetry.low_support_torque.z==0,
              "runtime airborne low rotation uses selector1 zero-damping interval");
        auto saved=state;VehicleTelemetry twin;
        std::array<std::uint8_t,kVehicleTelemetryRecordBytes> a{},b{};
        for(unsigned k=0;k<4;++k) {
            check(model.step(state,VehicleInput{},miss,telemetry,k==3?dt*4:0,dt,k==0)&&
                  model.step(saved,VehicleInput{},miss,twin,k==3?dt*4:0,dt,k==0),
                  "airborne saved angular state continues across solver/publication intervals");
            encode_vehicle_telemetry(telemetry,a);encode_vehicle_telemetry(twin,b);
            check(a==b,"low-support corrected angular future resumes identically");
        }
    }
}

void original_aero_and_outer_epoch() {
    using namespace nfsu;
    const auto h=stock_240sx_handling();PlayerRigidBodyState body;
    body.velocity={{20,0,0}};body.force={{0,0,-11.956000328063965F}};
    PlayerAeroCache cache;cache.support_kind=1.0F;
    PlayerInitialAeroConfiguration configuration;
    // Actual original462F90 identity20m/s, support1/throttle0 witness.
    PlayerRigidVector drag{};
    const float downforce=player_aero_apply(h,body,cache,configuration,&drag);
    check(drag[0]==-0.3199999928474426F&&downforce==5.899999618530273F&&
          body.force[2]==-17.856000900268555F&&body.torque[1]==-0.26799988746643066F,
          "original three aero applications include support-dependent drag moment");
    cache.processed_throttle=0.4F;body.force={{0,0,-11.956000328063965F}};body.torque={};
    player_aero_apply(h,body,cache,configuration,&drag);
    check(drag[0]==-0.25599998235702515F&&body.torque[1]==-0.284639835357666F,
          "original processed throttle changes both gain and drag arm");
    cache.support_kind=0;const auto unsupported=player_aero_forces(h,body,cache,configuration);
    check(unsupported.forces[1][2]==-2.3600003719329834F&&
          unsupported.forces[2][2]==-2.4190001487731934F&&unsupported.arms[0][2]==0,
          "zero-support original sum coefficients and asymmetric shares");
    const auto before=body;cache.enabled=false;drag={{7,8,9}};
    check(player_aero_apply(h,body,cache,configuration,&drag)==0&&drag==PlayerRigidVector{{7,8,9}}&&
          body.force==before.force&&body.torque==before.torque,
          "disabled original aero preserves body and optional drag output");
    const auto preload=player_aero_preloads(h,100,true);
    check(preload==std::array<float,4>{{3.2621543407440186F,3.2621543407440186F,
                                     2.8633458614349365F,2.8633458614349365F}},
          "original477100 moving preload witness preserves float order");
    check(player_aero_preloads(h,-20,true)==player_aero_preloads(h,0,true)&&
          player_aero_preloads(h,100,false)==player_aero_preloads(h,0,true),
          "reverse and disabled contexts omit speed preload");

    auto spec=stock_240sx_vehicle_spec();VehicleModel model(spec);VehicleState state;
    VehiclePose pose;pose.speed=20;VehicleTelemetry telemetry;VehicleInput input;input.throttle=.25;
    check(model.reset(state,pose)&&model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true),
          "initial aero writer and force preparation complete");
    const auto held=state.aero_preloads;
    check(state.aero_ready&&state.aero.speed_divisor==1&&state.aero.drag_scale==1&&
          state.aero.processed_throttle==.25F&&state.aero.support_kind==1,
          "named initial1/draft0 adapter seeds support from supplied spawn probes");
    state.owner_speeds.forward=100;state.published_support=1;input.throttle=.75;
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,false)&&
          state.aero.processed_throttle==.25F&&state.aero.support_kind==1&&state.aero_preloads==held,
          "inner slices retain outer cache and published-speed preload");
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true)&&
          state.aero.processed_throttle==.75F&&state.aero.support_kind==.25F&&
          state.aero_preloads==preload,
          "next outer call consumes prior published support and owner speed");
    // 477100 reads the aero flag before the outer collision policy writes it.
    state.collision_state=1;
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true,true)&&
          !state.aero.enabled&&state.aero_preloads==player_aero_preloads(h,100,true,1),
          "first crash update keeps the preceding speed preload");
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true,true)&&
          !state.aero.enabled&&state.aero_preloads==player_aero_preloads(h,100,false,1),
          "later crash updates omit speed preload");
    state.collision_state=0;
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true,true)&&
          state.aero.enabled&&state.aero_preloads==player_aero_preloads(h,100,false),
          "first recovery update enables aero before speed preload returns");
    check(model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,true,true)&&
          state.aero.enabled&&state.aero_preloads==preload,
          "later recovery updates restore speed preload");
    state.aero.speed_divisor=2;
    check(!model.step(state,input,VehicleFlatGround{},telemetry,0,1.0/240.0,false),
          "noninitial scale requiring body/engine/wheel coupling is refused");
    spec.aero.enabled=false;VehicleModel disabled(spec);VehicleState disabled_state;
    check(disabled.reset(disabled_state,pose)&&disabled.step(disabled_state,input,VehicleFlatGround{},telemetry)&&
          !disabled_state.aero.enabled&&disabled_state.aero_preloads==player_aero_preloads(h,20,false),
          "explicit disabled model context omits downforce and moving preload");
}
void original_cutoff_boundaries() {
    auto h=nfsu::stock_240sx_handling();h.max_rpm=8500.F;
    nfsu::PlayerEngineState e;e.angular_speed=884.8812255859375F;
    check(e.angular_speed*nfsu::kPlayerRadSToRpm==8450.F,"cutoff witness is exactly the original boundary");
    nfsu::player_engine_cutoff_update(h,1,e,1.F);
    check(e.cutoff_until==0,"46CC5C equality must not start cutoff");
    e.angular_speed=890.1171875F;
    nfsu::player_engine_cutoff_update(h,1,e,1.F);
    check(e.cutoff_until==1.03999996185302734375F,"above threshold starts original neutral duration");
    e.cutoff_until=1.F;
    nfsu::player_engine_cutoff_update(h,1,e,1.F);
    check(e.cutoff_until==1.F,"46CCA3 equality must not end cutoff");
    nfsu::player_engine_cutoff_update(h,1,e,1.0002501010894775390625F);
    check(e.cutoff_until==0,"time strictly after deadline clears cutoff");
}
} // namespace

// Original4773F0, x87 control007F, ordinary owner mode0 and initial globals.
// Inputs straddle the parking bypass and include the gain saturation branch.
void original_rear_grip() {
    using namespace nfsu;
    const float cases[][7]={
        {0x0.0p+0F,0x0.0p+0F,0x0.0p+0F,0x0.0p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.0000000000000p+0F},
        {0x1.47ae140000000p-7F,0x1.99999a0000000p-4F,0x1.4000000000000p+4F,0x0.0p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.2d3a060000000p+0F},
        {-0x1.47ae140000000p-6F,-0x1.0000000000000p-1F,0x1.4000000000000p+5F,0x0.0p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.5eb8520000000p+0F},
        {0x1.47ae140000000p-6F,0x1.99999a0000000p-3F,0x1.e000000000000p+4F,0x1.8000000000000p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.051eb80000000p+0F},
        {0x1.47ae140000000p-6F,0x1.99999a0000000p-2F,0x1.e000000000000p+4F,0x1.8000000000000p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.5eb8520000000p+0F},
        {0x1.47ae140000000p-7F,0x1.99999a0000000p-4F,0x1.4000000000000p+4F,0x1.0000000000000p-1F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.2d3a060000000p+0F},
        {0x1.47ae140000000p-7F,0x1.99999a0000000p-4F,0x1.4000000000000p+4F,0x1.0001500000000p-1F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.028f5c0000000p+0F},
        {0x1.5cf7520000000p-19F,0x1.9206280000000p-13F,0x1.2947ae0000000p+3F,0x0.0p+0F,0x0.0p+0F,0x1.4000000000000p+1F,0x1.0009e60000000p+0F},
        {0x1.99999a0000000p-4F,0x1.47ae140000000p-6F,0x1.4000000000000p+3F,0x0.0p+0F,0x1.3333340000000p-2F,0x1.3333340000000p+0F,0x1.1c28f60000000p+0F},
    };
    for(const auto& c:cases) {
        VehicleHandling h;h.rear_grip_base=c[4];h.rear_grip_slip=c[5];
        check(player_rear_grip(h,c[0],c[1],c[2],c[3])==c[6],"original rear grip gain and parking gate");
    }
}

void original_race_damping() {
    using namespace nfsu;
    const std::uint32_t cases[][6]={
#include "race_damping_native.inc"
    };
    for(const auto& row:cases) {
        float gas,tilt;std::memcpy(&gas,&row[1],4);std::memcpy(&tilt,&row[3],4);
        PlayerRigidBodyState body;body.linear_damping=row[4]!=0;body.angular_damping=false;
        player_race_body_policy(body,row[0]==4,gas,row[2],tilt);
        check(body.linear_damping==(row[5]!=0),"original active-race outer damping policy");
        check(!body.angular_damping,"race override preserves angular damping policy");
    }
}

int main() {
    original_gear_policies();original_front_drive_torque();runtime_gear_policy_dispatch();
    original_drag_body();runtime_owner_motion();runtime_nitrous_grip();
    original_traction_policy();runtime_traction_policy();
    runtime_shift_grip();
    runtime_base_grip();
    original_launch_feedback();
    original_race_damping();
    original_drag_engine();original_drag_mechanics();original_drag_launch();original_material_surfaces();
    original_rear_grip();
    original_cutoff_boundaries();
    service_brake_routing();
    publication_and_reset();wheel_history_and_player_brake();shift_cycle_and_differential_sync();
    gearbox_contact_transition();
    retained_wheel_slip_epoch();
    owner_speed_domains();steered_constraint_witness();strut_hub_and_world_force_witness();
    outer_slice_and_selection_phase();
    body_derivative_epoch();
    completed_rest_phase();
    rest_component_refresh();
    original_strut_bump_impulse();
    recovered_rigid_component();
    recovered_rigid_runtime();
    original_front_steering_epoch();
    original_contact_force_and_tyre_wrap();
    original_strut_binary32_witness();
    strut_numeric_domain();
    original_strut_projection_witness();
    original_strut_refresh_witness();
    original_ground_normal_consumer();
    original_bump_overflow_consumer();
    original_strut_partner_epoch();
    original_wheel_contact_witness();
    original_aero_and_outer_epoch();
    original_low_support_witness();
    if (failures) {std::cerr<<failures<<" player powertrain test failure(s)\n";return 1;}
    std::cout<<"player powertrain tests passed\n";
}
