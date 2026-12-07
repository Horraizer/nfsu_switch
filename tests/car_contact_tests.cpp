#include "nfsu/car_contact.h"
#include <cstring>
#include <cmath>
#include <iostream>
#include <limits>
#include "drag_contact_native.inc"

namespace {
using namespace nfsu;
struct ApplicationPin {
    const char* name;
    ContactBody before;
    ContactVector impulse,arm,after_linear,after_angular;
};
struct RecordPin {
    const char* name;
    ContactVector before;
    float before_sum;
    ContactVector current,after;
    float after_sum;
};
struct RefreshPin {
    const char* name;
    ContactBody before;
    float raw_mass,speed_limit;
    ContactBody after;
};
struct RecordTickPin {
    const char* name;
    std::uint32_t creation_input,current_input,creation_tick,last_hit_tick;
    ContactVector initial_point,preserved_point;
    float preserved_tangent;
};
struct PairPin {
    const char* name;
    ContactBody a,b;
    ContactGeometry geometry;
    bool admitted;
    ContactVector current;
    float tangent_speed;
    ContactVector accumulated;
    float before_sum;
    ContactBody after_a,after_b;
    float after_sum;
    unsigned seed_before,seed_after;
    bool physical_bounds;
    std::array<std::array<float,2>,2> bounds;
    bool record_gate_before;
    ContactVector witness_a,witness_b;
};
#include "car_contact_pins.inc"
bool same(const ContactVector& a,const ContactVector& b) {
    return std::memcmp(a.data(),b.data(),sizeof(float)*3)==0;
}
bool same_boundary(const ContactBody& a,const ContactBody& b) {
    return same(a.linear_momentum,b.linear_momentum)&&same(a.angular_momentum,b.angular_momentum)
        &&same(a.cached_velocity,b.cached_velocity)&&same(a.cached_angular_velocity,b.cached_angular_velocity)
        &&same(a.position,b.position)&&a.collision_state==b.collision_state&&a.state_timer==b.state_timer;
}
int failures=0;
void check(bool pass,const char* name) {
    if(!pass) { ++failures;std::cerr<<"FAIL: "<<name<<'\n'; }
}
}
#include "car_contact_rotation_pins.inc"
int main() {
    {
        // Physical hit on a turned car, threshold rejection and spread.
        CarDamageLayout layout;
        layout.low={-2,-1};layout.high={2,1};
        layout.sectors[8]=layout.sector(2,0);
        layout.sectors[9]=layout.sector(-2,0);
        ContactBody body;body.identity=1;body.inverse_mass=.5F;body.damage_layout=&layout;
        body.damage_axes={ContactVector{0,1,0},ContactVector{-1,0,0}};
        for(int i=0;i<5;++i)check(apply_car_contact_impulse(body,{0,10,0},{0,2,0}),"light contact");
        check(body.panel_damage.parts==0 && body.panel_damage.values[4]==16,"weak hit veto");
        check(apply_car_contact_impulse(body,{0,40,0},{0,2,0}),"front impact");
        check(car_window_level(body.panel_damage.parts,0)==2 &&
              car_window_level(body.panel_damage.parts,1)==0,"front glass only");
    }
    const auto real=[](unsigned v){float f;std::memcpy(&f,&v,4);return f;};
    {
        // Actual 46BAE0 kind1/kind1 and kind1/kind3 witnesses, mass2 cubes.
        ContactBody first,second;
        first.identity=1;second.identity=2;
        first.car_scaling=second.car_scaling=false;
        first.inverse_mass=second.inverse_mass=.5F;
        first.cached_velocity={8,3,0};second.position={1.9F,0,0};
        first.inverse_inertia=second.inverse_inertia={{{1,0,0},{0,1,0},{0,0,1}}};
        ContactResponse response;const ContactGeometry geometry{{1,0,0},{.95F,0,0}};
        check(calculate_car_contact_response(first,second,geometry,response,1.F,{.07F,.08F},false,{.02F,.04F})&&
            response.closing&&std::abs(response.current_impulse[0]+8.5600004196F)<.000001F&&
            std::abs(response.current_impulse[1]+.6848000288F)<.000001F,
            "two props use both original materials without car friction or mass scaling");
        second.inverse_mass=0;second.inverse_inertia={};second.position={};
        check(calculate_car_contact_response(first,second,geometry,response,1.F,{.1F,.6F},false,{.02F,.04F})&&
            response.closing&&std::abs(response.current_impulse[0]+17.6000003815F)<.000001F&&
            std::abs(response.current_impulse[1]+10.5600004196F)<.000001F,
            "prop road response uses original surface material without upright car modifiers");
    }
    {
        // 46BAE0 with the original car and Smokeable material getters.
        ContactBody car,prop;
        car.identity=1;car.inverse_mass=.5F;car.cached_velocity={8,3,0};
        prop.identity=2;prop.inverse_mass=.5F;prop.car_scaling=false;
        prop.position={2.0005F,.6F,.2F};
        car.inverse_inertia=prop.inverse_inertia={{{1,0,0},{0,1,0},{0,0,1}}};
        const ContactGeometry geometry{{1.F,-.0002384358667768538F,-.0001192179333884269F},
            {1.000249981880188F,.9999999403953552F,.5999999046325684F}};
        struct Row {ContactMaterial prop_material;ContactVector impulse;};
        const Row rows[]{
            {{0,0},{-4.72104263F,-1.41508591F,.00011288485F}},
            {{.2F,.2F},{-5.15022850F,-1.54373026F,.00012314715F}},
            {{.1F,.6F},{-4.72137976F,-2.83129740F,-.00033702300F}},
            {{.5F,.45F},{-6.43801498F,-2.89526105F,-.00015282136F}},
        };
        for(const auto& row:rows) {
            ContactResponse response;
            check(calculate_car_contact_response(car,prop,geometry,response,1.F,row.prop_material)&&
                response.closing,"original Smokeable material response");
            for(unsigned i=0;i<3;++i)
                check(std::abs(response.current_impulse[i]-row.impulse[i])<.00001F,
                    "original Smokeable material impulse");
        }
        prop.inverse_mass=0;prop.inverse_inertia={};
        ContactResponse pinned;
        check(calculate_car_contact_response(car,prop,geometry,pinned,1.F,{.1F,.6F},true)&&pinned.closing&&
            std::abs(pinned.current_impulse[1]+.840627134F)<.00001F,"pinned prop uses upright-car friction");
        car.cached_velocity[0]=40;
        check(calculate_car_contact_response(car,prop,geometry,pinned,1.F,{.1F,.6F},true)&&pinned.closing&&
            std::abs(pinned.current_impulse[0]+42.53471375F)<.00001F&&
            std::abs(pinned.impulse_b[0]-42.13583374F)<.00001F&&
            std::abs(pinned.arm_a[0]-.64896512F)<.00001F,
            "pinned prop applies native high-speed drag and arm scaling only to the car");
        // 46BAE0 with Smokeable +15C=2. Original 597980 supplies this
        // fraction on the first solve and releases the prop for the retry.
        check(calculate_car_contact_response(car,prop,geometry,pinned,.04746666178107262F,{.1F,.6F},true)
            &&pinned.closing&&std::abs(pinned.arm_a[0]-.08064065128564835F)<.00001F,
            "break callback scales the first impulse before shortening its arm");
        prop.inverse_mass=.5F;
        prop.inverse_inertia=car.inverse_inertia;
        ContactResponse repeated;
        check(calculate_car_contact_response(car,prop,geometry,repeated,1.F,{.1F,.6F},false,{},false,&pinned)
            &&repeated.closing&&repeated.arm_a==pinned.arm_a&&repeated.arm_b==pinned.arm_b,
            "breaking prop keeps shortened car arm on second solve");
        const ContactVector original_retry{{-33.255592346191406F,-19.942550659179688F,-.02764757350087166F}};
        for(unsigned i=0;i<3;++i)
            check(std::abs(repeated.current_impulse[i]-original_retry[i])<.00001F,
                "break retry reproduces the second native impulse");
    }
    for(const auto& row:kNativeDragContact) {
        bool totalled=false;
        check(drag_contact_failure({real(row[4]),real(row[5]),real(row[6])},row[0]!=0,row[1],row[2],row[3],totalled)&&
              totalled==(row[7]!=0),"actual original drag failure threshold/mode/selector");
        check(row[8]==(totalled?0x3fc00000U:0U),"original totalled heat publication");
    }
    for(const auto& row:kNativeDragCallback) {
        ContactBody body[2];
        for(unsigned i=0;i<2;++i) {
            auto& b=body[i];const auto* p=row.before[i];unsigned k=0;b.identity=i+1;
            b.inverse_mass=real(p[k++]);b.collision_state=p[k++];b.state_timer=real(p[k++]);
            for(auto* v:{&b.position,&b.cached_velocity,&b.cached_angular_velocity,&b.linear_momentum,&b.angular_momentum})
                for(float& f:*v)f=real(p[k++]);
            for(auto& axis:b.inverse_inertia)for(float& f:axis)f=real(p[k++]);
        }
        ContactGeometry geometry;
        for(unsigned i=0;i<3;++i){geometry.normal[i]=real(row.geometry[i]);geometry.point[i]=real(row.geometry[3+i]);}
        ContactRecord record;ContactResponse response;ContactCallbackContext context{12345};
        context.drag=row.drag!=0;context.has_physical_bounds=true;context.physical_lateral_bounds={{{-1,1},{-1,1}}};
        check(resolve_prepared_car_contact(body[0],body[1],record,true,geometry,5,response,&context)==ContactResolution::applied,"native drag callback applies");
        for(unsigned i=0;i<2;++i) {
            const auto& b=body[i];const auto* e=row.after[i];
            check(same(b.linear_momentum,{real(e[0]),real(e[1]),real(e[2])})&&
                same(b.angular_momentum,{real(e[3]),real(e[4]),real(e[5])})&&
                b.collision_state==e[6]&&b.state_timer==real(e[7]),"whole original drag callback/extra impulses");
        }
        check(context.world_seed==row.seed,"original drag callback RNG order");
    }
    static const float static_pins[][29]={
#include "static_response_native.inc"
    };
    for(const auto& p:static_pins) {
        ContactBody a;a.identity=1;a.inverse_mass=.5F;a.collision_state=unsigned(p[15]);
        a.inverse_inertia={{{{1,0,0}},{{0,1,0}},{{0,0,1}}}};
        ContactGeometry g;g.normal={{1,0,0}};
        for(unsigned k=0;k<3;++k){a.cached_velocity[k]=p[k];a.linear_momentum[k]=p[k]*2;g.point[k]=p[3+k];}
        ContactResponse response;
        check(calculate_track_contact_response(a,g,{{p[6],p[7],p[8]}},{{p[12],p[13],p[14]}},.6F,response),
              "original kind3 static response accepts");
        check(response.closing==(p[16]!=0),"original static separating gate");
        if(response.closing) {
            bool impulse=true;for(unsigned k=0;k<3;++k)impulse=impulse&&
                response.current_impulse[k]==p[17+k]&&response.arm_a[k]==p[20+k];
            check(impulse,"original static friction, side restitution and fast-car lever");
            check(apply_car_contact_impulse(a,response.current_impulse,response.arm_a),"static impulse applies");
        }
        bool momentum=true;for(unsigned k=0;k<3;++k)momentum=momentum&&
            a.linear_momentum[k]==p[23+k]&&a.angular_momentum[k]==p[26+k];
        check(momentum,"original static linear and angular momentum");
    }
    callback_rotation_pins();collision_recovery_pins();
    using namespace nfsu;
    for(const auto& p:kRecordTickPins) {
        ContactRecord record;
        record.state_gate=true;record.accumulated_impulse={9,8,7};record.magnitude_sum=6;
        record.point=p.preserved_point;record.tangent_speed=p.preserved_tangent;
        check(initialize_car_contact_record(record,p.initial_point,p.creation_input),p.name);
        check(record.creation_tick==p.creation_tick && record.last_hit_tick==p.creation_tick
              &&same(record.initial_point,p.initial_point) &&same(record.point,p.preserved_point)
              &&record.tangent_speed==p.preserved_tangent &&!record.state_gate
              &&same(record.accumulated_impulse,{0,0,0}) &&record.magnitude_sum==0,
              "original record constructor fields and preserved hit metadata");
        check(accumulate_contact_hit(record,{1,0,0},{3,2,1},7,p.current_input),p.name);
        check(record.creation_tick==p.creation_tick &&record.last_hit_tick==p.last_hit_tick
              &&same(record.initial_point,p.initial_point) &&same(record.point,{3,2,1})
              &&record.tangent_speed==7,"original full-width hit tick preserves record creation");
    }
    {
        // PC launch capture, actor 101 at tick 30586. The middle component
        // distinguishes the packed 5EBCE3 transform from the scalar fallback.
        ContactBody body;
        body.identity=1;
        body.inverse_mass=1;
        body.angular_momentum={-0x1.692eb4p-8F,0x1.8e5406p-7F,0x1.81cf02p-7F};
        body.inverse_inertia={{
            {0x1.20703cp+1F,0x1.e6c130p-2F,-0x1.a33a78p-14F},
            {0x1.e6c134p-2F,0x1.a6ecd2p-1F,0x1.00c064p-16F},
            {-0x1.a33a7cp-14F,0x1.00c06cp-16F,0x1.4fb72ap-2F}
        }};
        const ContactVector expected={-0x1.b34976p-8F,0x1.e66238p-8F,0x1.fa0aa8p-9F};
        check(refresh_car_contact_velocity(body,1,200) && body.cached_angular_velocity==expected,
              "PC angular velocity after contact refresh");
    }
    for(const auto& p:kRefreshPins) {
        auto body=p.before;
        check(refresh_car_contact_velocity(body,p.raw_mass,p.speed_limit),p.name);
        check(same_boundary(body,p.after),p.name);
        auto repeated=p.before;
        check(refresh_car_contact_velocity(repeated,p.raw_mass,p.speed_limit)
              &&same_boundary(body,repeated),"explicit refresh repeat");
        auto invalid=p.before;const auto before=invalid;
        check(!refresh_car_contact_velocity(invalid,p.raw_mass,-1)
              &&same_boundary(invalid,before),"invalid refresh transactional");
    }
    for(const auto& p:kApplicationPins) {
        auto b=p.before;
        check(apply_car_contact_impulse(b,p.impulse,p.arm),p.name);
        check(same(b.linear_momentum,p.after_linear),p.name);
        check(same(b.angular_momentum,p.after_angular),p.name);
        check(same(b.cached_velocity,p.before.cached_velocity)
              &&same(b.cached_angular_velocity,p.before.cached_angular_velocity),"cache boundary");
        auto repeated=p.before;
        check(apply_car_contact_impulse(repeated,p.impulse,p.arm)&&same_boundary(repeated,b),"application repeat");
    }
    for(const auto& p:kRecordPins) {
        ContactRecord record;
        record.accumulated_impulse=p.before;record.magnitude_sum=p.before_sum;
        check(accumulate_contact_hit(record,p.current,{1,2,3},4,5),p.name);
        check(same(record.accumulated_impulse,p.after)&&record.magnitude_sum==p.after_sum,p.name);
        check(record.last_hit_tick==5&&record.creation_tick==0
              &&record.point==ContactVector{1,2,3}&&record.tangent_speed==4,"record metadata");
    }
    for(const auto& p:kPairPins) {
        ContactGeometry prepared;
        check(prepare_car_contact_geometry(p.witness_a,p.witness_b,p.a.position,p.b.position,prepared)
              &&same(prepared.normal,p.geometry.normal)&&same(prepared.point,p.geometry.point),p.name);
        ContactResponse response;
        if(p.admitted) {
            check(calculate_car_contact_response(p.a,p.b,p.geometry,response),p.name);
            check(same(response.current_impulse,p.current)&&response.tangent_speed==p.tangent_speed,p.name);
        }
        auto a=p.a,b=p.b;
        ContactRecord record;record.accumulated_impulse=p.accumulated;record.magnitude_sum=p.before_sum;
        record.state_gate=p.record_gate_before;
        const auto before_record=record;
        ContactCallbackContext context{p.seed_before};
        context.has_physical_bounds=p.physical_bounds;
        context.physical_lateral_bounds=p.bounds;
        const auto result=resolve_prepared_car_contact(a,b,record,p.admitted,p.geometry,5,response,&context);
        check(result!=ContactResolution::refused&&result!=ContactResolution::needs_state_callback,p.name);
        check(same_boundary(a,p.after_a)&&same_boundary(b,p.after_b),p.name);
        check(record.magnitude_sum==p.after_sum,p.name);
        if(p.seed_after) check(context.world_seed==p.seed_after,"callback random state");
        auto repeat_a=p.a,repeat_b=p.b;auto repeat_record=before_record;
        ContactCallbackContext repeat_context{p.seed_before};ContactResponse repeat_response;
        repeat_context.has_physical_bounds=p.physical_bounds;
        repeat_context.physical_lateral_bounds=p.bounds;
        check(resolve_prepared_car_contact(repeat_a,repeat_b,repeat_record,p.admitted,p.geometry,5,
              repeat_response,&repeat_context)==result&&same_boundary(a,repeat_a)
              &&same_boundary(b,repeat_b)&&context.world_seed==repeat_context.world_seed,"pair deterministic repeat");
        if(std::strcmp(p.name,"hard_hit")==0) {
            a=p.a;b=p.b;record=before_record;
            check(resolve_prepared_car_contact(a,b,record,true,p.geometry,5,response)
                  ==ContactResolution::needs_state_callback,"explicit hard callback gate");
            check(same_boundary(a,p.a)&&same_boundary(b,p.b)&&record.magnitude_sum==before_record.magnitude_sum,
                  "callback gate transactional");
        }
        if(std::strcmp(p.name,"retail_cv_nonopposing")==0) {
            a=p.a;b=p.b;record=before_record;
            ContactCallbackContext missing_bounds{p.seed_before};
            check(resolve_prepared_car_contact(a,b,record,true,p.geometry,5,response,&missing_bounds)
                  ==ContactResolution::needs_state_callback,"original physical bounds required");
            check(same_boundary(a,p.a)&&same_boundary(b,p.b)&&!record.state_gate
                  &&missing_bounds.world_seed==p.seed_before,"missing physical bounds transactional");
        }
    }
    // Original retained record gates survive actor recovery to state0.
    {
        const auto& p=kPairPins[0];auto a=p.a,b=p.b;
        ContactRecord record;record.state_gate=true;ContactResponse response;
        ContactCallbackContext context{12345};
        check(resolve_prepared_car_contact(a,b,record,true,p.geometry,5,response,&context)
              ==ContactResolution::applied,"recovered actor retains pair lever gate");
        a=p.a;b=p.b;
        a.cached_velocity={50,50,0};b.cached_velocity={-50,-50,0};
        const auto before_a=a,before_b=b;record={};
        check(resolve_prepared_car_contact(a,b,record,true,{{1,0,0},{1,0,0}},5,response,&context)
              ==ContactResolution::needs_state_callback,"nonopposing callback gate");
        check(same_boundary(a,before_a)&&same_boundary(b,before_b)&&!record.state_gate,
              "unsupported callback transactional");
    }
    ContactBody a,b;a.identity=1;b.identity=2;a.inverse_mass=.5F;b.inverse_mass=1;
    auto before=a;
    check(!apply_contact_pair(a,a,{1,0,0},{},{-1,0,0},{}),"alias refused");
    check(same_boundary(a,before),"alias transactional");
    b.inverse_mass=0;
    check(!apply_contact_pair(a,b,{1,0,0},{},{-1,0,0},{}),"invalid second refused");
    check(same_boundary(a,before),"invalid pair transactional");
    check(!apply_car_contact_impulse(a,{std::numeric_limits<float>::infinity(),0,0},{}),"nonfinite refused");
    check(same_boundary(a,before),"nonfinite transactional");
    check(!apply_car_contact_impulse(a,{std::numeric_limits<float>::max(),0,0},{}),"unsupported overflow refused");
    check(same_boundary(a,before),"overflow transactional");
    std::cout<<(failures?"FAIL: ":"PASS: ")<<"prepared response, current hit, ordered paired momentum and state boundaries; "
             <<failures<<" failures\n";
    return failures?1:0;
}
