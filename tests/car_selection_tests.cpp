// Camera-only pins refreshed after native chase surge recovery.
// Full stock/upgraded replays retain all noncamera states and physics.
// Native camera fixtures remain the independent behavior oracle.
// Data-driven car selection over the retail car type table (issue #315).
//
// Without a retail root this runs the unit half: what resolve_car_assets
// derives and refuses on a hand-built table, and the reader's misuse guard.
// With a retail root (argv[1], passed by the nfsu_car_selection_retail
// check) it runs the whole playable inventory through the real reader,
// preparation, skin, render and encoding paths the applications use, plus
// the per-car handling record and a bounded deterministic drive of every
// racer and of the Switch race's own load path.
//
// Nothing writes under the retail root; every output the test produces is a
// hash printed on stdout.

#include "nfsu/arg_path.h"
#include "nfsu/car_assets.h"
#include "nfsu/car_shadow.h"
#include "nfsu/part_placement.h"
#include "nfsu/platform.h"
#include "nfsu/race_gpu_scene.h"
#include "nfsu/race_run.h"
#include "nfsu/race_session.h"
#include "nfsu/race_setup.h"
#include "nfsu/stock_frame.h"
#include "nfsu/stock_view.h"
#include "nfsu/texture.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "nfsu/posix_file_system.h"

using namespace nfsu;

namespace {

void require(bool pass, const std::string& label) {
    if (!pass) throw std::runtime_error("FAIL: " + label);
}

// Field-by-field placement comparison: the aggregates carry no operator==.
bool same_placements(const std::array<PartPlacement, kCullableCarPartCount>& a,
                     const std::array<PartPlacement, kCullableCarPartCount>& b) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].position[0] != b[i].position[0] || a[i].position[1] != b[i].position[1] ||
            a[i].position[2] != b[i].position[2] || a[i].source != b[i].source ||
            a[i].index_space != b[i].index_space || a[i].sources != b[i].sources ||
            a[i].source_count != b[i].source_count ||
            a[i].degenerate_plane != b[i].degenerate_plane) {
            return false;
        }
    }
    return true;
}

// The retail roster of the pinned installation, in car type record order.
// This is a pin of the installed table, not an assumption: the test derives
// the list from GLOBALB.BUN and compares it with these names.
const char* const kRetailPlayables[20] = {
    "GOLF",    "FOCUS",   "MIATA",     "NEON",    "CIVIC",
    "PEUGOT",  "CELICA",  "ECLIPSE",   "RX7",     "SUPRA",
    "S2000",   "RSX",     "IMPREZA",   "LANCER",  "INTEGRA",
    "TIBURON", "350Z",    "SENTRA",    "240SX",   "SKYLINE"};

// The painted stock frame of every racer through the per-car paths at the
// stock view's default camera, and the 1200-step proving-ground drive of its
// own handling record. Pinned at issue #315's base for the retail
// installation the fixture verifies; a change that moves any one of them
// fails its row. The 240SX frame row is kStock240sxPaintedFrameSha256 and is
// additionally compared with that constant below.
//
// Round 3 re-pinned fourteen frame rows (FOCUS, MIATA, CIVIC, PEUGOT,
// CELICA, ECLIPSE, RX7, SUPRA, S2000, RSX, IMPREZA, LANCER, INTEGRA, 350Z):
// their lamp and window material groups had drawn the diagnostic checker
// since the first pin, and the runtime lamp/window name resolution
// (alias_stock_lamp_textures, alias_stock_window_textures) now binds their
// real textures. The six cars whose packs ship position-name lamp records -
// GOLF, NEON, TIBURON, SENTRA, 240SX, SKYLINE - and every drive row are
// byte-identical to the first pin. Round 4 re-pinned CELICA and 350Z again:
// their second-layer windows bind WINDOW2, not WINDOW (review F1), so only
// those two frames moved; the other eighteen are byte-identical to round 3.
const char* const kRetailFramePins[20] = {
    "F4C738D2B16CF8CBF5181E365F65B3A35E7D0337DE73CB88F8EF30B7AFE59662",
    "92B8126EB642568E04617716B0DB3CB507A3894825BA3459B82F2C7A3EA7C116",
    "D15B9A06E996C47ABB42C684C7902B6E255B2D41EBFC97EA9459D0E64E8432F6",
    "B8061D6ECA6DE4D9C65A09BCD3FDBD2AF51FCACABF6A98C7E3ABDBBD66E74298",
    "312B2E76B682552246873296EBF4AD261A0BC5ED2BCDBB19353354A460726505",
    "5DE80AC1449E02FA0C0B61CD4245762494392A54CC983B0509C06BB7B4EC6000",
    "F2B4DE7423EFC47EA469D2CCDE040435C041C4E789DBAD5EC22E8D1B8D0F00DC",
    "8C118F9E4E0524FAFC953CAB7EAD3F30629E10FA17A97F5FEBAB46FBA2BF36A8",
    "C0F448FE49177DAB40C2276AC1732C7D4D71728EBC418319F3B788559857E98E",
    "D314454E7798C0213BA8B9FB2C610444D9882E872F8356D038C05B4ABA182719",
    "77CDA357E2CAC9A6DD6E974FA029072898155A4816AF6D3FE8DBF7533539C87B",
    "EBCF446179ECAF892D27B5277E360AC1947C62B9C46F77126A7D3F9E38E1D31C",
    "A37D02400A4C792D0D544027AA0A78B1C57E1A7B125D4B7349EDDD36CE630D1E",
    "4751348EB370C203B85B1CA3C55D1510ED805C0D938C08C33EAE3610D8F56AC9",
    "DA6E8B35C5AE19E36FB82840F715DAD860CBAB0D72D5725819802459A49CA044",
    "EC87D3B06B069711AE16A6157F829CB2BD38FEA7203BF022A686F8F66CAA4B9A",
    "A4668A88D4FA1FC20B87E063339E820A022027486AD1930A0A44B65E37E93C25",
    "BA13A3AAC3648C4C919E3E1C0F593BFF96E9763603E07B9017E740A7719EBE8A",
    "85FA7670CCBFBA417ACFD989346F4857DD58C2FD32756AFC2BA6CCF9C5AB736C",
    "78E101AED1CC0F62602A67020501AD61BF29C4B094F7ABE05A8B8A14D7E97B76",
};

// Portable selector1 regression drives; original operation oracles remain separate.
// Front-drive states include479C30 with the published actor motion epoch.
// Shared race-clock correction: RX7, S2000 and350Z reach the limiter here.
// Original46CC5E/46CC8C read73AD34, held across substeps, not component age.
// A wrapped legacy-clock run reproduces all three previous drive hashes;
// current calls match original46CA90 through its cutoff portion (stopping
// before downstream sound46CCC0). See the root powertrain/traffic checkpoint.
const char* const kRetailDrivePins[20] = {
    "EBA378C37F3D35AFE81D2363EFED2C664A964E20DB25F44B9A9F7D1CD88B62DF",
    "1758A48898A6C6B84FB90E4256952E760841E187973524BC7C16D743D37D3B77",
    "2307C448F7E73634DED135BAF336F607ADB7FA03EC5F6D6A28A38D1127838985",
    "47288AC801F54DC1EA4D7F0EF5B3E0826D5AC934795C622BBC5CFAC864C2926E",
    "BD116B44DDDFF1F8F1D73D775C58F781F520A4BAE59CDC19C01DC215729F9D44",
    "EDEA4791557162AA475140AD6ABDA8713AA66B24131273191B0AE007CCB658CA",
    "8F3BE06BA0E607204F51B3261475030E8E79E3157110C2BDC4EF57D3F0334CE4",
    "A3B545809F8568731CD91AEEED002C677B130E9133DA4470C5EABBF68402975E",
    "4C539F9DB9B005AFB180E7B087066C929B8FCAE3A397C87570A3578F832B2E4B",
    "8B56601B4C5D4A3B37BB5A43F825ACF782BCC542BEB444D3B0297DDA9CAA5FB8",
    "FAB2B3AC255A357B38283899B60A8C1855B11FD8E67C5BBB936634BE550B988A",
    "8394AC41D77D636BB7305344C4063F9897358E18E3571F170815C4989B0182EC",
    "3F0F2A746EA883C8A718103DD268AAF3E01DF9FA7B388F323195255010B8669A",
    "3AE18A09FBA0506B5672A5F79E550D77EF7F7DF8A16816DDB010085C97BC87B6",
    "058BDE415BEB575CD278FB2D364B1AD0D646C221B0DCF53BDD2CC2B44AB0D622",
    "025AC9F2E900BA17EED0A54AB4A064E9A6ED7D0A0CD5AD692B5F52E3A431F1B3",
    "2B682C895F1629524A66607A9C86ED9A1E441BCFEFB1724B232CEAAA00710D2E",
    "4F0907C67B45A7F6F6BC42E3F5D687663DE83D6E660DB2991D22F4277FCC4755",
    "7AF7D2A17D1ABB91818D09558E6254A6DDE6C7BB13754037076EBBA238698E8B",
    "B96149404B6D2B34F5A0374AE39CA8B5EE4F06F8CDF8FE166DD3AF4EBDB106B9",
};

// The prologue car on the default event 1 course. This hashes step lines,
// including residency, rather than the flat proving-ground drive above.
constexpr const char* kIntegraRaceSequence =
    "EA3C80FE228CE97E9E5FC4F45B604C2B78B4CBAA2B69E4AC1BB22B576B4F3B6D";

// ---------------------------------------------------------------------------
// The unit half
// ---------------------------------------------------------------------------

// A minimal valid table for the unit half: three records, one per class.
CarTypeTable unit_table() {
    CarTypeTable table;
    table.valid = true;
    const auto make = [&](std::size_t index, const std::string& name,
                          const std::string& geometry, std::uint32_t cls) {
        CarTypeRecord record;
        record.index = index;
        record.offset = 100 + index * 0xC90;
        record.name = name;
        record.lookup_name = name;
        record.geometry_path = geometry;
        record.compressed_path = geometry;
        record.brand_name = "UNIT";
        record.class_id = cls;
        table.records.push_back(record);
    };
    make(0, "CARA", "CARS\\CARA\\GEOMETRY.BIN", 0);
    make(1, "CARB", "CARS\\CARB\\GEOMETRY.BIN", 0);
    make(2, "VAN", "CARS\\VAN\\GEOMETRY.BIN", 2);
    return table;
}

void unit_checks() {
    const CarTypeTable table = unit_table();

    // What a playable car resolves to: the record's directory with the
    // installation's spelling, one path per pack.
    CarAssets car;
    std::string error;
    require(resolve_car_assets(table, "CARA", car, error), "unit resolve CARA: " + error);
    require(car.car_type_name == "CARA" && car.car_type == 0 && car.class_id == 0,
            "unit resolve identity");
    require(car.car_type_hash == bin_hash("CARA"), "unit resolve hash");
    require(car.geometry_path == "Cars/CARA/GEOMETRY.BIN" &&
            car.textures_path == "Cars/CARA/TEXTURES.BIN" &&
            car.vinyls_path == "Cars/CARA/VINYLS.BIN",
            "unit resolve paths: " + car.geometry_path);

    // A traffic-only record is refused with its class named, not resolved.
    CarAssets traffic;
    require(!resolve_car_assets(table, "VAN", traffic, error), "unit traffic resolved");
    require(error.find("class 2") != std::string::npos,
            "unit traffic refusal names the class: " + error);

    // An unknown name lists the playable cars.
    CarAssets absent;
    require(!resolve_car_assets(table, "MISSING", absent, error), "unit unknown resolved");
    require(error.find("CARA") != std::string::npos && error.find("CARB") != std::string::npos &&
            error.find("VAN") == std::string::npos,
            "unit unknown refusal lists playables only: " + error);

    // An invalid table refuses everything.
    CarTypeTable broken = unit_table();
    broken.valid = false;
    require(!resolve_car_assets(broken, "CARA", car, error), "unit invalid table resolved");

    // The playable list, in record order, playables only.
    const std::vector<std::string> names = playable_car_names(table);
    require(names.size() == 2 && names[0] == "CARA" && names[1] == "CARB",
            "unit playable list");
    require(playable_car_names(broken).empty(), "unit playable list of invalid table");

    // The tuned preset rule: the 240SX's own part set dresses the 240SX.
    CarAssets baseline = car;
    baseline.car_type_name = "240SX";
    require(tuned_preset_available_for(baseline), "tuned preset available for 240SX");
    require(!tuned_preset_available_for(car), "tuned preset refused for another car");

    // The reader refuses an unresolved selection without touching the inputs.
    StockFrameInputs inputs;
    require(!read_car_frame_inputs(std::filesystem::path("."), CarAssets{}, inputs, false,
                                   error) &&
            error.find("resolve_car_assets") != std::string::npos &&
            inputs.files[0].path.empty(),
            "unit reader misuse guard: " + error);

    // The window slot layers keep their original distinction (round 4 F1):
    // the six first-layer names rewrite to WINDOW and the six second-layer
    // names to WINDOW2, the two undamaged entries of the tables at
    // 0x006F1B48 and 0x006F1B58.
    {
        GeometryReport windows;
        Mesh mesh;
        mesh.name = "UNIT_WINDOWS_A";
        mesh.texture_hashes = {0x7B220DDFU, 0x1B0763A0U, 0xE7E4EF49U, 0x4CDEBFCAU,
                               0x60F8B13CU, 0x0AB88F5DU, 0x90E09671U, 0x13EE21F2U,
                               0xD689A31BU, 0xB8F3415CU, 0x2433DF4EU, 0xF95D432FU,
                               0x834B8017U, 0xECBB8329U};
        windows.meshes.push_back(mesh);
        alias_stock_window_textures(windows);
        const std::array<std::uint32_t, 14> expected = {
            0x834B8017U, 0x834B8017U, 0x834B8017U, 0x834B8017U, 0x834B8017U,
            0x834B8017U, 0xECBB8329U, 0xECBB8329U, 0xECBB8329U, 0xECBB8329U,
            0xECBB8329U, 0xECBB8329U, 0x834B8017U, 0xECBB8329U};
        require(windows.meshes[0].texture_hashes.size() == expected.size() &&
                    std::equal(expected.begin(), expected.end(),
                               windows.meshes[0].texture_hashes.begin()),
                "window slot layers: first six to WINDOW, second six to WINDOW2");
    }
}

// ---------------------------------------------------------------------------
// The retail half
// ---------------------------------------------------------------------------

// One rendered car: read, prepare the painted stock frame exactly as the
// applications do, render through the stock view at the default camera and
// encode. The hash is the TGA's SHA-256, the same number the applications
// print.
struct CarFrameResult {
    std::string tga_sha256;
    std::string slots_line;
    std::array<PartPlacement, kCullableCarPartCount> placements{};
    std::size_t drawn = 0;
    std::size_t fell_back = 0;
    std::size_t instances = 0;
    std::size_t unresolved_draws = 0;
    std::size_t window2_draws = 0;
    std::size_t lamp_texture_aliases = 0;
    bool inputs_ok = false;
};

CarFrameResult render_car(const std::filesystem::path& root, const CarAssets& car,
                          bool painted = true) {
    StockFrameInputs inputs;
    std::string error;
    require(read_car_frame_inputs(root, car, inputs, false, error), "read: " + error);
    require(inputs.all_read(), "inputs read: " + inputs.read_error(root));
    StockFrame frame;
    const StockFrameSkin skin = painted ? stock_car_skin(car.car_type_name)
                                        : StockFrameSkin{};
    require(prepare_stock_frame(inputs, stock_car_request(car.car_type_name), skin, frame,
                                error),
            "prepare " + car.car_type_name + ": " + error);
    StockView view;
    require(view.start(frame.scene, error), "view " + car.car_type_name + ": " + error);
    require(view.render(frame.frame, frame.stats, error),
            "render " + car.car_type_name + ": " + error);
    StockFrameImage image;
    require(encode_stock_frame(frame.frame, image, error),
            "encode " + car.car_type_name + ": " + error);
    CarFrameResult result;
    result.tga_sha256 = sha256_hex(image.sha256);
    result.slots_line = stock_frame_slots_line(frame.report);
    result.placements = frame.report.placements;
    result.drawn = frame.report.drawn;
    result.fell_back = frame.report.fell_back;
    result.instances = frame.report.instances;
    result.inputs_ok = frame.inputs_ok;
    result.lamp_texture_aliases = frame.lamp_texture_aliases;
    // The reviewer's own probe turned into a gate (issue #315 round 3): a
    // drawable material group with no resolved texture draws the diagnostic
    // checker, and no stock car may ship one. Round 4 also proves WHICH
    // texture the second-layer windows bind: WINDOW2, the undamaged second
    // table entry, for the two cars that reference those slot names.
    for (const PreparedDraw& draw : frame.scene.draws) {
        if (draw.drawable && draw.index_count && draw.texture == kNoHandle) {
            ++result.unresolved_draws;
        }
        if (draw.drawable && draw.index_count && draw.texture_hash == 0xECBB8329U) {
            ++result.window2_draws;
        }
    }
    // The shadow of the selected car, from its own pack.
    CarShadowAsset shadow;
    require(prepare_car_shadow(car.car_type_name, inputs, frame.car_pack, shadow, error),
            "shadow " + car.car_type_name + ": " + error);
    require(shadow.texture_name == car.car_type_name + "_SHADOWIG" &&
            shadow.texture.hash == bin_hash(car.car_type_name + "_SHADOWIG"),
            "shadow texture identity " + car.car_type_name);
    return result;
}

// A bounded deterministic drive of one car's own handling record over the
// proving ground, as the performance-levels test drives the 240SX.
std::string drive_car(const VehicleSpec& spec) {
    std::string error;
    VehicleTrackCourse course;
    require(build_vehicle_proving_ground(course, error), error);
    RaceSession session(course, spec);
    require(session.start(error), "drive session: " + error);
    Sha256 hash;
    for (unsigned tick = 0; tick < 1200; ++tick) {
        const auto pad = race_input_frame(
            {1, tick < 180 ? 0U : gamepad_button_bit(GamepadButton::trigger_right), 0}, tick);
        require(session.advance(pad, error), "drive step: " + error);
        const auto record = session.record();
        hash.update(record.data(), record.size());
    }
    return sha256_hex(hash.finish());
}

void retail_checks(const std::filesystem::path& root) {
    const std::filesystem::path global = root / "Global/GLOBALB.BUN";
    std::string error;

    // The roster pin: the table's playable class, in record order.
    const CarTypeTable table = load_car_type_table(global);
    require(table.ok(), "retail car type table");
    const std::vector<std::string> names = playable_car_names(table);
    require(names.size() == 20, "the playable roster holds 20 cars, not " +
                                    std::to_string(names.size()));
    for (std::size_t i = 0; i < names.size(); ++i) {
        require(names[i] == kRetailPlayables[i],
                "playable " + std::to_string(i) + " is " + names[i] + ", pinned " +
                    kRetailPlayables[i]);
    }

    // Every racer resolves, reads, prepares, renders and encodes through the
    // real paths, with its own shadow, against its pinned frame and drive,
    // and no two cars produce the same frame: a car that silently rendered
    // another car's data would collide.
    std::map<std::string, CarFrameResult> frames;
    std::map<std::string, std::string> drive_pins;
    for (std::size_t row = 0; row < names.size(); ++row) {
        const std::string& name = names[row];
        CarAssets car;
        require(load_car_assets(global, name, car, error),
                "resolve " + name + ": " + error);
        require(car.geometry_path == "Cars/" + name + "/GEOMETRY.BIN" &&
                car.textures_path == "Cars/" + name + "/TEXTURES.BIN" &&
                car.vinyls_path == "Cars/" + name + "/VINYLS.BIN",
                "paths of " + name + ": " + car.geometry_path);
        const CarFrameResult rendered = render_car(root, car);
        require(rendered.drawn >= 20, name + " drew " + std::to_string(rendered.drawn) +
                                           " slots");
        require(rendered.instances > 0, name + " drew no instances");
        require(rendered.unresolved_draws == 0,
                name + " has " + std::to_string(rendered.unresolved_draws) +
                    " drawable material groups with no texture (checker)");
        frames.emplace(name, rendered);
        std::cout << "car-frame " << name << " drawn " << rendered.drawn << " fallback "
                  << rendered.fell_back << " instances " << rendered.instances
                  << " lamp-aliases " << rendered.lamp_texture_aliases
                  << " unresolved " << rendered.unresolved_draws
                  << " sha256 " << rendered.tga_sha256 << '\n';

        // The handling record of the same car: its own decode, its own drive,
        // against its pin.
        VehicleSpec spec;
        require(load_race_vehicle_spec(global, name, {}, spec, error),
                "spec " + name + ": " + error);
        const VehicleModel model(spec);
        require(model.valid(), "vehicle model " + name + ": " + model.error());
        const std::string drive = drive_car(spec);
        drive_pins.emplace(name, drive);
        std::cout << "car-drive " << name << " sha256 " << drive << '\n';
    }

    // Pin checks after the whole inventory ran, so one failing row does not
    // hide the others.
    for (std::size_t row = 0; row < names.size(); ++row) {
        require(frames[names[row]].tga_sha256 == kRetailFramePins[row],
                "the painted frame pin of " + names[row] +
                    " moved: " + frames[names[row]].tga_sha256);
        require(drive_pins[names[row]] == kRetailDrivePins[row],
                "the proving-ground drive pin of " + names[row] +
                    " moved: " + drive_pins[names[row]]);
    }
    // The presence guard: cars whose packs ship position-name lamp records
    // - the pinned 240SX among them - must pass through the runtime lamp
    // resolution untouched, and the reviewer's three must use it.
    require(frames["240SX"].lamp_texture_aliases == 0,
            "the 240SX lamp resolution rewrote in-pack position records");
    for (const char* name : {"CELICA", "SUPRA", "ECLIPSE"}) {
        require(frames[name].lamp_texture_aliases > 0,
                std::string(name) + " did not resolve its lamp state records");
    }
    // The second-layer window binding (round 4 F1): the 350Z and CELICA
    // base meshes reference the second-group slot names, so their second
    // window layer draws WINDOW2 - the undamaged entry of the table at
    // 0x006F1B58 - and never WINDOW.
    for (const char* name : {"CELICA", "350Z"}) {
        require(frames[name].window2_draws > 0,
                std::string(name) + " bound no second-layer WINDOW2 texture");
    }

    // The baseline car is unchanged by the selection layer: the painted 240SX
    // through the per-car reader is the pinned desktop frame.
    const auto baseline = frames.find("240SX");
    require(baseline != frames.end() &&
            baseline->second.tga_sha256 == kStock240sxPaintedFrameSha256,
            "the per-car 240SX painted frame is the pinned one");
    // Four documented cars carry geometry the parser reports issues for; the
    // stock scenes still prepare (docs/CAR_SCENE.md). Their inputs_ok is
    // false and that is recorded, not hidden.
    for (const char* const name : {"CIVIC", "ECLIPSE", "SUPRA", "TIBURON"}) {
        const auto row = frames.find(name);
        require(row != frames.end() && !row->second.inputs_ok,
                std::string(name) + " reports its documented geometry issues");
    }
    // Every frame distinct: no car drew another car's data.
    for (const auto& [name, result] : frames) {
        for (const auto& [other, other_result] : frames) {
            if (name < other) {
                require(result.tga_sha256 != other_result.tga_sha256,
                        name + " and " + other + " rendered the same frame");
                require(drive_pins[name] != drive_pins[other],
                        name + " and " + other + " drove the same replay");
            }
        }
    }

    // The event0 pair the issue prioritizes, with materially different data.
    require(drive_pins["INTEGRA"] != drive_pins["SUPRA"], "event0 pair drives apart");
    require(!same_placements(frames["INTEGRA"].placements, frames["SUPRA"].placements),
            "event0 pair places wheels apart");

    // A/B/A: load INTEGRA, then SUPRA, then INTEGRA again in one process.
    // The first and third frames and placements are identical, and the
    // middle load left nothing behind: no cache, no residual selection.
    CarAssets integra, supra;
    require(load_car_assets(global, "INTEGRA", integra, error), error);
    require(load_car_assets(global, "SUPRA", supra, error), error);
    const CarFrameResult a1 = render_car(root, integra);
    const CarFrameResult b = render_car(root, supra);
    const CarFrameResult a2 = render_car(root, integra);
    require(a1.tga_sha256 == a2.tga_sha256 && same_placements(a1.placements, a2.placements),
            "A/B/A: INTEGRA differs from itself after SUPRA");
    require(a1.tga_sha256 != b.tga_sha256, "A/B/A: INTEGRA and SUPRA agree");
    require(a1.tga_sha256 == frames["INTEGRA"].tga_sha256,
            "A/B/A: the reloaded INTEGRA differs from the inventory pass");
    VehicleSpec integra_spec;
    require(load_race_vehicle_spec(global, "INTEGRA", {}, integra_spec, error), error);
    require(drive_car(integra_spec) == drive_pins["INTEGRA"],
            "the INTEGRA drive is deterministic");

    // A pack that is not there fails with the per-car path named, never by
    // reading another car's directory. The reader returns all_read(), and
    // every file it could not read is in the inputs' own report.
    CarAssets moved = integra;
    moved.geometry_path = "Cars/INTEGRA_X/GEOMETRY.BIN";
    StockFrameInputs inputs;
    const bool moved_read = read_car_frame_inputs(root, moved, inputs, false, error);
    require(error.empty(), "a file problem is not a caller-misuse error: " + error);
    require(!moved_read && !inputs.all_read(), "a moved geometry path still read");
    const std::string missing = inputs.read_error(root);
    require(missing.find("Cars/INTEGRA_X/GEOMETRY.BIN") != std::string::npos,
            "the missing pack is named: " + missing);

    // The application boundary (review F1 of the first round): the Switch
    // race's own load must surface the named missing pack - or the refusal
    // sentence - in the error it returns, never an empty message.
    {
        RaceGpuScene missing_scene;
        require(!missing_scene.load(posix_file_system(), root, error, nullptr, nullptr,
                                    false, false, false, &moved),
                "a scene with a missing pack loaded");
        require(!error.empty() &&
                error.find("Cars/INTEGRA_X/GEOMETRY.BIN") != std::string::npos,
                "the application names the missing pack: '" + error + "'");
        RaceGpuScene unresolved_scene;
        const CarAssets unresolved;
        require(!unresolved_scene.load(posix_file_system(), root, error, nullptr, nullptr,
                                       false, false, false, &unresolved),
                "a scene with an unresolved selection loaded");
        require(error.find("resolve_car_assets") != std::string::npos,
                "the application preserves the resolver refusal: '" + error + "'");
    }

    // The tuned reader route of another car reads its own vinyls.
    CarAssets celica;
    require(load_car_assets(global, "CELICA", celica, error), error);
    StockFrameInputs tuned_inputs;
    require(read_car_frame_inputs(root, celica, tuned_inputs, true, error), error);
    require(tuned_inputs.all_read(), "tuned inputs: " + tuned_inputs.read_error(root));
    require(tuned_inputs.vinyls.path == "Cars/CELICA/VINYLS.BIN" &&
            tuned_inputs.wheel_geometry.path == "Cars/WHEELS/GEOMETRY.BIN",
            "tuned extras name the car's own vinyls and the shared wheels");

    // The Switch race's own load path, with the event0 player car selected:
    // the scene builds its car from the per-car selection and the run decodes
    // the same car's handling record.
    RaceGpuScene scene;
    require(scene.load(posix_file_system(), root, error, nullptr, nullptr, false, false,
                       false, &integra),
            "switch race scene with INTEGRA: " + error);
    // Compare like-for-like steps, inputs and track. A full-length 240SX
    // sequence digest has different framing and cannot serve as this control.
    const auto sample = [&](const std::string& car) {
        RaceRun race;
        require(race.set_car(car, error), error);
        require(race.prepare_metadata(root, error), error);
        require(!race.set_car("SUPRA", error) &&
                error == "car selection must precede metadata/start",
                "a prepared run refused a new car");
        require(race.start(root, scene.track(), error), "race start " + car + ": " + error);
        Sha256 sequence;
        for (unsigned tick = 0; tick < 900; ++tick) {
            const auto pad = race_input_frame(
                {1, tick < 180 ? 0U : gamepad_button_bit(GamepadButton::trigger_right), 0}, tick);
            require(race.simulate(pad, error) && race.commit(error), "race step: " + error);
            const auto& line = race.step_line();
            sequence.update(line.data(), line.size());
        }
        const std::string digest = sha256_hex(sequence.finish());
        std::cout << "car-race-sequence " << car << " sha256 " << digest << '\n';
        require(race.car() == car && race.event_number() == 1 &&
                race.session().timing().step == 900 && race.session().telemetry().resets == 0,
                car + " completed the default course sample without resets");
        require(digest == race.steps_hash(), "all " + car + " replay steps were accumulated");
        if (car == "INTEGRA") {
            require(digest != std::string(kEvent1SequenceHash),
                    "the selected car differs from the full event1 replay");
            require(digest == kIntegraRaceSequence, "the INTEGRA race sequence pin moved: " + digest);
            require(!race.matches_event1_replay(),
                    "a non-240SX car does not claim the event1 replay pin");
        }
        const auto& pos = race.session().car().position;
        return std::make_pair(digest, std::make_pair(pos.x, pos.y));
    };
    const auto selected = sample("INTEGRA");
    const auto control = sample("240SX");
    require(selected.first != control.first && selected.second != control.second,
            "the INTEGRA and 240SX have distinct step records and final positions");
    std::cout << "car-payload INTEGRA " << scene.car_bytes() << '\n';

    // The heaviest stock input set of the roster (S2000's geometry is the
    // largest) through the same load, for the one-car side of the budget
    // discussion. The load itself refuses a car that does not fit the
    // persistent payload plan, so its success is the budget check.
    CarAssets heaviest;
    require(load_car_assets(global, "S2000", heaviest, error), error);
    RaceGpuScene heavy_scene;
    require(heavy_scene.load(posix_file_system(), root, error, nullptr, nullptr, false,
                             false, false, &heaviest),
            "switch race scene with S2000: " + error);
    std::cout << "car-payload S2000 " << heavy_scene.car_bytes() << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::string error;
        require(check_arguments(argc, argv, 1, error), error);
        unit_checks();
        if (argc == 2) {
            retail_checks(argument_path(argv[1]));
        } else {
            require(argc == 1, "unexpected arguments");
        }
        std::cout << "car selection tests: 0 failures\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
