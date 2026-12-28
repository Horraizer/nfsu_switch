#pragma once
#include "analog_pedals.h"

namespace nfsu {
constexpr u32 kFullRacePadStyles=kRacePadStyles&~(HidNpadStyleTag_NpadJoyLeft|HidNpadStyleTag_NpadJoyRight);

// Keep the HID restriction for the entire solo or LAN session. Restoring
// single pads just after pairing would let HOME or hotplug replace A/B/Plus
// with the left Joy-Con's raw directions while a full-pad menu is active.
class FullRaceController {
    PadState& pad_;
    bool restricted_=false,ready_=false;

    bool connected() const {
        return padIsConnected(&pad_)&&(padGetStyleSet(&pad_)&kFullRacePadStyles);
    }
public:
    explicit FullRaceController(PadState& pad):pad_(pad) {
        if(R_FAILED(hidSetSupportedNpadStyleSet(kFullRacePadStyles)))return;
        restricted_=true;
        padUpdate(&pad_);
        if(!connected()) {
            HidLaControllerSupportArg settings{};
            hidLaCreateControllerSupportArg(&settings);
            settings.hdr.player_count_min=1;
            settings.hdr.player_count_max=1;
            HidLaControllerSupportResultInfo result{};
            if(R_FAILED(hidLaShowControllerSupport(&result,&settings)))return;
            padUpdate(&pad_);
        }
        ready_=connected();
    }
    FullRaceController(const FullRaceController&)=delete;
    FullRaceController& operator=(const FullRaceController&)=delete;
    ~FullRaceController() {
        if(!restricted_)return;
        padConfigureInput(1,kRacePadStyles);
        padUpdate(&pad_);
    }
    bool ready() const {return ready_;}
};
}
