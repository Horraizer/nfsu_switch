#include "nfsu/career_garage.h"
#include "nfsu/career_ride.h"
#include "nfsu/deko_draw_order.h"
#include <numeric>

void verify_car_glass_order(const std::filesystem::path& root) {
    const auto require=[](bool ok,const std::string& message) {
        if(!ok)throw std::runtime_error("car glass order: "+message);
    };
    std::string error;CareerCatalog catalog;
    require(catalog.load_free_drive(root,error),error);
    unsigned cases=0,transparent=0;
    for(const std::string car:{"RSX","INTEGRA","ECLIPSE"})for(unsigned lod=0;lod<2;++lod) {
        CareerProfile profile;require(catalog.free_profile(car,profile,error),error);
        profile.page=CareerPage::garage;
        for(unsigned window=0;window<2;++window) {
            CareerGarage garage;garage.reset(catalog,profile);bool bought=false;
            const auto enter=[&](){require(garage.accept(catalog,profile,bought,error),error);};
            enter();garage.move(4);enter();garage.move(int(window));enter();
            if(garage.page()==GaragePage::decals_sizes)enter();
            if(garage.page()==GaragePage::decals_slots)enter();
            const auto entry=std::find_if(garage.entries().begin(),garage.entries().end(),
                [](const auto& value){return value.name=="EUROLITE";});
            require(entry!=garage.entries().end(),"normal white sponsor menu absent");
            garage.move(int(entry-garage.entries().begin())-int(garage.selected()));enter();enter();
            require(bought,"normal sponsor purchase failed");
        }
        const auto& parts=catalog.tuning().parts().records;
        const auto tint=std::find_if(parts.begin(),parts.end(),[](const auto& p){return p.slot==115&&p.name=="DARK TINT BLACK";});
        require(tint!=parts.end()&&catalog.buy_part(profile,115,tint->part_name_hash,error),error);
        CarAssets assets;StockFrameInputs inputs;StockFrame frame;CareerRideSetup ride;
        require(load_car_assets(root/"Global/GLOBALB.BUN",car,assets,error),error);
        require(read_car_frame_inputs(root,assets,inputs,true,error)&&read_exhaust_family_inputs(root,inputs),error);
        require(resolve_career_ride(inputs.file(StockFrameFile::global_bun).bytes,catalog,profile,ride,error),error);
        ride.request.lod=lod;
        require(prepare_race_car_frame(inputs,root,ride.request,ride.skin,frame,error,true)&&
            bind_frontend_runtime_skin(frame,ride.request,error)&&
            bind_frontend_sponsors(inputs,ride.request.installed_parts,frame,error),error);
        RenderOptions options;options.car_shading=true;options.material_state=MaterialStateMode::retail;
        RecordedCommands commands;require(record_car_commands(frame.scene,options,{},
            frame.skinned?frame.skin_binding.source:kNoHandle,commands,error),error);
        auto& draws=commands.owning_draws();const auto& resources=commands.resource_table().resources;
        // CarRenderInfo56A8FA..56A919 installs the cutout driver in the
        // constructor, including world cars. The translucent placeholder
        // otherwise writes an invisible card through the Eclipse glass.
        unsigned driver=0;
        for(const auto& draw:frame.scene.draws)if(draw.drawable) {
            require(draw.texture_hash!=bin_hash("DRIVER"),"world driver still binds the translucent placeholder");
            if(draw.texture_hash!=bin_hash("DRIVER_MALE"))continue;
            ++driver;
            require(draw.binding==BindingKind::resolved&&render_alpha_test_enabled(
                frame.scene.textures.at(draw.texture).alpha_test_mode),"world driver must use its native cutout state");
        }
        require(driver!=0,"actual world driver control absent");
        unsigned overlays=0,defrost=0;std::vector<std::size_t> overlay_indices,window_indices;
        for(const auto& draw:draws) {
            const auto& source=frame.scene.draws.at(draw.group);
            const auto slot=draw.instance==kNoHandle?0:frame.scene.instances.at(draw.instance).part_slot;
            const bool window=source.material_key_hash==bin_hash("DECAL")&&
                (slot==kSlotDecalFrontWindow||slot==kSlotDecalRearWindow);
            const bool glass=draw.pipeline.blend&&(source.material_key_hash==bin_hash("WINDSHIELD")||
                source.material_key_hash==bin_hash("WINDOWMASK"));
            require(draw.vehicle_window_layer==(window||glass),car+" native glass/decal classification differs");
            if(draw.vehicle_window_layer)window_indices.push_back(std::size_t(&draw-draws.data()));
            if(resources.at(draw.texture_resource).texture_hash==bin_hash("WINDOWDEFROST")&&
               source.material_key_hash==bin_hash("WINDSHIELD")) {
                ++defrost;
                const auto& texture=frame.scene.textures.at(source.texture);
                require(draw.pipeline.blend&&render_draw_layer(texture.layer_group,texture.layer_order)==13,
                    "RSX defrost must use its real blended native window layer");
                require(!deko_actor_before_glass(draw.pipeline.blend,false,draw.vehicle_window_layer),
                    "genuine RSX WINDOWDEFROST windshield must remain in the stable glass pass");
            }
            if(!window)continue;
            overlay_indices.push_back(std::size_t(&draw-draws.data()));
            ++overlays;
            require(draw.pipeline.depth_write&&draw.pipeline.depth_test==shader_manifest::CompareOp::less_equal&&
                draw.pipeline.alpha_test==shader_manifest::CompareOp::always&&commands.frame.options[3]==0,
                "original transparent decal depth/discard state changed");
            const auto& texture=frame.scene.textures.at(resources.at(draw.texture_resource).source);
            require(!texture.rgba.empty(),"native sponsor RGBA absent");
            bool zero=false;for(std::size_t p=3;p<texture.rgba.size();p+=4)zero|=texture.rgba[p]==0;
            require(zero,"native EUROLITE no longer has transparent depth-writing texels");++transparent;
        }
        require(overlays==2,"normal front/rear sponsor geometry absent");
        require(car!="RSX"||defrost!=0,"actual RSX rear defrost control absent");
        // A later real body draw stands for the independently submitted rival.
        // Every source slot/uniform index remains unchanged by this schedule.
        const auto body=std::find_if(draws.begin(),draws.end(),[&](const auto& d) {
            return !d.pipeline.blend&&d.pipeline.depth_write&&!d.vehicle_window_layer&&d.texture_resource<resources.size()&&
                resources[d.texture_resource].texture_hash!=kIntactCrashWindowHashes[0]&&
                resources[d.texture_resource].texture_hash!=kIntactCrashWindowHashes[1];
        });
        require(body!=draws.end(),"opaque actor control absent");
        const auto rival=draws.size();draws.push_back(*body);
        std::vector<std::size_t> order(draws.size());std::iota(order.begin(),order.end(),0);
        const auto intact=[&](const auto& d) {return d.texture_resource<resources.size()&&
            std::find(kIntactCrashWindowHashes.begin(),kIntactCrashWindowHashes.end(),
                resources[d.texture_resource].texture_hash)!=kIntactCrashWindowHashes.end();};
        std::stable_partition(order.begin(),order.end(),[&](auto i) {
            return deko_actor_before_glass(draws[i].pipeline.blend,intact(draws[i]),draws[i].vehicle_window_layer);
        });
        const auto position=[&](auto index){return std::find(order.begin(),order.end(),index)-order.begin();};
        for(std::size_t w=0;w<window_indices.size();++w) {
            require(position(rival)<position(window_indices[w]),"rival body must precede every native window layer");
            if(w)require(position(window_indices[w-1])<position(window_indices[w]),
                "native window/mask/defrost/overlay source order changed");
        }
        for(const auto i:overlay_indices) {
            require(position(rival)<position(i),"rival body must exist behind transparent overlay");
            for(std::size_t g=0;g<rival;++g)if(intact(draws[g]))
                require(position(rival)<position(g)&&position(g)<position(i),
                    "glass must follow rival body and precede depth-writing sponsor");
        }
        ++cases;
    }
    std::cout<<"PASS actual Acura/Eclipse A/B driver cutout, window overlays and opaque rival; cases="<<cases
             <<" transparent sponsor surfaces="<<transparent<<'\n';
}
