#include "../switch/quick_garage.h"

namespace {
void verify_garage48(const std::filesystem::path& root,const CareerCatalog& catalog,const std::filesystem::path& base) {
    std::string error;
    const auto check=[&](bool ok,const char* message) {
        if(!ok)throw std::runtime_error(std::string(message)+" "+error);
    };
    CareerProfile p;
    p.page=CareerPage::garage;p.customization_seen=true;p.bank=1000000;
    p.car="GOLF";p.style_high_water=10000000;
    for(const auto& event:catalog.events().records)
        if(event.number<=kCareerLastEvent)p.status[event.number]=kEventStatusWon;
    check(catalog.valid(p,error),"garage48 fixture");
    const auto& tuning=catalog.tuning();
    const auto& db=tuning.parts().records;
    CareerGarage menu;
    bool bought=false;
    const auto enter=[&](CareerProfile& profile){
        check(menu.accept(catalog,profile,bought,error),"garage48 accept");
    };
    const auto open=[&](CareerProfile& profile,const std::string& name){
        const auto& rows=menu.entries();
        const auto row=std::find_if(rows.begin(),rows.end(),[&](const auto& e){return e.name==name;});
        check(row!=rows.end(),"garage48 missing row");
        menu.move(int(row-rows.begin())-int(menu.selected()));enter(profile);
        check(!bought,"opening a row charged the profile");
    };

    // Original 57FFA0..5800A8 maps the five BODY suffixes by part hash.
    const auto ordinary=std::find_if(db.begin(),db.end(),[&](const auto& part){
        return part.slot==31&&part.byte_12==0&&tuning.part_available(part,p.status,p.style_high_water);
    });
    const auto paint=std::find_if(db.begin(),db.end(),[&](const auto& part){
        return part.slot==30&&tuning.find_part(p.car,54,part.part_name_hash)==&part&&
            tuning.part_available(part,p.status,p.style_high_water);
    });
    check(ordinary!=db.end()&&paint!=db.end(),"vinyl witnesses");
    for(unsigned n=1;n<=5;++n) {
        auto ride=p;
        const auto suffix="_BODY_"+std::to_string(n);
        const auto source=bin_hash("GOLF"+suffix),target=bin_hash("MIATA"+suffix);
        check(catalog.buy_part(ride,31,ordinary->part_name_hash,error)&&catalog.buy_part(ride,34,source,error)&&
              catalog.buy_part(ride,54,paint->part_name_hash,error),"buy body and ordinary design");
        if(n==4) {
            // A previous trip to MIATA may already have bought this design.
            auto prior=ride;prior.ride.owned[7][2]=target;
            check(catalog.valid(prior,error),"previous target purchase");
            const auto keys=prior.ride.owned;
            check(catalog.trade(prior,"MIATA",error)&&prior.ride.installed[34]==target&&
                  prior.ride.owned==keys,"already purchased target must not duplicate a key");
        }
        if(n==5) {
            auto& keys=ride.ride.owned[7];
            for(const auto& part:db)if(part.slot==31&&part.byte_12!=17&&part.upgrade_level&&
                !catalog.owns(ride,7,part.part_name_hash)) {
                const auto at=std::find(keys.begin(),keys.end(),0U);
                if(at==keys.end())break;
                *at=part.part_name_hash;
            }
            check(keys.back()&&catalog.valid(ride,error),"full acquired vinyl inventory");
            menu.reset(catalog,ride);open(ride,"Trade In");
            check(!menu.entries().empty(),"full inventory still opens trade browser");
        }
        const auto before=ride;
        int cost=0;CareerProfile preview;
        check(catalog.prepare_trade(ride,"MIATA",preview,cost,error)&&preview.ride.installed[34]==target&&
              preview.ride.installed[31]==ordinary->part_name_hash&&preview.ride.installed[54]==paint->part_name_hash&&
              ride.ride.installed==before.ride.installed&&ride.ride.owned==before.ride.owned,"body trade preview");
        auto expected=before.ride.owned;
        std::replace(expected[7].begin(),expected[7].end(),source,target);
        check(catalog.trade(ride,"MIATA",error)&&ride.ride.installed==preview.ride.installed&&
              ride.ride.owned==expected&&std::int64_t(ride.bank)==std::int64_t(before.bank)-cost,"body trade commit");
        if(n==5) {
            auto path=base;path+="-body48";
            CareerProfile loaded;
            check(save_career(path,catalog,ride,error)&&load_career(path,catalog,loaded,error)&&
                  loaded.ride.installed==ride.ride.installed&&loaded.ride.owned==expected,"body trade reload");
            ride=std::move(loaded);
            for(const auto* ext:{".0",".1"}){auto file=path;file+=ext;std::filesystem::remove(file);}
        }
        auto removed=ride;
        menu.reset(catalog,removed);open(removed,"Visual");open(removed,"Vinyl");enter(removed);
        check(menu.dialog()==GarageDialog::vinyl_layer,"occupied BODY layer");
        menu.move(1);enter(removed);
        check(bought&&!removed.ride.installed[34]&&catalog.owns(removed,7,target),"remove preserves paid BODY");
        if(n==5) {
            auto path=base;path+="-removed48";
            CareerProfile loaded;
            check(save_career(path,catalog,removed,error)&&load_career(path,catalog,loaded,error)&&
                  loaded.ride.owned==expected&&!loaded.ride.installed[34],"removed BODY reload with full inventory");
            removed=std::move(loaded);
            for(const auto* ext:{".0",".1"}){auto file=path;file+=ext;std::filesystem::remove(file);}
        }
        check(catalog.prepare_trade(removed,"GOLF",preview,cost,error)&&preview.ride.owned==before.ride.owned&&
              !preview.ride.installed[34]&&removed.ride.owned==expected,"return preview maps removed BODY without installing");
        check(catalog.trade(removed,"GOLF",error)&&removed.ride.owned==before.ride.owned&&
              !removed.ride.installed[34],"return keeps removed BODY purchase");
        const auto bank=removed.bank;
        check(catalog.buy_part(removed,34,source,error)&&removed.ride.installed[34]==source&&
              removed.bank==bank&&removed.ride.owned==before.ride.owned,"reinstall removed BODY without paying twice");
        check(catalog.trade(ride,"GOLF",error)&&ride.ride.installed==before.ride.installed&&
              ride.ride.owned==before.ride.owned,"return trade keeps design and unrelated inventory");
    }

    const auto cancel=[&](CareerProfile& ride) {
        const auto before=ride;
        const auto index=menu.selected(),slot=menu.slot(),family=menu.color_family();
        enter(ride);check(menu.confirming()&&!bought,"open install prompt");
        if(menu.page()==GaragePage::colors) {
            menu.move_color(0,1);menu.change_finish(1,catalog,ride);menu.move_color(1,0);
        }else menu.move(1);
        check(menu.confirming()&&menu.dialog_selected()==1&&menu.selected()==index&&
              menu.slot()==slot&&menu.color_family()==family,"modal owns controller input");
        enter(ride);
        check(!menu.confirming()&&!menu.dialog_selected()&&!bought&&menu.selected()==index&&
              ride.bank==before.bank&&ride.pending_unique==before.pending_unique&&ride.page==before.page&&
              ride.ride.installed==before.ride.installed&&ride.ride.owned==before.ride.owned&&
              ride.ride.unique==before.ride.unique,"selecting Cancel must not buy");
        enter(ride);check(menu.confirming()&&!menu.back(catalog,ride)&&!menu.confirming(),"B cancels again");
    };
    auto body=p;
    menu.reset(catalog,body);open(body,"Visual");open(body,"Body");open(body,"Front Bumper");
    menu.move(1);cancel(body);enter(body);enter(body);
    check(bought&&body.bank<p.bank&&body.ride.installed[1],"purchase after cancel");
    menu.reset(catalog,body);open(body,"Visual");open(body,"Paint");open(body,"Base");
    cancel(body);
    const auto layered=std::find_if(db.begin(),db.end(),[&](const auto& part){
        if(part.slot!=31||part.byte_12!=0||!tuning.part_available(part,p.status,p.style_high_water))return false;
        for(int i=0;i<part.attribute_count;++i) {
            const auto& attr=tuning.parts().attributes.at(part.attribute_index+unsigned(i));
            if(attr.key==bin_hash("NUMREMAPCOLOURS"))return attr.value>=2;
        }
        return false;
    });
    check(layered!=db.end()&&catalog.buy_part(body,34,layered->part_name_hash,error),"multi-channel design");
    menu.reset(catalog,body);open(body,"Visual");open(body,"Vinyl");
    check(menu.edit_vinyl_colors(catalog,body,error),"edit vinyl channels");
    for(unsigned i=1;i<menu.color_channels();++i)enter(body);
    const auto draft=menu.preview(body).ride.installed;
    cancel(body);
    check(menu.color_channel()+1==menu.color_channels()&&menu.preview(body).ride.installed==draft,
          "last-channel Cancel keeps the draft");
    auto reward=p;reward.page=CareerPage::unique_reward;reward.pending_unique=47;reward.selected_event=47;
    menu.reset_unique(catalog,reward);enter(reward);cancel(reward);
    enter(reward);enter(reward);
    check(bought&&!reward.pending_unique&&reward.ride.installed[17],"reward still claimable");

    auto quick=catalog;
    check(quick.enable_free_drive(root,error),"Quick Race catalog");
    QuickGarage garage;
    CareerProfile last,edit,resumed;
    check(quick.free_profile("SKYLINE",edit,error),"default lobby car");
    edit.ride.turbo_brand=1;
    garage.store(edit,true,nullptr);
    check(garage.resume(quick,0,resumed,error)&&resumed.car=="SKYLINE"&&resumed.ride.turbo_brand==1,
          "default selection uses the LAN ride");
    check(garage.select(quick,"CIVIC",0,last,error),"select original car");
    last.ride.performance.fill(2);last.ride.unique[2]=true;
    garage.store(last,false,nullptr);
    edit=last;edit.page=CareerPage::garage;edit.ride.performance.fill(1);edit.ride.unique.fill(false);
    edit.ride.turbo_brand=4;
    check(quick.buy_part(edit,34,ordinary->part_name_hash,error),"edit LAN appearance");
    garage.store(edit,true,nullptr);
    check(garage.resume(quick,0,resumed,error)&&resumed.car==last.car&&resumed.page==CareerPage::menu&&
          resumed.ride.installed==edit.ride.installed&&resumed.ride.performance==last.ride.performance&&
          resumed.ride.unique==last.ride.unique&&resumed.ride.turbo_brand==4,"LAN -> Quick return");
    std::vector<unsigned char> globals;std::vector<RaceTableIssue> issues;CareerRideSetup setup;
    check(load_race_image(root/"Global/GLOBALB.BUN",globals,issues)&&resolve_career_ride(globals,quick,resumed,setup,error)&&
          setup.request.installed_parts.records[34]==ordinary->index&&setup.turbo_brand==4&&
          setup.performance.engine_a==2&&setup.performance.torque_item_a,"LAN edit reaches Quick Race assembly");
    resumed.page=CareerPage::garage;garage.store(resumed,false,nullptr);
    CareerRide local;
    garage.store(last,true,&local);
    check(garage.select(quick,last.car,0,resumed,error)&&resumed.ride.installed==edit.ride.installed&&
          garage.rides.at(last.car).turbo_brand==4&&local.installed==last.ride.installed,
          "Customize and split edit preserve shared ride");
    const auto& bonuses=quick.bonus_cars();
    const auto prize=std::find_if(bonuses.begin(),bonuses.end(),[](const auto& b){return b.points>0;});
    check(prize!=bonuses.end()&&garage.select(quick,prize->preset,prize->points,resumed,error),"earned bonus");
    garage.store(resumed,false,nullptr);
    check(garage.resume(quick,prize->points,resumed,error)&&resumed.bonus_preset==prize->preset&&
          garage.resume(quick,0,resumed,error)&&resumed.car==prize->car&&resumed.bonus_preset.empty(),
          "bonus eligibility rechecked on profile switch");

    // A synthetic carrier setup keeps these checks active without installing
    // the optional visual pack. The expected values come from a race spec
    // with the BMW handling encoded into a tuned retail Supra record.
    auto donor=p;donor.car=kM3Carrier;donor.ride.performance.fill(3);
    auto m3=donor;m3.bonus_preset=kM3Preset;
    auto loan=donor;loan.carried_unlocks=loan.status;loan.ng_m3=true;
    std::array<float,3> normal{},bonus{},trade{};
    check(catalog.performance_ratings(donor,normal)&&catalog.performance_ratings(m3,bonus)&&
          catalog.performance_ratings(loan,trade)&&bonus==trade&&bonus!=normal,"BMW ratings match across menus");
    const std::array<float,3> expected_bmw{{.9376991391F,1.F,.7150268555F}};
    const std::array<float,3> expected_supra{{.8163228631F,1.F,.7614110708F}};
    for(unsigned i=0;i<3;++i)
        check(std::abs(bonus[i]-expected_bmw[i])<.00001F&&std::abs(normal[i]-expected_supra[i])<.00001F,
              "BMW uses race handling without changing donor");
    std::cout<<"PASS garage48 Quick Race resume, BODY trade, modal cancel and BMW ratings\n";
}
}
