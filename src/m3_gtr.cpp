#include "nfsu/m3_gtr.h"
#include "nfsu/m3_handling.h"
#include "race_grid_identities.h"
#include <fstream>
#include "nfsu/stock_frame.h"
#include "nfsu/sha256.h"
#include "nfsu/texture.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace nfsu {
namespace {
using Bytes=std::vector<unsigned char>;
// Only accept body fragments built from the known V3 donor meshes. A stale
// selection, a partial SD copy or a pack from another version leaves stock
// geometry intact. The digest covers the complete mesh, including counts.
Bytes optional_body(const std::filesystem::path& root,M3Body& mask) {
    std::ifstream file(root/"Addons"/"M3GTR.body.bin",std::ios::binary|std::ios::ate);
    if(!file)return {};
    // tools/mw_m3_body.py, in ascending order of selection mask.
    struct Variant {std::size_t bytes;const char* digest;};
    static constexpr Variant variants[]={
        {403382,"D1A23AFBF0ED2C6B8E09BDEE09E630D6954A78B05735EC8E20EE6E30464B1488"},
        {397766,"8D7F59FE099D72D306E07735ED70F32E942AF744242291CD2E5E3C0454842993"},
        {414614,"33B00B0D6B912BF758E876CACBA0A170DF19D958F8CC904E30898FD2DCEBCEAE"},
        {384898,"AF903FF7A7F76F3AD761CC1618830B01E9BCB51C3C95A0C6D3CE088016952981"},
        {401766,"96B2584CC4273DE51717E196A3D338E6AB3B06C41B4E665C3274E89645295697"},
        {396150,"D823FD775B3A3AF630C8DC2F08562B3DB1D7D582BAEA2C0E080D3FDCBAECB44A"},
        {412998,"8022231769AFC517BAF4CD28C9AE7D1ADAEB7923056E5445EBFB4431CA195B14"},
        {419042,"A3A1F33CB556A6CBCB74B58EDD20C024C63B897309598FA39E3F25706511DD74"},
        {435890,"16B7A41C7E2B595D4B0CECAD820CB0832910F090F4AF1476C119D620D047B4AA"},
        {430274,"5FF95523B6633D1C8691F4606C61775AE1AB92B8D94B4D15828D3E31481EBE51"},
        {447122,"493D159E0DF38B1B16491A9A6C47FA0070BBD36C22BE054D7B6740194AB8285E"},
        {417426,"9063195BD9058525B8216F3D1B8721E47FB24268AA04AD21C61DD1603BC57CE9"},
        {434274,"0EAD572B58939C395D6ADA39A331ACE7F57C580C4D55D0BD1D9657E4EE575822"},
        {428658,"8A82803D6F5D9EE3C431001CB0980EFEC0C4040DF28B8F34F09A17BE99306D9F"},
        {445506,"B13DDC10A5841BB6B17BD41F9D54EB455414C30B2683F47EA3D61795956BF9D5"},
    };
    const auto length=file.tellg();
    if(std::none_of(std::begin(variants),std::end(variants),
                    [length](const auto& v){return std::streamoff(v.bytes)==length;}))return {};
    Bytes bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size())))return {};
    const auto hash=sha256_hex(sha256(bytes.data(),bytes.size()));
    for(unsigned i=0;i<std::size(variants);++i)if(bytes.size()==variants[i].bytes&&hash==variants[i].digest) {
        mask=M3Body(i+1);
        return bytes;
    }
    return {};
}

struct GarageKey { std::size_t bytes; const char* index_hash; };
using GarageSet=std::array<GarageKey,grid_identity::globals.size()>;
// Same order as the authenticated GLOBALB banks. The Xbox and PC Supra
// produce byte-identical wings. PS2 and GameCube use their own geometry.
constexpr GarageKey kPcGarage{7934630,
    "C524E92068307DBE7008B2C0BE5CA0A0012F219FF01B6AEBFD8FF87BF50DBCE2"};
constexpr GarageSet kPcGarages{{
    kPcGarage,
    {7924910,"FBD6B252EECF8BC44DEED144197C0312560EB66A17359C5E29EC50715BD82E27"},
    {7923362,"8786A200CBB75FFEDF2541A70C3A8FDFF6C883F2551846AA9E9BF4A7D2604FBE"},
    kPcGarage
}};

constexpr GarageKey kPs2Garage{4000196,
    "E9EB0CDCD2CA8222BC52CF8865E43A4A096C70B81862D26040FB67C96C5829A3"};
constexpr GarageSet kPs2Garages{{
    kPs2Garage,
    {3990476,"28DC61102DE2EB9EC2786F1301B8C9CF16EB73C37EB7D5689DA3F2709594CC45"},
    {3988928,"3BE58D59D44C448730AAF68D40CDA5BA6A3DD2DC018BC9FD3E58C6C6DCFDE792"},
    kPs2Garage
}};

// The authenticated model selects its own compatible library. The old
// standalone body meshes only fit the PC V3 donor, never the PS2 shell.
struct Visual {
    std::size_t bytes;
    const char* hash;
    const GarageSet* garages; // V2 has no garage.
    bool standalone_body;
};
constexpr Visual kVisuals[]={
    {kM3LegacyVisualBytes,"F3C5DFBD883B6B33789933F4BC6DF6608B33A78945FC390F2C3B845D8698647F",nullptr,false},
    {kM3VisualBytes,"E593C05422112341213A4EC95D11453270261516C53A1BDAE38400B5A813B79C",&kPcGarages,true},
    {kM3Ps2VisualBytes,"58A53E10EE779DEB5835B6C359E9F0456A9F063079E67E2FF07CBED30C91755A",&kPs2Garages,false}
};

// Authenticate before using any counts or offsets. A partial copy hides
// the optional car. Keep the verified bytes for the actual decode.
const Visual* read_pack(const std::filesystem::path& root,Bytes& pack) {
    std::ifstream file(root/"Addons"/"M3GTR.bin",std::ios::binary|std::ios::ate);
    if(!file)return nullptr;
    const auto length=file.tellg();
    for(const auto& visual:kVisuals) {
        if(length!=std::streamoff(visual.bytes))continue;
        pack.resize(visual.bytes);
        file.seekg(0);
        if(file.read(reinterpret_cast<char*>(pack.data()),std::streamsize(pack.size()))&&
           sha256_hex(sha256(pack.data(),pack.size()))==visual.hash)return &visual;
    }
    return nullptr;
}

const Visual* inspect_pack(const std::filesystem::path& root) {
    Bytes pack;
    return read_pack(root,pack);
}

const GarageKey* garage_key(const std::filesystem::path& root,const GarageSet& garages) {
    std::ifstream file(root/"Global/GLOBALB.BUN",std::ios::binary|std::ios::ate);
    const auto length=file.tellg();
    if(!file||length<=0||length>4*1024*1024)return nullptr;
    file.seekg(0);
    Sha256 hash;
    std::array<unsigned char,16384> block;
    for(std::streamoff left=length;left>0;) {
        const auto n=std::min<std::streamoff>(left,block.size());
        if(!file.read(reinterpret_cast<char*>(block.data()),n))return nullptr;
        hash.update(block.data(),std::size_t(n));
        left-=n;
    }
    const auto digest=sha256_hex(hash.finish());
    for(std::size_t i=0;i<garages.size();++i)
        if(grid_identity::globals[i]==digest)return &garages[i];
    return nullptr;
}

// Fixed index of authenticated fragments. Only fetch the selected shell and
// wing during a preview. Never trust offsets from an unrecognised index.
class GarageBank {
    struct Record {std::uint32_t size;Sha256Digest hash;};
    static_assert(sizeof(Record)==36);
    std::array<Record,15+kM3LastWing> index_{};
    std::ifstream file_;
public:
    bool open(const std::filesystem::path& root,const GarageSet& garages) {
        file_.open(root/"Addons"/"M3GTR.garage.bin",std::ios::binary|std::ios::ate);
        if(!file_)return false;
        const auto* key=garage_key(root,garages);
        if(!key||file_.tellg()!=std::streamoff(key->bytes))return false;
        file_.seekg(0);
        auto* bytes=reinterpret_cast<unsigned char*>(index_.data());
        return file_.read(reinterpret_cast<char*>(bytes),sizeof(index_))&&
            sha256_hex(sha256(bytes,sizeof(index_)))==key->index_hash;
    }
    bool load_fragment(unsigned id,Bytes& bytes) {
        const auto& record=index_.at(id-1);
        std::streamoff start=sizeof(index_);
        for(unsigned i=1;i<id;++i)start+=index_[i-1].size;
        file_.seekg(start);
        bytes.resize(record.size);
        return file_.read(reinterpret_cast<char*>(bytes.data()),record.size)&&
            sha256(bytes.data(),bytes.size())==record.hash;
    }
    bool complete() {
        Bytes bytes;
        for(unsigned i=1;i<=15;++i)if(!load_fragment(i,bytes))return false;
        for(unsigned i=1;i<=kM3Spoilers;++i)
            if(!load_fragment(15+kM3RetiredWings+i,bytes))return false;
        return true;
    }
};

struct Exterior { Bytes body,wing; };
Exterior exterior(const std::filesystem::path& root,M3Body choice,const Visual& visual) {
    if(!visual.garages)return {};
    if(choice==kM3Auto) {
        if(!visual.standalone_body)return {};
        M3Body mask=0;
        auto body=optional_body(root,mask);
        if(mask&8U) {
            // The standalone kit bakes the wing into the same mesh as the
            // bumpers and hood. Keep that mesh intact without a usable bank.
            GarageBank bank;
            Bytes shell;
            const auto id=mask&7U;
            if(bank.open(root,*visual.garages)&&(!id||bank.load_fragment(id,shell)))body=std::move(shell);
        }
        return {std::move(body),{}};
    }
    if(!choice||!valid_m3_body(choice))return {};
    const unsigned wing=choice>>3;
    GarageBank bank;
    Exterior selected;
    if(!bank.open(root,*visual.garages)||!bank.load_fragment((choice&7U)|(wing?8U:0U),selected.body)||
       (wing&&!bank.load_fragment(15+wing,selected.wing)))return {};
    return selected;
}

void carbon_weave(RenderTexture& image) {
    image.valid=true;image.width=image.height=64;
    image.hash=bin_hash("BMWM3GTRE46_CARBON");image.record=14;
    image.rgba.reserve(64*64*4);
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x) {
        const bool warp=(x/2+y/2)%4<2;
        const unsigned shade=(warp?44:23)+8*((warp?x:y)&1);
        for(unsigned c:{shade,shade+2,shade+4,255U})image.rgba.push_back(static_cast<unsigned char>(c));
    }
}

struct Reader {
    const Bytes& data;
    std::size_t pos=0;
    const unsigned char* take(std::size_t bytes) {
        if(bytes>data.size()-pos)throw std::runtime_error("short M3 pack");
        const auto* p=data.data()+pos;pos+=bytes;return p;
    }
    template<typename T> T get() {
        T value;std::memcpy(&value,take(sizeof(T)),sizeof(T));return value;
    }
    std::uint32_t word(){return get<std::uint32_t>();}
};

void read_vertices(Reader& r,PreparedMesh& mesh) {
    for(auto& v:mesh.vertices) {
        v.px=r.get<float>();v.pz=r.get<float>();v.py=r.get<float>();
        v.nx=r.get<float>();v.nz=r.get<float>();v.ny=r.get<float>();
        std::memcpy(v.color,r.take(4),4);
        v.u=r.get<float>();v.v=r.get<float>();
    }
    for(auto& t:mesh.triangles) {
        t.a=r.get<std::uint16_t>();t.b=r.get<std::uint16_t>();t.c=r.get<std::uint16_t>();
    }
}

// Populate both the typed fields and the renderer's canonical UG draw record.
void finish_draw(PreparedDraw& d,const PreparedMesh& mesh) {
    std::fill_n(d.bounds_min,3,1.e10F);
    std::fill_n(d.bounds_max,3,-1.e10F);
    for(unsigned i=0;i<d.index_count/3;++i) {
        const auto& t=mesh.triangles.at(d.first_index/3+i);
        for(auto idx:{t.a,t.b,t.c}) {
            const auto& v=mesh.vertices.at(idx);
            const float xyz[]={v.px,v.pz,v.py};
            for(unsigned k=0;k<3;++k) {
                d.bounds_min[k]=std::min(d.bounds_min[k],xyz[k]);
                d.bounds_max[k]=std::max(d.bounds_max[k],xyz[k]);
            }
        }
    }
    auto put=[&](unsigned at,const auto& v){std::memcpy(d.raw.data()+at,&v,sizeof(v));};
    put(0,d.bounds_min);put(12,d.index_count);put(16,d.bounds_max);put(28,d.texture_slot);
    put(32,d.material_key_slot);put(52,d.first_index);put(56,d.flags);
}

void place(PreparedCarScene& sc,const PreparedCarScene& carrier,const PreparedMesh& mesh) {
    PreparedInstance part;
    part.mesh=mesh.source_index;
    const auto has=[&](const char* s){return mesh.name.find(s)!=std::string::npos;};
    const bool tire=has("_TIRE_"),brake=has("_BRAKE_");
    if(!tire&&!brake) {
        part.part_slot=has("_HEADLIGHT")?kSlotHeadlight:has("_BRAKELIGHT")?kSlotBrakelight:kSlotBody;
        sc.instances.push_back(part);return;
    }
    // MW supplies one complete wheel with its outer face on the -Y side.
    // Use the port's per-corner pivots and separate non-spinning calipers.
    part.part_slot=tire?kSlotWheel:kSlotBrake;
    for(const auto& wheel:carrier.instances) {
        if(wheel.part_slot!=kSlotWheel||(!tire&&has("_FRONT_")!=(wheel.copy<2)))continue;
        part.copy=wheel.copy;
        const bool left=wheel.copy==0||wheel.copy==3;
        const float side=left?1.F:-1.F;
        const float x=wheel.copy<2?kM3Front:kM3Rear;
        const float z=wheel.animation_pivot[2];
        part.transform[0]=part.transform[5]=-side;
        part.transform[12]=part.animation_pivot[0]=x;
        part.transform[13]=side*(tire?.921F:.838F);
        part.animation_pivot[1]=side*kM3TrackHalf[wheel.copy/2];
        part.transform[14]=part.animation_pivot[2]=z;
        sc.instances.push_back(part);
    }
}

// Match the six 56A780 aliases in damage field order. Only the textured
// windshield layer has glass UVs. WINDOWMASK is the fixed window surround.
int pane_slot(const std::string& name) {
    const char* const panes[]={"FRONT","REAR","FRONT_LEFT","REAR_LEFT","FRONT_RIGHT","REAR_RIGHT"};
    for(int i=0;i<6;++i)
        if(name==std::string("BMWM3GTRE46_KIT00_")+panes[i]+"_WINDOW_A")return i;
    return -1;
}

PreparedCarScene decode(Reader& source,const PreparedCarScene& carrier,RenderTexture& brake_on,
                        const std::filesystem::path& root,M3Body choice,const Visual& visual) {
    const bool legacy=!visual.garages;
    const unsigned texture_count=legacy?12:14,mesh_count=legacy?18:17;
    if(std::memcmp(source.take(8),legacy?"M3GTR02":"M3GTR03",8)||source.word()!=texture_count||source.word()!=mesh_count)
        throw std::runtime_error("unknown M3 pack");
    std::array<RenderTexture,15> images;
    std::array<std::size_t,15> handles;
    handles.fill(kNoHandle);
    for(unsigned i=0;i<texture_count;++i) {
        auto& image=i==13?brake_on:images[i==12?13:i];
        image.width=source.word();image.height=source.word();
        const std::size_t size=std::size_t(image.width)*image.height*4;
        const auto* pixels=source.take(size);
        image.rgba.assign(pixels,pixels+size);
        image.hash=bin_hash("BMWM3GTRE46_"+std::to_string(i));
        if(i==6)image.hash=kM3BrakeOff;
        if(i==12)image.hash=bin_hash("CARBOTTOM");
        if(i==13)image.hash=kM3BrakeOn;
        image.valid=true;image.record=i;
        if(i==9||i==10) {
            image.alpha_test_mode=2;image.alpha_blend_mode=1;image.layer_order=5;
            image.layer_group=i==9?1:0;
        }else if(i==4||i==3)image.alpha_test_mode=1;
    }
    // V2 has no underside in the pack. The UG CARBOTTOM uses the same UV layout.
    if(legacy) {
        const auto bottom=std::find_if(carrier.textures.begin(),carrier.textures.end(),
            [](const auto& t){return t.hash==bin_hash("CARBOTTOM")&&t.usable();});
        if(bottom!=carrier.textures.end())images[13]=*bottom;
    }
    // The UG plate is already present on the carrier.
    const auto plate=std::find_if(carrier.draws.begin(),carrier.draws.end(),
        [](const auto& d){return d.drawable&&d.material_key_hash==0x4c95c6f8U;});
    if(plate!=carrier.draws.end()&&plate->texture<carrier.textures.size())
        images[12]=carrier.textures[plate->texture];
    else images[12]=images[8];
    PreparedCarScene sc;
    sc.profile=SelectionProfile::stock_car;
    const auto selected=exterior(root,choice,visual);
    const unsigned extra=selected.wing.empty()?0:1;
    sc.source_mesh_counts={17U+extra};
    Reader variant{selected.body},wing{selected.wing};
    for(unsigned index=0;index<mesh_count+extra;++index) {
        const bool swap_body=index==0&&!selected.body.empty();
        if(swap_body) {
            // The authenticated V3 mesh starts with a 64 byte name and three
            // counts. Advance only the stock stream; retain all other meshes
            // and the original light and exhaust anchors at the end.
            source.take(64);
            const std::size_t vertices=source.word();
            const std::size_t faces=source.word();
            const std::size_t materials=source.word();
            source.take(vertices*36+faces*6+materials*20);
        }
        Reader& r=swap_body?variant:index==mesh_count?wing:source;
        PreparedMesh mesh;
        mesh.name=std::string(reinterpret_cast<const char*>(r.take(64)));
        if(index==mesh_count)mesh.name="BMWM3GTRE46_SPOILER_A";
        mesh.source_index=sc.meshes.size();
        mesh.vertices.resize(r.word());mesh.triangles.resize(r.word());mesh.material_count=r.word();
        read_vertices(r,mesh);
        // V2 contains an extra aggregate glass mesh at index zero. All
        // triangles (including winding and UVs) recur in the six panes.
        if(legacy&&index==0) { r.take(20*mesh.material_count);continue; }
        const int pane=pane_slot(mesh.name);
        const bool wheel=mesh.name.find("_TIRE_")!=std::string::npos;
        const bool brake=mesh.name.find("_BRAKE_")!=std::string::npos;
        if(!wheel&&!brake)for(auto& v:mesh.vertices)v.px-=.21F;
        if(wheel)for(auto& v:mesh.vertices) {
            v.px*=kM3Radius/.324F;v.py*=kM3Radius/.324F;
        }
        for(unsigned j=0;j<mesh.material_count;++j) {
            auto kind=r.word();
            PreparedDraw d;
            d.drawable=true;d.mesh=mesh.source_index;d.material_index=j;
            d.material_key_hash=r.word();d.flags=r.word()&0x1ffffU;
            d.first_index=r.word();d.index_count=r.word();
            if(d.material_key_hash==0x471a1dcaU&&pane>=0)d.window_slot=static_cast<std::int8_t>(pane);
            if(legacy&&d.material_key_hash==0x52bf4c34U&&images[13].valid)kind=13;
            auto& handle=handles.at(kind);
            if(kind==14&&handle==kNoHandle)carbon_weave(images[14]);
            if(handle==kNoHandle) {
                handle=sc.textures.size();
                sc.textures.push_back(std::move(images.at(kind)));
            }
            const auto& tex=sc.textures.at(handle);
            d.binding=BindingKind::resolved;d.texture=handle;
            d.texture_hash=tex.hash;d.texture_record=tex.record;
            d.texture_source=tex.source;d.texture_pack=tex.pack;
            const auto key=kind==7&&wheel?0xc4b4a4f1U:d.material_key_hash;
            const auto material=std::find_if(carrier.draws.begin(),carrier.draws.end(),
                [key](const auto& v){return v.material_key_hash==key&&v.shading.gates[0]!=0;});
            if(material!=carrier.draws.end())d.shading=material->shading;
            // The optional M3 livery has full alpha throughout. In car.efx
            // alpha also weights the reflected color, so the donor's paint
            // overwhelms the blue panels. Keep the original gloss exponent
            // and highlights, with less reflection on front-facing paint.
            if(kind==0&&key==0xd6d6080aU&&d.shading.gates[2]!=0) {
                std::fill_n(d.shading.environment_min,3,.135F);
                std::fill_n(d.shading.environment_range,3,-.10F);
            }
            finish_draw(d,mesh);
            sc.draws.push_back(d);
        }
        place(sc,carrier,mesh);
        sc.meshes.push_back(std::move(mesh));
    }
    if(sc.instances.size()!=22+extra)throw std::runtime_error("incomplete M3 placement");
    return sc;
}

M3Garage inspect_garage(const std::filesystem::path& root,const Visual& visual) noexcept {
    try {
        if(!visual.garages)return {};
        GarageBank bank;
        if(!bank.open(root,*visual.garages)||!bank.complete())return {};
        M3Body mask=0;
        if(visual.standalone_body)optional_body(root,mask);
        return {true,M3Body(mask&7U)};
    }catch(const std::exception&){return {};}
}
}

bool m3_pack_available(const std::filesystem::path& root) noexcept {
    try {
        return inspect_pack(root)!=nullptr;
    }catch(const std::exception&){return false;}
}

M3Addon inspect_m3_addon(const std::filesystem::path& root) noexcept {
    try {
        const auto* visual=inspect_pack(root);
        if(!visual)return {};
        return {true,inspect_garage(root,*visual)};
    }catch(const std::exception&){return {};}
}

M3Garage m3_garage(const std::filesystem::path& root) noexcept {
    return inspect_m3_addon(root).garage;
}

bool prepare_m3_visuals(const std::filesystem::path& root,StockFrame& frame,std::string& error,M3Body choice) {
    try {
        Bytes pack;
        const auto* visual=frame.report.car_type_name==kM3Carrier?read_pack(root,pack):nullptr;
        if(!visual) {
            error="M3 GTR pack missing or changed";return false;
        }
        Reader reader{pack};
        RenderTexture brake_on;
        auto sc=decode(reader,frame.scene,brake_on,root,choice,*visual);
        if(!validate_prepared_scene(sc,error))return false;
        // Keep the shared garage geometry cache immutable. Attach these
        // transforms to a mesh owned by the frame itself.
        const auto owner=frame.car_geometry.meshes.size();
        auto& markers=frame.car_geometry.meshes.emplace_back().markers;
        frame.report.markers.clear();
        for(unsigned i=0;i<6;++i) {
            auto& anchor=markers.emplace_back();
            anchor.name_hash=reader.word();
            std::memcpy(anchor.matrix,reader.take(sizeof(anchor.matrix)),sizeof(anchor.matrix));
            anchor.matrix[12]-=.21F;
            const int slot=i<2?kSlotHeadlight:i<4?kSlotBrakelight:kSlotBody;
            frame.report.markers.push_back({slot,anchor.name_hash,car_marker_role(anchor.name_hash),0,owner,i});
        }
        if(reader.pos!=reader.data.size())throw std::runtime_error("trailing M3 bytes");
        // Anchor each glass damage sector to the actual M3 pane in plan
        // view, rather than retaining the Supra's windshield positions.
        for(const auto& d:sc.draws)if(d.window_slot>=0) {
            frame.report.damage_markers[8+d.window_slot]={
                (d.bounds_min[0]+d.bounds_max[0])*.5F,(d.bounds_min[1]+d.bounds_max[1])*.5F,
                (d.bounds_min[2]+d.bounds_max[2])*.5F};
        }
        if(brake_on.valid)frame.textures.textures.push_back(std::move(brake_on));
        frame.scene=std::move(sc);
        frame.skinned=false;frame.skin_binding.source=kNoHandle;
        error.clear();return true;
    }catch(const std::exception& e){error=e.what();return false;}
}
}
