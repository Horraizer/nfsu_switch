#pragma once
#include "drag_input.h"
#include <switch.h>
#include <algorithm>

namespace nfsu {
inline bool single_joy(u32 style) noexcept {
    return style==HidNpadStyleTag_NpadJoyLeft||style==HidNpadStyleTag_NpadJoyRight;
}
inline bool single_pad_gears(u32 style,bool shift_gears) noexcept {
    return shift_gears&&single_joy(style);
}
inline u64 local_buttons(u32 style,u64 buttons) {
    const bool left=style==HidNpadStyleTag_NpadJoyLeft;
    if(!left&&style!=HidNpadStyleTag_NpadJoyRight)return buttons;
    const auto has=[buttons](u64 bit){return (buttons&bit)!=0;};
    u64 out=0;
    if(has(left?HidNpadButton_Down:HidNpadButton_X))out|=HidNpadButton_A;
    if(has(left?HidNpadButton_Left:HidNpadButton_A))out|=HidNpadButton_B;
    if(has(left?HidNpadButton_Right:HidNpadButton_Y))out|=HidNpadButton_X;
    if(has(left?HidNpadButton_Up:HidNpadButton_B))out|=HidNpadButton_Y;
    if(has(HidNpadButton_AnySR))out|=HidNpadButton_ZR;
    if(has(HidNpadButton_AnySL))out|=HidNpadButton_ZL;
    if(has(HidNpadButton_Plus|HidNpadButton_Minus))out|=HidNpadButton_Plus;
    if(has(HidNpadButton_StickL|HidNpadButton_StickR))out|=HidNpadButton_StickR;
    const u64 up=left?HidNpadButton_StickLUp:HidNpadButton_StickRUp;
    const u64 down=left?HidNpadButton_StickLDown:HidNpadButton_StickRDown;
    const u64 right=left?HidNpadButton_StickLRight:HidNpadButton_StickRRight;
    const u64 leftward=left?HidNpadButton_StickLLeft:HidNpadButton_StickRLeft;
    if(has(left?right:leftward))out|=HidNpadButton_Up;
    if(has(left?leftward:right))out|=HidNpadButton_Down;
    if(has(left?down:up))out|=HidNpadButton_Right;
    if(has(left?up:down))out|=HidNpadButton_Left;
    return out;
}
inline GamepadState local_race_input(u32 style,u64 buttons,HidAnalogStickState left,HidAnalogStickState right,bool shift_gears) {
    auto folded=local_buttons(style,buttons);
    GamepadState input;
    input.buttons=switch_race_buttons(folded,single_pad_gears(style,shift_gears));
    // X/Y are occupied by shifts. The outer Z button is free on each
    // sideways pad (SL/SR remain the actual pedals).
    if(single_pad_gears(style,shift_gears)&&
       (buttons&(style==HidNpadStyleTag_NpadJoyLeft?HidNpadButton_ZL:HidNpadButton_ZR)))
        input.buttons|=gamepad_button_bit(GamepadButton::face_north);
    input.axes[0]=left.x;input.axes[1]=left.y;input.axes[2]=right.x;input.axes[3]=right.y;
    if(style==HidNpadStyleTag_NpadJoyLeft||style==HidNpadStyleTag_NpadJoyRight) {
        const auto steer=style==HidNpadStyleTag_NpadJoyLeft?
            std::clamp(-input.axes[1],kAxisMin,kAxisMax):input.axes[3];
        // Navigation uses folded stick directions. In the race preserve
        // the stick's analogue range and keep the absent right stick neutral.
        input.buttons&=~(gamepad_button_bit(GamepadButton::dpad_left)|gamepad_button_bit(GamepadButton::dpad_right)|
                          gamepad_button_bit(GamepadButton::dpad_up)|gamepad_button_bit(GamepadButton::dpad_down));
        input.axes[0]=steer;
        input.axes[1]=input.axes[2]=input.axes[3]=0;
    }
    return input;
}

// Camera and reset need their own display-poll edges. They must not add
// latency to the HID history used for shifting and lane changes.
class SplitRaceInput {
    static constexpr auto actions=gamepad_button_bit(GamepadButton::face_north)|
                                  gamepad_button_bit(GamepadButton::select);
    DriveButtonQueue edges_{actions};
    DragPadInput shifts_;
    GamepadFrame current_{};
    PauseButtonCarry carry_;
    std::uint32_t pending_=0;
    bool gears_,discard_=true;

    static GamepadState with_gears(u32 style,u64 buttons,HidAnalogStickState left,HidAnalogStickState right) {
        return local_race_input(style,buttons,left,right,true);
    }
public:
    SplitRaceInput(bool drag,bool manual):shifts_(PedalMode::native,drag),gears_(drag||manual) {}

    // Called with the last menu sample, including on restart or reassignment.
    // Do not consume a new press that first appears during gameplay.
    void close_menu(const PadState& pad) noexcept {
        carry_.close_mapped(local_race_input(padGetStyleSet(&pad),padGetButtons(&pad),{},{},gears_).buttons);
        discard_history();
    }
    void discard_history() noexcept {
        GamepadFrame neutral;
        neutral.pads[0].connected=true;
        edges_.reset(neutral);
        edges_.take(neutral);
        pending_=0;
        discard_=true;
    }
    void poll(const PadState& pad) noexcept {
        auto& state=current_.pads[0];
        if(gears_) {
            shifts_.poll(pad,discard_,with_gears);
            state=shifts_.current_pad();
        } else {
            const auto style=padGetStyleSet(&pad);
            state=local_race_input(style,padGetButtons(&pad),padGetStickPos(&pad,0),padGetStickPos(&pad,1),false);
            state.connected=padIsConnected(&pad);
            sample_race_pedals(state,pad);
            // Keep short pedal and handbrake taps without folding a stick
            // direction back into a digital steering button.
            pending_|=local_race_input(style,padGetButtonsDown(&pad),{},{},false).buttons&~(actions|carry_.held);
        }
        discard_=false;
        carry_.filter(state);
        edges_.observe(current_);
    }
    GamepadFrame take(std::uint64_t tick) noexcept {
        auto frame=gears_?shifts_.take(tick):current_;
        // HID history can see a disconnect between two connected polls.
        // Drop old edges without replacing that real release with a
        // connected state from the display-poll queue.
        if(!frame.pads[0].connected) {
            pending_=0;
            edges_.reset(current_);
            edges_.take(current_);
            return frame;
        }
        frame.pads[0].buttons=(frame.pads[0].buttons|pending_)&~carry_.held;
        pending_=0;
        return edges_.take(frame);
    }
};
}
