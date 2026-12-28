#pragma once

#include "nfsu/vehicle_track.h"
#include <algorithm>

namespace nfsu {
// Local Quick Race bonus. Full bmwm3gtre46, not the weaker prologue
// m3gtre46careerstart that uses the same geometry and vinyl.
inline constexpr float kM3Front=1.35F,kM3Rear=kM3Front-2.73F;
inline constexpr float kM3Radius=19.F*.0254F*.5F+.255F*.4F; // 255/40 R19
inline constexpr float kM3TrackHalf[2]={.804F,.8015F};
inline constexpr float kM3Length=4.564F,kM3Width=1.854F,kM3Center=-.04F;

// Adapt the full MW pvehicle to UG's force solver. The tyre curves,
// contact solver, nitrous and the shift state machine stay native to UG.
// There is no second engine upgrade or hidden acceleration multiplier.
inline bool apply_m3_handling(VehicleSpec& spec,std::string& error) {
    auto& h=spec.handling;
    h.mass=1.3F;
    h.length=kM3Length;h.width=kM3Width;h.height=1.40F;
    const float l=h.length*h.length,w=h.width*h.width,z=h.height*h.height;
    h.inertia={{(z+w)*h.mass/12,(z+l)*h.mass/12,(w+l)*h.mass/12}};
    h.centre_of_mass[0]=kM3Rear+.54F*(kM3Front-kM3Rear);
    // MW 6AA0C0..6AA1D4 converts lbf/in to N/m (and the same factor
    // for damping) and inches to metres. UG stores kN and signed strut
    // travel about a preloaded rest pose. Split the 8 inch stroke at rest.
    constexpr float rate=175.1268F/1000.F,inch=.0254F;
    constexpr float stroke=8.F*inch,ride=6.F*inch;
    constexpr float bump=stroke*.5F,droop=bump-stroke;
    h.struts[0]={7.5F,650*rate,60*rate,75*rate,200*rate,bump,droop,bump};
    h.struts[1]={7.5F,600*rate,50*rate,77*rate,200*rate,bump,droop,bump};
    // MW 6906F1 and 690800..690834: separate slip limits and lateral
    // GRIP_SCALE. Applying that scale to static grip too would double it.
    h.tyres[0]={12.F,1.F,1.175F,2.2F,2.F};
    h.tyres[1]={12.F,1.F,1.225F,2.3F,2.F};
    for(unsigned i=0;i<4;++i) {
        auto& wheel=h.wheels[i];
        wheel.longitudinal=i<2?kM3Front:kM3Rear;
        wheel.lateral=(i==0||i==3?1.F:-1.F)*kM3TrackHalf[i/2];
        wheel.radius=kM3Radius;
        wheel.vertical=kM3Radius-ride;
    }
    // 68E3BA..68E3D9: lb ft per axle. The UG service path applies
    // 2*(1-bias),2*bias to a common value before the same 4x and 10x.
    constexpr float lbft=.0013558F,front=475.F*lbft,rear=600.F*lbft;
    h.service_brake=(front+rear)*.5F;
    h.brake_balance=rear/(front+rear);
    h.parking_brake=925.F*lbft;
    // 68D91E and 66BAE0: drag is quadratic, downforce is linear in speed.
    // 68DB6C interpolates from rear to front at AERO_CG percent.
    h.drag=.32F/1000.F;
    constexpr float aero=.3F*2000.F/1000.F,front_share=.4775F;
    h.downforce_front=aero*front_share;
    h.downforce_rear=aero*(1.F-front_share);
    h.aero_preload=0;
    // UG opens at 3*rate and closes at 1.5*rate. The two ramps together
    // take 1/rate seconds at normal shift quality.
    h.clutch_rate=1.F/.25F;
    h.rear_drive_fraction=1;
    h.final_drive_front=h.final_drive_rear=3.4F;
    h.gear_ratios={{-3.2F,0,4.10F,2.53F,1.67F,1.23F,1.F,.83F}};
    h.forward_gears=6;
    h.idle_rpm=800;h.redline_rpm=8500;h.max_rpm=9500;
    // MW 672FE0 clamps the query at redline before interpolating on
    // [idle,max]. 691D4F multiplies lb-ft by 1.3558, UG stores kN m.
    constexpr float torque[]={170,251,340,428,467,452,411,375,350};
    for(unsigned i=0;i<9;++i)h.torque[i]=torque[i]*lbft;
    const float fraction=8.F*(h.redline_rpm-h.idle_rpm)/(h.max_rpm-h.idle_rpm)-7.F;
    h.torque[8]=h.torque[7]+fraction*(h.torque[8]-h.torque[7]);
    // Keep the UG induction signal for the dial and spool/release audio.
    // The V8 torque table above already replaces the entire tuned donor curve.
    const VehicleModel check(spec);
    if(!check.valid()){error=check.error();return false;}
    return true;
}

// Retain the contact graph while fitting its plan view to the imported
// body. Use this same profile for grid, contact and light silhouettes.
inline void fit_m3_hull(VehicleHull& hull) {
    for(unsigned axis=0;axis<2;++axis) {
        const auto ends=std::minmax_element(hull.points.begin(),hull.points.end(),
            [axis](const auto& a,const auto& b){return a[axis]<b[axis];});
        if(ends.first==hull.points.end())return;
        const float lo=(*ends.first)[axis],hi=(*ends.second)[axis];
        if(hi<=lo)continue;
        for(auto& p:hull.points)p[axis]=(axis?0:kM3Center)+
            ((p[axis]-lo)/(hi-lo)-.5F)*(axis?kM3Width:kM3Length);
    }
}
}
