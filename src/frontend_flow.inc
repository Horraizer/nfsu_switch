// Original MU_Pause_PC, MU_PauseConfirm and PC_LoadSave object packages.
namespace {
DialogArt read_dialog(const std::vector<unsigned char>& image,std::size_t at,std::vector<unsigned> resources,
    const std::function<std::string(unsigned,const std::string&)>& label,std::string& error) {
    if(at+16>image.size())throw std::runtime_error("dialog package absent");
    std::vector<unsigned char> fng;std::size_t used=0;
    if(!jdlz_decompress(image.data()+at,dword(image.data()+at+12),1024*1024,fng,used,error))throw std::runtime_error("dialog package decode");
    DialogArt out;out.resources=std::move(resources);
    for(std::size_t pos=0;pos+16<=fng.size();++pos) {
        if(std::memcmp(fng.data()+pos,"FOb\xEA",4))continue;
        const auto n=dword(fng.data()+pos+12),outer=dword(fng.data()+pos+4);
        if(n>fng.size()-pos-16||outer<n+8||outer>fng.size()-pos-8)throw std::runtime_error("dialog object bounds");
        std::vector<unsigned char> bytes(fng.begin()+pos,fng.begin()+pos+16+n);
        const unsigned clipped=n+8;std::memcpy(bytes.data()+4,&clipped,4);
        auto o=decode_ui_object(bytes,0);
        auto& script=out.scripts[o.id];script.assign(fng.begin()+pos+16+n,fng.begin()+pos+8+outer);
        if(o.type==2&&o.language!=0xffffffffU)o.text=label(o.language,o.text);
        out.objects.push_back(std::move(o));pos+=7+outer;
    }
    if(out.objects.empty())throw std::runtime_error("dialog objects absent");
    return out;
}
}
void FrontendArt::decode_startup_splash(const std::filesystem::path& root,
                                       const std::vector<unsigned char>& front,std::string& error) {
    const auto console=impl_->layout.console();
    const auto art=read_dialog(front,impl_->layout.package(0xbb5d8c),{},
        [](unsigned,const std::string& fallback){return fallback;},error);
    auto& p=*impl_;
    for(auto object:art.objects) {
        const auto& script=art.scripts.at(object.id);
        post_state(object,script.data(),script.size(),"Init");
        if(object.name==(console?"mainmenu_logo_graphic":"LS_Splash_PC"))p.splash_picture=std::move(object);
        else if(object.name==(console?"start_click":"mouse_click")) {
            p.splash_prompt=std::move(object);
            if(!console)p.splash_prompt_script=script;
        }
    }
    if(console) {
        // start_click lives inside an authored group on the console page.
        const auto parent=std::find_if(art.objects.begin(),art.objects.end(),
            [&](const auto& o){return o.id==p.splash_prompt.parent && o.type==5;});
        if(parent==art.objects.end())throw std::runtime_error("splash parent absent");
        p.splash_prompt.x+=parent->x;p.splash_prompt.y+=parent->y;
        // start_click has no fade of its own. Its parent animates opacity
        // with Init and holds the final key after the title appears.
        p.splash_prompt_script=art.scripts.at(parent->id);
    }
    if(p.splash_picture.type!=1||p.splash_prompt.type!=2||
       !texture(front,bin_hash(console?"LS_SPLASH":"LS_SPLASH_PC"),p.startup_splash,error))
        throw std::runtime_error("original startup splash artwork absent");
    if(!console)load_enhanced_art(root,bin_hash("LS_SPLASH_PC"),p.startup_splash);
}
unsigned FrontendArt::startup_prompt_alpha(unsigned tick)const {
    const auto& p=*impl_;
    auto prompt=p.splash_prompt;
    constexpr unsigned appear_duration=4800;
    const auto& script=p.splash_prompt_script;
    if(p.layout.console()) {
        Object parent;
        post_state(parent,script.data(),script.size(),"Init",tick);
        return (prompt.color[3]*parent.color[3]+127U)/255U;
    }
    if(tick<appear_duration)
        post_state(prompt,script.data(),script.size(),"appear",tick);
    else
        post_state(prompt,script.data(),script.size(),"pulse",tick==~0U?0U:tick-appear_duration);
    return prompt.color[3];
}

void FrontendArt::draw_startup_splash(ScreenImage image,unsigned tick)const {
    const auto& p=*impl_;
    fill_screen_rect(image,0,0,image.width,image.height,{0,0,0,255});
    const auto& picture=p.splash_picture;
    quad(Canvas{image},p.startup_splash,combine({},picture,false),
        -picture.w/2,-picture.h/2,picture.w,picture.h,picture.uv,picture.color);
    auto prompt=p.splash_prompt;
    prompt.color[3]=startup_prompt_alpha(tick);
    if(prompt.color[3])
        p.text(Canvas{image},prompt,combine({},prompt,true),"Press A or + to continue",prompt.color,0);
}
void FrontendArt::release_startup_splash() {
    impl_->startup_splash={};
    impl_->splash_prompt_script={};
}

bool FrontendArt::load_profile_pages(const std::filesystem::path& root,std::string& error) {
    try {
        std::vector<unsigned char> image,language;std::vector<RaceTableIssue> issues;
        if(!load_race_image(root/"FrontEnd/FrontB.lzc",image,issues)||
           !impl_->layout.matches(image,frontend_banks::fronts))throw std::runtime_error("profile art identity mismatch");
        if(!load_race_image(root/"Languages/English.bin",language,issues))throw std::runtime_error("profile language unreadable");
        decode_profiles(image,language,error);
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
void FrontendArt::decode_profiles(const std::vector<unsigned char>& image,const std::vector<unsigned char>& language,std::string& error) {
    if(!impl_->layout.matches(language,frontend_banks::english))throw std::runtime_error("profile language identity mismatch");
    const auto label=[&](unsigned hash,const std::string& fallback) {
        for(unsigned i=0;i<dword(language.data()+12);++i) {
            const auto at=8+dword(language.data()+16)+8*i;
            if(dword(language.data()+at)==hash){const auto p=8+dword(language.data()+20)+dword(language.data()+at+4);return ascii(language.data()+p,language.size()-p);}
        }return fallback;
    };
    impl_->dialogs[2]=read_dialog(image,impl_->layout.package(0xbdf40c),{impl_->large_hash,0xe2a5c626U,0x1abedeb1U},label,error);
}
void FrontendArt::Impl::draw_dialog(Canvas canvas,unsigned page,const PostRaceValues& values,unsigned selected,unsigned tick,unsigned fade_out)const {
    const auto& art=dialogs.at(page);auto objects=art.objects;
    const unsigned rows=page!=0?4:values.count("OptionName_7")?7:values.count("OptionName_6")?6:4;
    const bool extra_options=rows>4;
    if(extra_options) {
        for(const std::string prefix:{"OptionName_","Button_"}) {
            const auto last=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==prefix+"4";});
            if(last==objects.end())continue;
            const auto prototype=*last;
            for(unsigned row=5;row<=rows;++row) {
                auto option=prototype;
                option.name=prefix+std::to_string(row);
                objects.push_back(std::move(option));
            }
        }
    }
    for(auto& o:objects) {
        const auto& script=art.scripts.at(o.id);
        post_state(o,script.data(),script.size(),"Init",tick);
        if(page==5&&o.name=="TYPE GROUP")post_state(o,script.data(),script.size(),"FadeIn",tick);
        if(fade_out!=~0U)post_state(o,script.data(),script.size(),"FadeOut",fade_out);
        bool button=false,high=false;
        for(unsigned n=1;n<=(page==2?8:page==1||page==3?2:rows);++n) {
            const auto number=std::to_string(n),zero=std::string(n<10?"0":"")+number;
            if(o.name=="Button_"+number||o.name=="OptionName_"+number||o.name=="button"+number||o.name=="Savehilight_"+zero) {button=true;high=selected==n-1;}
        }
        if(button) {post_state(o,script.data(),script.size(),"UnHighlight");post_state(o,script.data(),script.size(),"Unhighlight");
            if(high){post_state(o,script.data(),script.size(),"Highlight");post_state(o,script.data(),script.size(),"HighLight");}}
    }
    const unsigned magazine_count=page>=6?unsigned(std::stoul(values.at("MagazineCount"))):0;
    const unsigned magazine_owned=page>=6?unsigned(std::stoul(values.at("MagazineOwned"))):0;
    const unsigned magazine_first=page>=6?unsigned(std::stoul(values.at("MagazineFirst"))):0;
    const auto trailing_number=[](const std::string& name) {
        unsigned n=0;for(char c:name)if(c>='0'&&c<='9')n=n*10+unsigned(c-'0');return n;
    };
    if(page==7)for(auto& o:objects) {
        const auto slot=trailing_number(o.name);
        if(o.name.rfind("MagThumb",0)==0&&slot>=1&&slot<=8) {
            const auto index=magazine_first+slot-1;
            if(index<27&&(magazine_owned&(1U<<index))) {
                o.resource=unsigned(art.resources.size()-1);o.color={{255,255,255,255}};
            }
        }
        if(o.name.rfind("Cursor",0)==0)o.color[3]=slot==selected-magazine_first+1?255:0;
    }
    if(extra_options) {
        const float scale=3.F/float(rows-1);
        for(const std::string prefix:{"OptionName_","Button_"}) {
            const auto first=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==prefix+"1";});
            const auto last=std::find_if(objects.begin(),objects.end(),[&](const auto& object){return object.name==prefix+"4";});
            if(first==objects.end()||last==objects.end())continue;
            const float top=first->y,bottom=last->y;
            for(auto& object:objects)if(object.name.rfind(prefix,0)==0) {
                if(object.name==prefix+"5")object.y=top+(bottom-top)*4.F/float(rows-1);
                else if(object.name==prefix+"6")object.y=top+(bottom-top)*5.F/float(rows-1);
                else if(object.name==prefix+"7")object.y=bottom;
                else object.y=top+(object.y-top)*scale;
                if(prefix=="Button_")object.h*=scale;
            }
        }
    }
    const auto transform=[&](auto&& self,const Object& o,unsigned depth)->Transform {
        if(depth>32)throw std::runtime_error("dialog parent cycle");
        Transform parent;
        if(o.parent){const auto it=std::find_if(objects.begin(),objects.end(),[&](const auto& v){return v.id==o.parent;});if(it==objects.end())throw std::runtime_error("dialog parent missing");parent=self(self,*it,depth+1);}
        return combine(parent,o,o.type==2||o.type==5);
    };
    std::vector<std::size_t> order(objects.size());for(std::size_t i=0;i<order.size();++i)order[i]=i;
    std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){
        const auto za=transform(transform,objects[a],0).z,zb=transform(transform,objects[b],0).z;
        return za==zb&&page>=4?a>b:za>zb;
    });
    for(auto i:order) {
        const auto& o=objects[i];if(o.type==5||o.name=="quit_tag"||o.name=="back_tag"||o.name=="next_tag"||o.name=="DisplayMenuBar"||o.name=="OptionsIcon"||o.name=="AcceptText"||o.text=="quit tag"||o.text=="Next"||o.text=="Back")continue;
        // MU_Pause reserves these for its controller-disconnect dialog.
        // The authored placeholder is not a label on the active menu.
        if(page==0 && layout.console() &&
           (o.name=="ControllerMessage" || o.name=="ControllerMessageBG"))continue;
        if(page==2) {
            bool hidden=false;for(unsigned n=1;n<=8;++n)if(o.name=="Savehilight_0"+std::to_string(n)&&selected!=n-1)hidden=true;
            if(hidden)continue;
        }
        if(page>=4) {
            const auto hidden=[&](auto&& self,const Object& value,unsigned depth)->bool {
                if(depth>32)throw std::runtime_error("career information hidden parent cycle");
                if(value.name=="help"||value.name=="BottomMenu"||value.name=="HelpIcon"||value.name.rfind("ConduitMdITC_",0)==0)return true;
                if(value.name=="UNRANKED_GROUP"&&values.at("Unranked")=="0")return true;
                if(value.name=="mouse_over_L"&&values.at("LeftEnabled")=="0")return true;
                if(value.name=="mouse_over_R"&&values.at("RightEnabled")=="0")return true;
                if(page==6) {
                    if(value.name=="SelectUniqueBlurb"||value.name=="car_thumb")return true;
                    if(values.at("NoticeVisible")=="0"&&(value.name=="BorderFade"||value.name=="blue_menu_backing"||value.name=="button"))return true;
                }
                if(page==7) {
                    const auto slot=trailing_number(value.name);
                    const auto index=magazine_first+(slot?slot-1:0);
                    if(value.name.rfind("Mag_Icons_Header_",0)==0)return true;
                    if(value.name.rfind("MagThumb",0)==0&&(slot>8||index>=27))return true;
                    if(value.name.rfind("locked_icon_",0)==0&&(index>=27||(magazine_owned&(1U<<index))))return true;
                    if(value.name.rfind("mag_corner_",0)==0&&index>=27)return true;
                    // These planes receive native cached cover photos, not the
                    // small status icon used by the earned thumbnail grid.
                    if(value.name=="MagCover01"||value.name=="MagCover02")return true;
                }
                if(value.parent)for(const auto& parent:objects)if(parent.id==value.parent)return self(self,parent,depth+1);
                return false;
            };
            if(hidden(hidden,o,0))continue;
        }
        const auto inherited=[&](auto&& self,const Object& value,unsigned depth)->std::array<unsigned,4> {
            if(depth>32)throw std::runtime_error("dialog color parent cycle");
            auto color=value.color;
            if(value.parent)for(const auto& parent:objects)if(parent.id==value.parent) {
                const auto p=self(self,parent,depth+1);for(unsigned c=0;c<4;++c)color[c]=(color[c]*p[c]+128)>>8;break;
            }return color;
        };
        auto color=inherited(inherited,o,0);const auto m=transform(transform,o,0);
        if((page==4||page==5)&&!frontend_info_depth_visible(m.z))continue;
        if(page==6&&o.name=="master_thumb") {
            const auto& icon=textures.at(bin_hash("STATUS_MAGAZINES_ICON"));
            for(unsigned row=0;row<magazine_count;++row) {
                const float x=float(int(row)-int(selected))*o.w;
                if(x< -200.F||x>200.F)continue;
                auto pose=m;pose.x+=x;
                const float scale=1.F-std::abs(x)*.0031250000465661287F;
                auto tint=color;tint[3]=unsigned(float(tint[3])*scale*scale*scale);
                const float width=o.w*scale,height=o.h*scale;
                quad(canvas,icon,pose,-width/2,-height/2,width,height,o.uv,tint);
            }
            continue;
        }
        if(o.type==2) {
            const auto it=values.find(o.name);auto value=it==values.end()?o.text:it->second;
            auto label=o;
            if(value.find('^')!=std::string::npos){std::replace(value.begin(),value.end(),'^','\n');label.wrap_width=600;}
            const bool small_text=o.resource<art.resources.size()&&art.resources[o.resource]==small_hash;
            auto pose=m;
            if(page==0&&o.name.rfind("OptionName_",0)==0&&(values.count("Room")||values.count("Settings"))) {
                const float pixels=ui_text_width(value,small_text?small:large)*std::abs(pose.a);
                if(pixels>207.F)pose.a*=207.F/pixels;
            }
            text(canvas,label,pose,value,color,small_text?8:0);
        }else if(o.resource<art.resources.size()) {
            const auto tex=textures.find(art.resources[o.resource]);if(tex!=textures.end())quad(canvas,tex->second,m,-o.w/2,-o.h/2,o.w,o.h,o.uv,color,o.type==9?&o.corner_colors:nullptr);
        }
    }
    Object label;Transform footer;label.justification=0;footer.x=-280;footer.y=218;
    const auto hint=values.find("Controls");if(hint!=values.end())text(canvas,label,footer,hint->second,{{242,233,207,255}},8);
    const auto notice=values.find("Notice");if(notice!=values.end()&&!notice->second.empty()){footer.y=values.count("Settings")?115:190;text(canvas,label,footer,notice->second,{{255,210,120,255}},8);}
}
namespace {
PostRaceValues pause_values(const RacePauseMenu& menu,unsigned& page,unsigned& selected) {
    PostRaceValues values;page=0;selected=menu.selected();
    const char* names[]={"Resume Race","Restart Race","Options","Leave Race"};
    for(unsigned n=0;n<4;++n)values["OptionName_"+std::to_string(n+1)]=names[n];
    values["Controls"]="A: Accept   B / +: Back";
    if(menu.page()==RacePausePage::restart||menu.page()==RacePausePage::leave) {
        page=1;selected=menu.confirmed()?0:1;
        values["message_blurb"]=menu.page()==RacePausePage::restart?
            "Restart Race? ^Restarting causes you to lose any style ^points earned during this race. Continue?":
            menu.practice()?"Quit Race?":menu.tournament()?
            "Quit Tournament? ^Quitting a tournament causes you to lose ^your tournament progress. Continue?":
            "Quitting out of a race counts as a^loss in your stats. Would you^like to continue?";
        values["button1"]="OK";values["button2"]="Cancel";
    }else if(menu.page()==RacePausePage::options) {
        selected=menu.option();const char* options[]={"Music Volume","Effects Volume","HUD",""};
        for(unsigned n=0;n<4;++n)values["OptionName_"+std::to_string(n+1)]=options[n];
        values["OptionName_1"]+="  "+std::to_string(menu.music())+"%";
        values["OptionName_2"]+="  "+std::to_string(menu.effects())+"%";
        values["OptionName_3"]+=menu.hud()?"  ON":"  OFF";
        values["Controls"]="Left / Right: Adjust   B: Back";
    }
    return values;
}
}
void FrontendArt::record_options(unsigned width,unsigned height,const RacePresentationOptions& options,
    unsigned selected,const std::string& notice,FrontendUiFrame& frame)const {
    frame.vertices.clear();frame.additive.clear();frame.background_quads=0;
    const char* transmission=options.manual_transmission?"Transmission   MANUAL":"Transmission   AUTO";
    const char* units=options.metric_speed?"Speed Units   KM/H":"Speed Units   MPH";
    const char* logs=options.diagnostic_logs?"Diagnostic Logs   ON":"Diagnostic Logs   OFF";
    PostRaceValues values{{"Settings","1"},{"Controls","Left / Right: Adjust   X: Controller Test   B: Back"},{"Notice",notice}};
    if(options.portable) {
        values["OptionName_1"]=options.quality_mode?"Mode   QUALITY 30":"Mode   PERFORMANCE 60";
        values["OptionName_2"]=transmission;
        values["OptionName_3"]=units;
        values["OptionName_4"]=logs;
        if(notice.empty()&&selected==0)values["Notice"]="Quality 30 FPS is experimental";
    } else {
        values["OptionName_1"]=options.motion_blur?"Motion Blur   ON":"Motion Blur   OFF";
        values["OptionName_2"]=options.low_car_reflections?"Car Reflections   LOW":"Car Reflections   HIGH";
        values["OptionName_3"]=options.road_reflections?"Road Reflections   ON":"Road Reflections   OFF";
        values["OptionName_4"]=units;
        values["OptionName_5"]=options.race_height==540?"Race Resolution   540p":
                               options.race_height==720?"Race Resolution   720p":
                               options.race_height==1080?"Race Resolution   1080p (Docked)":"Race Resolution   AUTO";
        values["OptionName_6"]=logs;
        values["OptionName_7"]=transmission;
    }
    if(notice.empty()&&!options.portable&&selected==4)
        values["Notice"]=deko_split_scene_height(options.race_height)==540?
            "Split Screen: 540p":"Split Screen: 720p (maximum)";
    if(notice.empty()&&selected==options.transmission_row())
        values["Notice"]=options.manual_transmission?"Right stick up / down to shift":"Drag always uses manual";
    impl_->draw_dialog(Canvas{width,height,impl_->atlas,frame},0,values,selected,600);
}
void FrontendArt::record_multiplayer(unsigned width,unsigned height,const MultiplayerPanel& panel,
                                     FrontendUiFrame& frame)const {
    frame.vertices.clear();frame.additive.clear();frame.background_quads=0;
    Canvas canvas{width,height,impl_->atlas,frame};
    PostRaceValues values{{"Room","1"},{"Controls",panel.controls},{"Notice",panel.notice}};
    const unsigned count=panel.rows.back().empty()?4:6;
    for(unsigned i=0;i<count;++i)values["OptionName_"+std::to_string(i+1)]=panel.rows[i];
    impl_->draw_dialog(canvas,0,values,panel.selected,600);
    Object label;label.justification=0;
    Transform pose;pose.x=-280;pose.y=-199;
    impl_->text(canvas,label,pose,panel.title,{{172,223,255,255}},0);
    pose.y+=31;
    impl_->text(canvas,label,pose,panel.subtitle,{{242,233,207,255}},8);
}
void FrontendArt::record_controller_test(unsigned width,unsigned height,const std::array<std::string,6>& rows,
                                        FrontendUiFrame& frame)const {
    frame.vertices.clear();frame.additive.clear();frame.background_quads=0;
    PostRaceValues values{{"Controls","Controller Test    +: Back"}};
    for(unsigned i=0;i<rows.size();++i)values["OptionName_"+std::to_string(i+1)]=rows[i];
    impl_->draw_dialog(Canvas{width,height,impl_->atlas,frame},0,values,~0U,600);
}
void FrontendArt::draw_pause(ScreenImage image,const RacePauseMenu& menu)const {
    unsigned page=0,selected=0;const auto values=pause_values(menu,page,selected);
    impl_->draw_dialog(Canvas{image},page,values,selected,600);
}
void FrontendArt::record_pause(unsigned width,unsigned height,const RacePauseMenu& menu,FrontendUiFrame& frame,unsigned fade_out)const {
    frame.vertices.clear();frame.additive.clear();frame.background_quads=0;
    unsigned page=0,selected=0;const auto values=pause_values(menu,page,selected);
    const unsigned key=page+8*unsigned(menu.page())+64*menu.revision();
    if(key!=impl_->dialog_key){impl_->dialog_key=key;impl_->dialog_started=impl_->ui_ticks;}
    const unsigned tick=impl_->temporal?unsigned(std::min<std::uint64_t>(impl_->ui_ticks-impl_->dialog_started,0xffffff)):600;
    impl_->draw_dialog(Canvas{width,height,impl_->atlas,frame},page,values,selected,tick,fade_out);
}
namespace {
PostRaceValues profile_values(const std::vector<CareerProfileEntry>& entries,unsigned selected,const std::string& notice) {
    PostRaceValues values;
    const auto first=selected/8*8;
    values["title"]="Select Profile";
    values["Controls"]=entries.empty()?"A / X: Create Profile   B: Back":"A: Load Profile   X: Create Profile   B: Back";
    values["Notice"]=notice;
    for(unsigned n=0;n<8;++n) {
        const auto key=std::string("0")+std::to_string(n+1);
        values["GameID_"+key]=first+n<entries.size()?entries[first+n].name:"";
        values["GameDate_"+key]=first+n<entries.size()?entries[first+n].saved_at:"";
    }
    return values;
}
}
void FrontendArt::draw_profiles(ScreenImage image,const std::vector<CareerProfileEntry>& entries,unsigned selected,const std::string& notice)const {
    impl_->draw_dialog(Canvas{image},2,profile_values(entries,selected,notice),selected%8,600);
}
void FrontendArt::record_profiles(unsigned width,unsigned height,const std::vector<CareerProfileEntry>& entries,unsigned selected,
    const std::string& notice,FrontendUiFrame& frame,const char* controls)const {
    frame.vertices.clear();frame.additive.clear();frame.background_quads=0;
    auto values=profile_values(entries,selected,notice);
    if(controls)values["Controls"]=controls;
    impl_->draw_dialog(Canvas{width,height,impl_->atlas,frame},2,values,selected%8,600);
}
