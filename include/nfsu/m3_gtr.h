#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace nfsu {
struct StockFrame;

inline constexpr char kM3Preset[]="M3GTRCAREERSTART";
inline constexpr char kM3Carrier[]="SUPRA";
inline constexpr std::size_t kM3LegacyVisualBytes=7663220;
inline constexpr std::size_t kM3VisualBytes=7910552;
inline constexpr std::size_t kM3Ps2VisualBytes=2096108;
inline constexpr unsigned kM3BrakeOff=0x051ae6deU,kM3BrakeOn=0x938c73a0U;
inline constexpr std::size_t kM3AudioBytes=305881;
// Independent optional files. The carrier also supplies the fallback audio.
bool m3_pack_available(const std::filesystem::path& root) noexcept;
// Low bits: splitter, diffuser, hood. Upper bits: spoiler index.
using M3Body=std::uint16_t;
inline constexpr M3Body kM3Auto=0xffffU;
// Save v17 and the installed garage bank use the same fixed wing IDs.
// Keep the factory wing at zero and the original UG parts at 61..80.
inline constexpr unsigned kM3RetiredWings=60,kM3Spoilers=20;
inline constexpr unsigned kM3LastWing=kM3RetiredWings+kM3Spoilers;
constexpr M3Body migrate_m3_body(M3Body body) {
    const unsigned wing=body>>3;
    return wing&&wing<=kM3RetiredWings?M3Body(body&7U):body;
}
constexpr bool valid_m3_body(M3Body body) {
    return body==kM3Auto||((body>>3)<=kM3LastWing&&migrate_m3_body(body)==body);
}
struct M3Garage {
    bool available=false;
    M3Body initial=0;
};
// The stock car remains available even if the optional garage fails validation.
struct M3Addon {
    bool available=false;
    M3Garage garage;
};
M3Addon inspect_m3_addon(const std::filesystem::path& root) noexcept;
M3Garage m3_garage(const std::filesystem::path& root) noexcept;
bool prepare_m3_visuals(const std::filesystem::path& root,StockFrame& frame,std::string& error,
                        M3Body choice=kM3Auto);
struct M3VisualSource {
    std::filesystem::path root;
    M3Body body;
    bool bind(StockFrame& frame,std::string& error)const {
        return prepare_m3_visuals(root,frame,error,body);
    }
};
}
