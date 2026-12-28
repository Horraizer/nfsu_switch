#pragma once
#include "nfsu/render.h"
#include <cstdint>
namespace nfsu {
// Projection refreshed from original40DD00.
// #262 diagnostic native-top-level CPU reference. Desktop images use the
// same cached GPU selector, v2 bounded fixture and 1280x720 camera.
// Pose state pins include the restored neutral-first engine feedback branch.
// r90 restores native ordinary-owner grip/policy; pose/image pins refreshed.
// r91 restores complete dt0 rest refresh and native strut bump impulses.
// Pose/image references refreshed; diagnostic input identity is unchanged.
// The Stadium landing clock correction moves the step-6000 pose and images.
// Recording identity, culling and exclusive writer remain unchanged.
// Persisting wheel direction across rest refresh moves the final parked pose.
// Replayed with the current race startup and cached wheel feedback.
// v2 uses production physics. This migration has desktop evidence only;
// prior console evidence belongs to f61380672d48; new GPU acceptance is pending.
inline constexpr const char* kTextureFilterFixtureHash =
    "83B4D2EF5745DCF33B8E28D3C0193B5C1B5E0F59E22D55513234ED2E8B38B268";
struct TextureFilterPoseReference {
    std::uint64_t step;
    const char* sequence;
    const char* steps;
};
inline constexpr TextureFilterPoseReference kTextureFilterPoseReferences[] = {
    {180, "42F9A8ACEF17FF930F49ECF2FC4E1686A68AB0274E30BE8D7BD623517E9BA66C", "1711D551A3A18D28C5376A1C8B48A215D1DB5D9858BCACB3C74620029833F5E3"},
    {600, "FF92E31AE404EA51058232B6BBF0928080C90F8998290E9487A85D84FF951767", "3F9AFE6953D2BABCEB42110AACD670F68FD3B35BB5D98B347FDF42D52D0FCB91"},
    {6000, "3C738171FEE0FEF9A612A4323B8BADA0E8FEB97AC362758048CB983CFCD255EC", "ACDCC5F125AFCEC18DFAE399FDB23D7973AA47152C273B08E59C3532F7A7A6C2"},
};
struct TextureFilterReference {
    std::uint64_t step;
    TextureFilterMode filter;
    bool shaded;
    const char* sha256;
};
inline constexpr TextureFilterReference kTextureFilterReferences[] = {
    // Original ordinary-world RGB correction; input and pose references retained.
    // The six shaded rows re-pinned for the installed-BASE_PAINT material
    // correction (review F2): the painted car shades with its own installed
    // GLOSS_L1_COLOR08 material instead of the swatch surrogate.

    {180, TextureFilterMode::legacy, false, "4D34A24208E34C2F61F9F2545EE138C1AED6D52837585CB5A024780BE0DE093E"},
    {180, TextureFilterMode::linear, false, "146065848FF3D15D91E8DD710462F9A9785B42A64476262C5C91301A4E79B87D"},
    {180, TextureFilterMode::legacy, true, "FB1795D6C72D91D56066378367EDA2228E02A93B3A3AB6BF56AF54969FB540DC"},
    {180, TextureFilterMode::linear, true, "9884EC8A92775E298CAF035C047D12EBE56A267CE5149AD207586357587D4BE6"},
    {600, TextureFilterMode::legacy, false, "8B99BC720034B4EF1624775A2EED2EC6C77869281806DFC49AABE5CC02605FBC"},
    {600, TextureFilterMode::linear, false, "E67135BED64333D67ED9669C5BED7A62F760D3C60F5EB6ACD9A5C0634E09722F"},
    {600, TextureFilterMode::legacy, true, "8A654515BF043F85B68AEEB2056E10BE36E7FDA37CF05D7DEF65ACED9D3E66C3"},
    {600, TextureFilterMode::linear, true, "EB457F6BF23963BDB6044DA3206F566F7670A03435D280DDD0553272085899D1"},
    {6000, TextureFilterMode::legacy, false, "38DB7CFD9D649C51BFC7F3E782041E26BF6C785842D11E8E8B1F9BD4C38CEE9E"},
    {6000, TextureFilterMode::linear, false, "6BFE0A78327FEC9E01BFABF496F723E3D28CD6CFAF612A74B0676505C97F1CD6"},
    {6000, TextureFilterMode::legacy, true, "B7844C642C66D247498D5453EC03C6A38D8A8AB5AD8169D38A346F3BB88B0E8D"},
    {6000, TextureFilterMode::linear, true, "1A50E2188750F61ED759A7941E2FAAE8093FFF8419D3FD1740215A6A893B157C"},
};
}
