#include "nfsu/career_garage.h"
#include "nfsu/frontend.h"
#include "nfsu/frontend_scene.h"
#include "nfsu/intro_grid.h"
#include "nfsu/posix_file_system.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/track_render.h"
#include "nfsu/texture.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
using namespace nfsu;
using Pixels=std::vector<unsigned char>;
void require(bool ok,const std::string& why) {if(!ok)throw std::runtime_error(why);}
unsigned changed(const Pixels& a,const Pixels& b) {
    require(!a.empty()&&a.size()==b.size(),"nonempty equal image shapes");
    unsigned count=0;
    for(std::size_t i=0;i<a.size();i+=4)count+=a[i]!=b[i]||a[i+1]!=b[i+1]||a[i+2]!=b[i+2];
    return count;
}
Pixels read(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);require(bool(input),"read-only input open");
    return Pixels(std::istreambuf_iterator<char>(input),{});
}
void capture(const std::filesystem::path& out,const std::string& name,const Pixels& pixels,unsigned w=1280,unsigned h=720) {
    if(out.empty())return;
    require(pixels.size()==std::size_t(w)*h*4,"capture shape");
    std::ofstream file(out/(name+".ppm"),std::ios::binary);file<<"P6\n"<<w<<' '<<h<<"\n255\n";
    for(std::size_t i=0;i<pixels.size();i+=4)file.write(reinterpret_cast<const char*>(pixels.data()+i),3);
    require(bool(file),"fresh capture written");
}
// Compare the public decoder against actual stored indices and ARGB words,
// using the file's virtual palette address. Neither the car nor its file date
// selects a layout. A mask receives exactly the same byte-level check.
void verify_library(const std::filesystem::path& root,const std::string& car) {
    const auto bytes=read(root/"Cars"/car/"VINYLS.BIN");
    const auto pack=parse_texture_pack(bytes.data(),bytes.size());
    require(pack.ok()&&!pack.textures.empty(),car+" vinyl pack parsed");
    unsigned checked=0;
    for(const auto& texture:pack.textures) {
        require(texture.valid,car+" vinyl record rejected: "+texture.name);
        if(texture.name!=car+"_FLAME1"&&texture.name!=car+"_FLAME1_MASK"&&
           texture.name!=car+"_1"&&texture.name!=car+"_1_MASK")continue;
        require(texture.format==PixelFormat::p8,"real native P8 source/mask");
        Pixels stored,indices,rgba;P8Palette palette{};std::size_t unused=0;std::string error;
        require(jdlz_decompress(bytes.data()+texture.blob_offset,texture.blob_size,
            texture.jdlz_decompressed_size,stored,unused,error),error);
        const auto at=std::size_t(texture.virtual_end)-texture.virtual_offset;
        require(at>=texture.data_size&&at+kP8PaletteSize==stored.size(),"stored palette address and exact bounds");
        require(texture_payload(bytes.data(),bytes.size(),texture,indices,unused,error,&palette),error);
        require(indices.size()==texture.data_size&&std::equal(indices.begin(),indices.end(),stored.begin()),"complete real mip chain preserved");
        require(std::equal(palette.begin(),palette.end(),stored.begin()+at),"all real palette bytes preserved");
        require(decode_level(PixelFormat::p8,texture.width,texture.height,indices.data(),
            std::size_t(texture.width)*texture.height,rgba,error,&palette),error);
        for(std::size_t p=0;p<rgba.size()/4;++p) {
            const auto color=at+std::size_t(stored[p])*4;
            require(rgba[p*4]==stored[color+2]&&rgba[p*4+1]==stored[color+1]&&
                rgba[p*4+2]==stored[color]&&rgba[p*4+3]==stored[color+3],"real source/mask ARGB expansion");
        }
        ++checked;
    }
    require(checked==4,"both real designs and their masks checked");
    std::cout<<"PASS library "<<car<<" valid_records="<<pack.textures.size()<<" source_mask_pixels_exact\n";
}

struct Garage {
    const std::filesystem::path& root;
    const std::filesystem::path& output;
    const std::vector<unsigned char>& globals;
    const CareerCatalog& catalog;
    FrontendArt& art;
    CareerProfile profile;
    CareerGarage menu;
    FrontendGpuScene scene;
    std::vector<unsigned> indices;
    std::string signature,base_signature;
    bool purchased=false,fixed_performance=false;
    std::string error,prefix;

    Garage(const std::filesystem::path& r,const std::filesystem::path& o,const Pixels& g,
           const CareerCatalog& c,FrontendArt& a,CareerProfile p,std::string name,bool fixed):
        root(r),output(o),globals(g),catalog(c),art(a),profile(std::move(p)),fixed_performance(fixed),prefix(std::move(name)) {
        require(scene.load_owned_ride(root,1280,720,globals,catalog,profile,error,{}),error);
        // Deterministic zero-time views retain real ordinary garage geometry.
        scene.focus_part(0);scene.road_target(0);require(scene.frame(0,0,error),error);
    }
    void apply() {
        const auto next=menu.preview_signature(profile),installed=CareerGarage::installed_signature(profile);
        const bool reuse=!menu.previewing()&&!signature.empty()&&installed==base_signature;
        if(!reuse&&next!=signature) {
            std::vector<CareerRideSetup> variants;std::vector<unsigned> mapping;
            require(menu.prepare_previews(globals,catalog,profile,variants,mapping,error),error);
            FrontendGpuScene prepared;
            const auto source=scene.car_source();const auto environment=scene.environment();
            require(prepared.load_garage(root,1280,720,variants,error,nullptr,environment,source),error);
            require(prepared.car_source()==source,"warm garage keeps shared immutable geometry");
            const auto selected=menu.previewing()?mapping.at(menu.preview_index()):0;
            require(scene.adopt_garage(prepared,error,selected),error);
            require(validate_recorded_commands(prepared.commands(),error)&&validate_recorded_commands(scene.commands(),error),error);
            indices=std::move(mapping);signature=next;base_signature=installed;
        }
        const auto selected=menu.previewing()?indices.at(menu.preview_index()):0;
        require(scene.select_part(selected,error)&&scene.frame(0,0,error),error);
        FrontendUiFrame ui;art.record_career(1280,720,catalog,profile,0,"",ui,&menu);
        require(!ui.vertices.empty(),"ordinary application garage UI recorded");
    }
    Pixels image(const std::string& name,bool ui=false) {
        // Keep a common view for pixel comparisons. The production bank and
        // its command selection above still follow the actual menu path.
        scene.focus_part(0);scene.road_target(0);require(scene.frame(0,0,error),error);
        Pixels pixels;require(scene.render_reference(pixels,error),error);
        if(ui)art.draw_career({pixels.data(),1280,720,1280*4},catalog,profile,0,"",&menu);
        capture(output,prefix+"-"+name,pixels);return pixels;
    }
    void enter(){require(menu.accept(catalog,profile,purchased,error),error);}
    void choose(unsigned value) {
        const auto& items=menu.entries();
        const auto at=std::find_if(items.begin(),items.end(),[&](const auto& item){return item.value==value;});
        require(at!=items.end(),"ordinary menu value "+std::to_string(value));
        menu.move(int(at-items.begin())-int(menu.selected()));
    }
    void layers() {
        menu.reset(catalog,profile,fixed_performance);enter();choose(5);enter();
        require(menu.page()==GaragePage::vinyl_layers,"Visual/Vinyl entry");
    }
    std::uint32_t design(unsigned slot,unsigned family) {
        layers();choose(slot);enter();
        if(menu.dialog()==GarageDialog::vinyl_layer)enter();
        require(menu.page()==GaragePage::vinyl_groups,"native replace/empty layer groups");
        choose(0);enter();choose(family);enter();
        require(menu.page()==GaragePage::parts&&menu.slot()==slot,"native side designs");
        const auto& items=menu.entries();
        const auto at=std::find_if(items.begin(),items.end(),[](const auto& item){return item.available&&item.part&&!item.installed;});
        require(at!=items.end(),"available real vinyl design");menu.move(int(at-items.begin())-int(menu.selected()));
        return at->part;
    }
    void buy(std::uint32_t key,unsigned slot) {
        const auto bank=profile.bank;const auto price=menu.entries().at(menu.selected()).price;
        enter();require(menu.confirming()&&!purchased,"first accept only confirms");
        enter();require(purchased&&profile.ride.installed[slot]==key&&profile.bank==bank-price,"exact design and authored price committed once");
    }
    Pixels return_menu(const std::string& name) {
        while(!menu.back(catalog,profile)){}
        profile.page=CareerPage::menu;
        FrontendGpuScene returned;
        require(returned.load_owned_ride(root,1280,720,globals,catalog,profile,error,scene.environment()),error);
        returned.focus_part(0);returned.road_target(0);require(returned.frame(0,0,error),error);
        Pixels pixels;require(returned.render_reference(pixels,error),error);capture(output,prefix+"-"+name,pixels);return pixels;
    }
};

CareerProfile career_car(const CareerCatalog& catalog,const std::string& car,const std::filesystem::path& save) {
    CareerProfile profile;std::string error;
    require(load_career(save,catalog,profile,error)&&profile.page==CareerPage::intro,error);
    require(catalog.intro_won(profile,error)&&catalog.movie_finished(profile,error),error);
    const auto at=std::find_if(catalog.starters().begin(),catalog.starters().end(),[](const auto& entry){return entry.name=="CIVIC";});
    require(at!=catalog.starters().end(),"native starter");
    require(catalog.buy(profile,std::size_t(at-catalog.starters().begin()),error)&&catalog.movie_finished(profile,error),error);
    // A completed campaign fixture only supplies earned access and funds.
    // Every part installation, trade and transaction below uses production.
    for(const auto& row:catalog.events().records)if(row.number)profile.status[row.number]=kEventStatusWon;
    profile.style_high_water=1000000;profile.bank=1000000;
    profile.page=CareerPage::menu;
    require(catalog.enter_customization(profile,error),error);
    if(profile.page==CareerPage::customize_movie)require(catalog.movie_finished(profile,error),error);
    require(profile.page==CareerPage::garage,"ordinary customization entry");
    if(profile.car!=car)require(catalog.trade(profile,car,error),error);
    require(save_career(save,catalog,profile,error),error);
    CareerProfile loaded;require(load_career(save,catalog,loaded,error)&&loaded.car==car,error);
    return loaded;
}

Pixels race_car(const std::filesystem::path& root,const CareerCatalog& catalog,const Pixels& globals,
                const CareerProfile& profile,const std::filesystem::path& output,const std::string& label) {
    CareerRideSetup ride;std::string error;require(resolve_career_ride(globals,catalog,profile,ride,error),error);
    RaceCarDress dress;dress.request=&ride.request;dress.skin=&ride.skin;
    dress.bind=[](StockFrame& frame,const StockFrameInputs& input,const StockSceneRequest& request,std::string& e,void*) {
        return bind_frontend_runtime_skin(frame,request,e)&&bind_frontend_sponsors(input,request.installed_parts,frame,e);
    };
    IntroGrid grid;require(load_race_grid(root,1,profile.car,0,grid,error,&ride.performance,&dress),error);
    const auto human=std::find_if(grid.actors.begin(),grid.actors.end(),[](const auto& actor){return actor.config.role==Event0Role::human;});
    require(human!=grid.actors.end()&&human->frame,"actual owned race actor");
    for(unsigned slot=31;slot<=34;++slot)
        require(human->frame->report.slots[slot].record==*ride.request.installed_parts.records[slot],"race keeps exact installed vinyl slots");
    RaceSession session(grid.course,human->placement_spec,RaceSteering::baseline,human->hull);
    require(session.start(error,&human->pose),error);
    RaceGpuScene scene;require(scene.load(posix_file_system(),root,error,nullptr,nullptr,false,true,true,&human->assets,&dress,1,true),error);
    RaceGpuFrame cached,reference;
    require(scene.frame(session,cached,error)&&scene.frame(session,reference,error,nullptr,true),error);
    require(validate_recorded_commands(cached.commands,error)&&validate_recorded_commands(reference.commands,error),error);
    // Use the real chase camera and placed human, rather than orbiting the
    // local-space bounds after the grid has placed its geometry in the world.
    RenderOptions options;options.width=1280;options.height=720;
    options.material_state=MaterialStateMode::retail;options.car_shading=true;options.sky=true;
    require(drive_render_camera(session.camera(),ChaseFovMode::vertical_4_3,
        options.width,options.height,options.camera,error),error);
    options.camera.far_plane=125;
    CameraFrame basis;require(make_camera_frame(options.camera,options.width,options.height,basis,error),error);
    TrackCamera camera;camera.eye[0]=float(basis.eye.x);camera.eye[1]=float(basis.eye.y);camera.eye[2]=float(basis.eye.z);
    camera.target[0]=float(options.camera.target.x);camera.target[1]=float(options.camera.target.y);camera.target[2]=float(options.camera.target.z);
    camera.up[0]=0;camera.up[1]=1;camera.up[2]=0;camera.aspect=float(options.width)/options.height;
    camera.vertical_fov=float(options.camera.fov_y_deg*3.14159265358979323846/180);
    camera.near_plane=float(options.camera.near_plane);camera.far_plane=125;
    TrackFrustum frustum;require(track_frustum_look_at(camera,frustum),"actual race frustum");
    const auto visible=cull_track_region(scene.track().objects,frustum);
    TrackDrawList list;TrackDrawListOptions order;order.order=TrackDrawOrder::retail_bucket;
    require(build_track_draw_list(scene.track().scene,visible.visible,order,list,error),error);
    auto cpu_track=scene.track().scene;
    for(auto& texture:cpu_track.region.textures)if(texture.storage!=RenderTextureStorage::rgba8) {
        const auto format=texture.storage==RenderTextureStorage::dxt1?PixelFormat::dxt1:PixelFormat::dxt3;
        std::uint64_t bytes=0;require(level_size(format,texture.width,texture.height,bytes),"real track top-level size");
        require(bytes<=texture.blocks.size()&&decode_level(format,texture.width,texture.height,
            texture.blocks.data(),std::size_t(bytes),texture.rgba,error),error);
        texture.storage=RenderTextureStorage::rgba8;texture.blocks.clear();texture.mip_count=1;
    }
    cpu_track.region.cost.texture_bytes=0;
    for(const auto& texture:cpu_track.region.textures)cpu_track.region.cost.texture_bytes+=texture.payload().size();
    Frame background,frame;RenderStats stats;TrackRenderStats track_stats;
    require(render_track_draw_list(cpu_track,list,options,{},background,stats,track_stats,error),error);
    require(drive_place_instances(human->base_instances,session.car(),session.spec(),
        human->frame->scene.instances,&session.animation()),"actual race car placement");
    require(render_stock_frame(*human->frame,options,error),error);
    require(human->frame->stats.pixels_drawn>128,"actual chase view contains the car");
    require(compose_race_frame(background,human->frame->frame,frame),"actual race frame composition");
    capture(output,label+"-race-view",frame.rgba(),frame.width(),frame.height());
    bool bound=false;
    for(std::size_t i=0;i<cached.commands.draw_count();++i) {
        const auto& draw=cached.commands.draw_view(i).definition;
        if(draw.texture_resource==kNoHandle)continue;
        const auto& resource=cached.commands.resource_table().resources.at(draw.texture_resource);
        if(resource.bytes==human->frame->skin.rgba.size()&&resource.bytes&&
           std::equal(resource.data,resource.data+resource.bytes,human->frame->skin.rgba.begin()))bound=true;
    }
    require(bound,"actual race GPU commands bind the exact composed owned skin");
    return frame.rgba();
}

void verify_path(const std::filesystem::path& root,const std::filesystem::path& output,const std::filesystem::path& temp,
                 const Pixels& globals,const CareerCatalog& catalog,FrontendArt& art,const std::string& car,bool quick,bool fixed=false) {
    const auto prefix=std::string(fixed?"split-":quick?"quick-":"career-")+car;
    const auto save=temp/prefix;CareerProfile profile;std::string error;
    if(quick)require(catalog.free_profile(car,profile,error),error);
    else profile=career_car(catalog,car,save);
    profile.page=CareerPage::menu;Garage g(root,output,globals,catalog,art,profile,prefix,fixed);
    const auto plain=g.image("stock");const auto original=g.profile;
    if(quick)g.profile.page=CareerPage::garage;
    else require(catalog.enter_customization(g.profile,error),error);
    std::array<std::uint32_t,2> hover_keys{};
    for(unsigned family:{0U,7U}) {
        const auto name=std::string(family?"flame":"tear");
        const auto before=g.profile.ride.installed;const auto funds=g.profile.bank;
        require(!before[34],"hover witness starts with an empty native first layer");
        const auto selected=g.design(34,family);hover_keys[family?1:0]=selected;
        require(g.menu.page()==GaragePage::parts&&!g.menu.confirming(),"cursor only; no accept or purchase yet");
        require(g.menu.preview(g.profile).ride.installed[34]==selected&&g.profile.ride.installed==before&&g.profile.bank==funds,
            "cursor preview names exact design while saved selection and funds stay unchanged");
        g.apply();const auto hovered=g.image(name+"-hover-body");g.image(name+"-hover-ui",true);
        require(changed(plain,hovered)>128,"cursor alone visibly draws the selected vinyl on the clean body");
        require(!g.menu.back(catalog,g.profile)&&g.menu.page()==GaragePage::vinyl_types,"one B returns from design picker");
        g.apply();require(g.image(name+"-hover-back")==plain&&g.profile.ride.installed==before&&g.profile.bank==funds,
            "B restores exact old body without installing or spending");
        require(g.design(34,family)==selected,"repeat hover resolves the same design key");
        g.apply();require(g.image(name+"-hover-repeat")==hovered,"repeat cursor selection restores exact preview");
        require(!g.menu.back(catalog,g.profile),"cancel repeated hover");g.apply();
        require(g.image(name+"-hover-repeat-back")==plain,"repeat B restores clean body through warm bank");
        std::cout<<"HOVER_BEFORE_A "<<prefix<<" design="<<name<<" key="<<selected
                 <<" installed="<<g.profile.ride.installed[34]<<" preview_only=1 bank_unchanged=1 back_restored=1 repeat_same=1\n";
    }
    const auto key=g.design(34,7);const auto durable=g.profile.ride.installed;const auto bank=g.profile.bank;
    require(key==hover_keys[1],"purchase follows the exact FLAME1 cursor witness");
    g.apply();const auto preview=g.image("flame-preview");
    require(g.profile.ride.installed==durable&&g.profile.bank==bank,"highlight keeps durable profile and money");
    require(changed(plain,preview)>128,"FLAME1 visible on actual garage body");
    g.enter();require(!g.menu.back(catalog,g.profile)&&g.profile.ride.installed==durable&&g.profile.bank==bank,"cancel confirmation preserves ride and funds");
    g.buy(key,34);g.apply();g.image("flame-purchased-ui",true);
    const auto installed=g.profile;require(changed(plain,g.return_menu("installed-menu"))>128,"installed vinyl visible after menu return");
    g.profile.page=CareerPage::garage;
    const auto replacement=g.design(34,0);require(replacement==hover_keys[0],"replacement buys the exact TEAR1 cursor witness");g.apply();
    require(changed(preview,g.image("replacement-preview"))>128,"occupied-layer replacement visibly previews");
    while(!g.menu.back(catalog,g.profile)){}g.apply();
    require(g.image("replacement-canceled")==preview&&g.profile.ride.installed==installed.ride.installed,"cancel replacement restores purchased design");
    g.design(34,0);g.buy(replacement,34);g.apply();
    require(changed(preview,g.image("replacement-installed"))>128,"confirmed replacement changes actual body");
    const auto restored=g.design(34,7);require(restored==key,"original purchased design remains selectable");
    require(g.menu.entries()[g.menu.selected()].price==0,"owned design reinstalls without charging again");
    g.buy(restored,34);g.apply();require(g.image("reinstalled")==preview,"reinstalled design has exact original appearance");
    const auto tear=g.design(33,0);g.buy(tear,33);g.apply();const auto layered=g.image("two-layers");
    require(changed(preview,layered)>128,"second layer visibly composes with the first");
    g.layers();g.choose(34);const auto before_colors=g.profile.ride.installed;
    require(g.menu.edit_vinyl_colors(catalog,g.profile,error),error);
    const auto channels=g.menu.color_channels();require(channels>=1,"real remappable design channels");
    for(unsigned i=0;i<channels;++i) {
        g.menu.move(-int(g.menu.selected()));g.menu.move_color(int(i+2),0);g.enter();
        require(g.profile.ride.installed==before_colors&&!g.purchased,"color channel steps are transient");
    }
    g.apply();const auto colored_preview=g.image("color-preview");
    require(changed(layered,colored_preview)>128,"actual selected color changes visible body");
    require(!g.menu.back(catalog,g.profile),"cancel color confirmation");
    while(g.menu.page()==GaragePage::colors)require(!g.menu.back(catalog,g.profile),"cancel channel draft");
    g.apply();require(g.image("color-canceled")==layered&&g.profile.ride.installed==before_colors,"all canceled colors restore exact composed image");
    require(g.menu.edit_vinyl_colors(catalog,g.profile,error),error);
    for(unsigned i=0;i<channels;++i){g.menu.move(-int(g.menu.selected()));g.menu.move_color(int(i+2),0);g.enter();}
    g.enter();require(g.purchased,"confirm all colors once");g.apply();const auto colored=g.image("color-installed");
    require(colored==colored_preview,"confirmed color equals transient preview");
    const auto painted=g.profile.ride.installed;g.layers();g.choose(34);
    require(g.menu.reorder_vinyl(1,catalog,g.profile),"native reorder");
    require(g.profile.ride.installed[33]==painted[34]&&g.profile.ride.installed[34]==painted[33],"reorder swaps actual designs");
    for(unsigned i=0;i<4;++i)require(g.profile.ride.installed[50+i]==painted[54+i]&&g.profile.ride.installed[54+i]==painted[50+i],"reorder carries every color");
    g.apply();g.image("reordered");
    const auto persisted=g.profile;
    if(!quick) {
        require(save_career(save,catalog,persisted,error),error);CareerProfile loaded;
        require(load_career(save,catalog,loaded,error)&&loaded.ride.installed==persisted.ride.installed&&loaded.bank==persisted.bank,error);
        g.profile=loaded;
    } else {
        CareerProfile loaded;
        if(fixed){require(catalog.free_profile(car,loaded,error),error);loaded.ride=persisted.ride;}
        else require(catalog.quick_profile(car,1000000,loaded,error,&persisted.ride),error);
        require(loaded.ride.installed==persisted.ride.installed,"Quick Ride per-car installed selections restored");g.profile=loaded;
    }
    g.profile.page=CareerPage::garage;g.layers();g.apply();const auto saved_image=g.image("reentered");
    require(changed(plain,saved_image)>128,"saved layers/colors survive reentry and a warm source cache");
    if(!quick) {
        const auto stock_race=race_car(root,catalog,globals,original,output,prefix+"-stock");
        const auto owned_race=race_car(root,catalog,globals,g.profile,output,prefix+"-owned");
        const auto pixels=changed(stock_race,owned_race);std::cout<<"RACE_VISIBLE "<<car<<" changed_pixels="<<pixels<<'\n';
        require(pixels>32,"installed vinyl visibly reaches actual race actor");
    }
    // Removal uses the original occupied-layer dialog, then a repeat entry
    // proves that a prepared variant cannot resurrect a removed decal.
    for(unsigned slot:{34U,33U}) {
        g.layers();g.choose(slot);g.enter();require(g.menu.dialog()==GarageDialog::vinyl_layer,"occupied layer dialog");
        g.menu.move(1);g.enter();require(g.purchased&&!g.profile.ride.installed[slot],"remove exact layer");
        for(unsigned i=0;i<4;++i)require(!g.profile.ride.installed[42+(slot-31)*4+i],"remove matching remap channels");
        g.apply();
    }
    require(g.image("removed")==plain,"removal restores exact original body through warm bank");
    require(g.return_menu("removed-menu")==plain,"removal survives normal menu return");
    if(!quick) {
        require(save_career(save,catalog,g.profile,error),error);CareerProfile cleared;
        require(load_career(save,catalog,cleared,error)&&cleared.ride.installed==g.profile.ride.installed,error);g.profile=cleared;
    }
    g.profile.page=CareerPage::garage;g.design(34,7);g.apply();
    require(g.image("repeat-preview")==preview,"repeat preview is fresh after purchase/remove/cache reuse");
    while(!g.menu.back(catalog,g.profile)){}g.apply();
    require(g.image("repeat-canceled")==plain,"back cancels repeat preview and restores ordinary body");
    require(installed.ride.installed[34]==key,"first purchase retained in independent snapshot");
    std::cout<<"PASS "<<prefix<<" preview/cancel/purchase/layers/colors/reorder/save/reentry/remove/cache"<<(quick?"":"/race")<<"\n";
}
}

int main(int argc,char** argv) {
    if(argc<2||argc>3)return 2;
    std::filesystem::path temporary;
    try {
        const auto root=std::filesystem::u8path(argv[1]);std::filesystem::path output;
        if(argc==3){output=std::filesystem::u8path(argv[2]);require(!std::filesystem::exists(output),"fresh output required");std::filesystem::create_directories(output);}
        const auto tick=std::chrono::high_resolution_clock::now().time_since_epoch().count();
        for(unsigned i=0;i<128;++i){auto p=std::filesystem::temp_directory_path()/("nfsu-vinyl-"+std::to_string(tick)+"-"+std::to_string(i));if(std::filesystem::create_directory(p)){temporary=p;break;}}
        require(!temporary.empty(),"exclusive save fixture");
        Pixels globals;std::vector<RaceTableIssue> issues;require(load_race_image(root/"Global/GLOBALB.BUN",globals,issues),"read-only globals");
        CareerCatalog career,quick;std::string error;require(career.load(root,error)&&quick.load_free_drive(root,error),error);
        FrontendArt art;require(art.load(root,error,false)&&art.load_career_pages(root,career,error),error);
        for(const std::string car:{"ECLIPSE","CIVIC"}) {
            verify_library(root,car);
            verify_path(root,output,temporary,globals,career,art,car,false);
            verify_path(root,output,temporary,globals,quick,art,car,true);
            verify_path(root,output,temporary,globals,quick,art,car,true,true);
        }
        std::filesystem::remove_all(temporary);std::cout<<"PASS native vinyl library and ordinary career/Quick Ride appearance paths\n";
    } catch(const std::exception& e) {
        std::cerr<<"FAIL vinyl garage: "<<e.what()<<'\n';
        if(!temporary.empty())std::filesystem::remove_all(temporary);
        return 1;
    }
}
