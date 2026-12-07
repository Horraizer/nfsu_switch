#pragma once
#include "nfsu/drive_controls.h"
#include <switch.h>
#include <algorithm>
#include <cstring>

constexpr u32 kRacePadStyles = HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadGc;

enum class PedalMode { native, solo };
enum class PedalSource { digital, gamecube, dualsense };

// Xbox 014C00 gates travel, 131140 publishes an integer event byte and
// 066A00 applies the second throttle curve only while the gearbox is neutral.
// Convert at gameplay delivery so the tester still displays physical travel
// and recorded inputs already contain the values consumed by the simulation.
inline void apply_xbox_pedals(nfsu::GamepadState& state, PedalSource source, bool neutral) noexcept {
    if (source != PedalSource::dualsense || !state.has_trigger_pressure) return;
    for (unsigned side = 0; side < 2; ++side) {
        const unsigned raw = (state.trigger_pressure[side] * 255U + nfsu::kAxisMax / 2) / nfsu::kAxisMax;
        unsigned level = 0;
        if (raw > 160) level = 128 + (raw - 160) * 127 / 95;
        else if (raw >= 96) level = 128;
        else if (raw > 30) level = raw * 128 / 96;
        double value = level / 255.0;
        if (side == 1 && neutral) value = nfsu::drive_retail_throttle_curve(value);
        state.trigger_pressure[side] = static_cast<u16>(value * nfsu::kAxisMax + 0.5);
    }
}

class MissionControlPedals {
    Service service_{};
    u64 retry_at_ = 0;
    bool incompatible_ = false;

public:
    ~MissionControlPedals() { serviceClose(&service_); }

    bool read(nfsu::GamepadState& state) noexcept {
        const u64 now = armGetSystemTick();
        if (incompatible_ || now < retry_at_) return false;
        if (!serviceIsActive(&service_)) {
            retry_at_ = now + armNsToTicks(3000000000ULL);
            // GetService can wait for an unregistered service. Query Atmosphere's
            // service manager first. MissionControl requires Atmosphere.
            const auto name = smEncodeName("mc");
            u8 present = 0;
            if ((!hosversionIsAtmosphere() && !hosversionAtLeast(12,0,0)) ||
                R_FAILED(tipcDispatchInOut(smGetServiceSessionTipc(), 65100, name, present)) ||
                !present || R_FAILED(smGetService(&service_, "mc"))) return false;

            // Command 1 is shared with stock MissionControl. Command 8 is
            // specific to the dualsense-triggers fork shipped with DualsenseFX.
            char version[64]{};
            const Result rc = serviceDispatchOut(&service_, 1, version);
            version[sizeof(version) - 1] = '\0';
            if (R_FAILED(rc) || !std::strstr(version, "-dualsense-triggers-")) {
                incompatible_ = R_SUCCEEDED(rc);
                serviceClose(&service_);
                return false;
            }
        }
        struct { u8 left, right, valid, reserved; } raw{};
        static_assert(sizeof(raw) == 4);
        if (R_FAILED(serviceDispatchOut(&service_, 8, raw))) {
            serviceClose(&service_);
            retry_at_ = now + armNsToTicks(3000000000ULL);
            return false;
        }
        if (!raw.valid) {
            retry_at_ = now + armNsToTicks(200000000ULL);
            return false;
        }
        retry_at_ = 0;
        state.trigger_pressure[0] = (raw.left * nfsu::kAxisMax + 127U) / 255U;
        state.trigger_pressure[1] = (raw.right * nfsu::kAxisMax + 127U) / 255U;
        return true;
    }
};

inline PedalSource sample_race_pedals(nfsu::GamepadState& state, const PadState& pad,
                                      PedalMode mode = PedalMode::native) noexcept {
    const auto styles = padGetStyleSet(&pad);
    state.has_trigger_pressure = false;
    state.trigger_pressure[0] = state.trigger_pressure[1] = 0;
    PedalSource source;
    if (styles & HidNpadStyleTag_NpadGc) {
        source = PedalSource::gamecube;
        for (unsigned side = 0; side < 2; ++side) {
            state.trigger_pressure[side] = static_cast<u16>(
                std::min<u32>(padGetGcTriggerPos(&pad, side), nfsu::kAxisMax));
        }
    } else {
        // mc command 8 returns the first DualSense, without an Npad ID.
        if (mode != PedalMode::solo || !(styles & HidNpadStyleTag_NpadFullKey) ||
            pad.active_id_mask != 1) return PedalSource::digital;
        for (int id = HidNpadIdType_No2; id <= HidNpadIdType_No8; ++id)
            if (hidGetNpadStyleSet(static_cast<HidNpadIdType>(id))) return PedalSource::digital;
        static MissionControlPedals mc;
        if (!mc.read(state)) return PedalSource::digital;
        source = PedalSource::dualsense;
    }
    state.has_trigger_pressure = true;
    // Player one can merge a wired pad and attached Joy-Con. Preserve a
    // digital pedal on the handheld without treating a GC click as full travel.
    if (padIsHandheld(&pad)) {
        HidNpadHandheldState handheld{};
        if (hidGetNpadStatesHandheld(HidNpadIdType_Handheld, &handheld, 1)) {
            if (handheld.buttons & HidNpadButton_ZL) state.trigger_pressure[0] = nfsu::kAxisMax;
            if (handheld.buttons & HidNpadButton_ZR) state.trigger_pressure[1] = nfsu::kAxisMax;
        }
    }
    return source;
}
