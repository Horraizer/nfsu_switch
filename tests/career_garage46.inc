namespace {
void verify_garage46(const nfsu::CareerCatalog& catalog,const std::filesystem::path& base) {
    using namespace nfsu;
    std::string error;
    const auto require=[&](bool ok,const char* what) {
        if(!ok)throw std::runtime_error(std::string(what)+" "+error);
    };
    CareerProfile p;
    p.page=CareerPage::garage;p.car="GOLF";p.customization_seen=true;p.bank=1000000;
    for(const auto& event:catalog.events().records)
        if(event.number<=kCareerLastEvent)p.status[event.number]=kEventStatusWon;
    require(catalog.valid(p,error),"garage fixture");
    const auto& db=catalog.tuning();
    std::vector<std::uint32_t> gloss;
    for(const auto& part:db.parts().records)
        if(part.slot==30&&part.hash_0c==0x02DAAB07U&&part.upgrade_level&&
           db.find_part(p.car,30,part.part_name_hash)==&part&&db.part_available(part,p.status,0))
            gloss.push_back(part.part_name_hash);
    const auto capacity=p.ride.owned[0].size();
    require(gloss.size()>capacity,"gloss exceeds paint inventory");
    const auto round_trip=[&](CareerProfile& ride,const char* suffix) {
        auto path=base;path+=suffix;
        require(save_career(path,catalog,ride,error),"garage save");
        CareerProfile read;
        require(load_career(path,catalog,read,error)&&read.ride.owned==ride.ride.owned&&
                read.ride.installed==ride.ride.installed&&read.car==ride.car&&read.bank==ride.bank,"garage load");
        ride=std::move(read);
        for(const auto* ext:{".0",".1"}){auto file=path;file+=ext;std::filesystem::remove(file);}
    };
    auto old=p;
    std::copy_n(gloss.begin(),capacity,old.ride.owned[0].begin());
    require(catalog.buy_part(old,30,gloss[capacity],error),"legacy repaint");
    round_trip(old,"-full-paint");
    const auto full=old.ride.owned[0];
    require(catalog.trade(old,"MIATA",error)&&old.ride.owned[0]==full&&
            old.ride.installed[30]==gloss[capacity],"legacy full inventory trade");
    round_trip(old,"-traded-paint");
    auto ride=p;
    for(auto key:gloss) {
        const auto bank=ride.bank;
        const auto* paint=db.find_part(ride.car,30,key);
        require(paint&&catalog.buy_part(ride,30,key,error),"free repaint");
        require(ride.bank==bank-(key==gloss.front()?db.part_price(*paint):0),"paint entitlement debit");
        const auto car=ride.car=="GOLF"?"MIATA":"GOLF";
        const auto paid=ride.ride.owned[0];
        const auto before=ride.bank;
        int cost=0;CareerProfile preview;
        require(catalog.prepare_trade(ride,car,preview,cost,error)&&preview.ride.owned[0]==paid&&
                paid[0]==gloss.front()&&!paid[1]&&preview.ride.installed[30]==key,"trade preview paint entitlement");
        require(catalog.trade(ride,car,error)&&ride.ride.owned[0]==paid&&ride.ride.installed[30]==key&&
                std::int64_t(ride.bank)==std::int64_t(before)-cost,"trade keeps color and signed cost");
    }
    round_trip(ride,"-repaint-trade");
    CareerGarage menu;
    const auto open=[&](CareerProfile& profile,const std::string& name) {
        auto row=std::find_if(menu.entries().begin(),menu.entries().end(),[&](const GarageEntry& e){return e.name==name;});
        require(row!=menu.entries().end(),"garage navigation");
        menu.move(int(row-menu.entries().begin())-int(menu.selected()));
        bool bought=false;
        require(menu.accept(catalog,profile,bought,error)&&!bought,"garage browse only");
    };
    for(const auto& car:catalog.cars()) {
        auto body=p;body.car=car.name;
        const bool hatch=body.car=="GOLF"||body.car=="FOCUS"||body.car=="PEUGOT";
        menu.reset(catalog,body);open(body,"Visual");open(body,"Body");open(body,"Spoiler");
        unsigned shown=0;
        for(const auto& e:menu.entries())if(e.part) {
            const auto* part=db.find_part(body.car,11,e.part);
            require(part&&(!hatch||part->hash_0c!=bin_hash("NOHATCHBACK")),"missing hatch spoiler listed");
            ++shown;
        }
        require(shown==(hatch?8U:17U),"spoiler range");
    }
    menu.reset(catalog,p);open(p,"Trade In");
    require(menu.entries().size()>1,"trade bank rows");
    const std::vector<unsigned> indices(menu.entries().size(),7);
    GaragePresentation frame;
    const auto signature=menu.preview_signature(p);
    frame.presented(menu,false,false);
    require(!frame.can_accept(menu,p,signature,false),"pending bank must not accept A");
    frame.presented(menu,true,true);
    require(!frame.can_accept(menu,p,signature,false),"moving car has not been shown");
    frame.presented(menu,true,false);
    require(!frame.can_accept(menu,p,"stale",false)&&!frame.can_accept(menu,p,signature,true),"stale or transitioning trade");
    menu.move(1);
    require(!frame.can_accept(menu,p,menu.preview_signature(p),false),"different row in a resident bank");
    menu.move(-1);
    bool bought=false;
    require(frame.can_accept(menu,p,signature,false)&&menu.display_variant(indices)==7,"ready trade candidate");
    require(menu.accept(catalog,p,bought,error)&&!bought&&menu.display_variant(indices)==0&&
            !frame.can_accept(menu,p,signature,false),"review starts with owned car");
    frame.presented(menu,true,false);
    require(frame.can_accept(menu,p,signature,false)&&menu.accept(catalog,p,bought,error)&&!bought&&
            menu.display_variant(indices)==7,"review proceeds to target car");
    auto pending=p;
    menu.reset(catalog,pending);open(pending,"Visual");open(pending,"Body");open(pending,"Spoiler");
    menu.move(1);
    const auto parts=menu.preview_signature(pending);
    frame.presented(menu,false,false);
    require(!frame.can_accept(menu,pending,parts,false)&&pending.bank==p.bank,"pending part cannot charge");
    frame.presented(menu,true,false);
    require(frame.can_accept(menu,pending,parts,false)&&menu.accept(catalog,pending,bought,error)&&!bought&&
            menu.confirming(),"visible part opens confirmation");
    frame.presented(menu,false,false);
    require(!frame.can_accept(menu,pending,parts,false),"pending confirmation cannot buy");
    frame.presented(menu,true,false);
    require(frame.can_accept(menu,pending,parts,false)&&menu.accept(catalog,pending,bought,error)&&bought&&
            pending.bank<p.bank,"once visible part charges once");
    auto hidden=p;
    require(!catalog.buy_part(hidden,11,1438749821U,error)&&hidden.bank==p.bank&&
            hidden.ride.owned==p.ride.owned&&!hidden.ride.installed[11],"GOLF GRIFTER direct purchase refused");
    error.clear();
    auto rim=p;rim.car="MIATA";
    require(catalog.buy_part(rim,17,2882019376U,error)&&catalog.trade(rim,"GOLF",error),"trade BBS family");
    round_trip(rim,"-rim-trade");
    const auto* fitted=db.find_part(rim.car,17,rim.ride.installed[17]);
    require(fitted&&db.wheel_fits(rim.car,*fitted,false)&&db.ownership_key(*fitted)==0x6BFBCFA7U,"target tyre size");
    auto legacy=rim;legacy.ride.installed[17]=2882019376U;
    round_trip(legacy,"-old-rim");
    menu.reset(catalog,legacy);open(legacy,"Visual");open(legacy,"Rims");open(legacy,"BBS");
    const auto installed=std::find_if(menu.entries().begin(),menu.entries().end(),[](const GarageEntry& e){return e.installed;});
    require(installed!=menu.entries().end()&&installed->part==2882019376U,"legacy installed wheel visible");
    open(legacy,installed->name);
    require(std::any_of(menu.entries().begin(),menu.entries().end(),[](const GarageEntry& e){
        return e.installed&&e.part==2882019376U;
    }),"legacy installed size visible");
}
}
