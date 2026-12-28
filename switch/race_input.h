#pragma once
#include "nfsu/stock_view.h"

// Read pressed edges before filtering gameplay input, never from the
// simulated gear buttons injected by the right stick.
inline int switch_track_step(std::uint64_t pressed) noexcept {
    return int(bool(pressed&nfsu::kNpadButtonR))-int(bool(pressed&nfsu::kNpadButtonL));
}

inline std::uint32_t switch_race_buttons(std::uint64_t buttons,bool single_drag=false) noexcept {
    using namespace nfsu;
    auto mapped=buttons&~(kNpadButtonA|kNpadButtonL|kNpadButtonR|kNpadButtonY);
    if(buttons&kNpadButtonA)mapped|=kNpadButtonL; // logical NOS
    if(single_drag) {
        // A sideways Joy-Con has no second stick. Folded X/Y are its gears.
        mapped&=~kNpadButtonX;
        if(buttons&kNpadButtonX)mapped|=kNpadButtonR;
        if(buttons&kNpadButtonY)mapped|=kNpadButtonA;
    }
    return gamepad_buttons_from_npad(mapped);
}

// Prime only a controller continuously present through loading. Latch
// menu actions as held on connection, leaving digital pedals available.
inline nfsu::GamepadFrame race_grid_pad(bool attached,std::uint64_t buttons) noexcept {
    using namespace nfsu;
    GamepadFrame frame{};
    auto& pad=frame.pads[0];
    pad.connected=attached;
    if(attached)pad.buttons=switch_race_buttons(buttons&~(kNpadButtonZL|kNpadButtonZR));
    return frame;
}

// A closing menu may still have a held confirm, back, or navigation
// button. Filter through release, leaving both pedals and analog axes live.
struct PauseButtonCarry {
    std::uint32_t held=0;
    void close(std::uint64_t raw) noexcept {
        close_mapped(switch_race_buttons(raw));
    }
    void close_mapped(std::uint32_t mapped) noexcept {
        using namespace nfsu;
        held=mapped&~(gamepad_button_bit(GamepadButton::trigger_left)|
                      gamepad_button_bit(GamepadButton::trigger_right));
    }
    void filter(nfsu::GamepadState& pad) noexcept {
        held&=pad.connected?pad.buttons:0;
        pad.buttons&=~held;
    }
};
