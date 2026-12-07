#pragma once
#include "analog_pedals.h"
#include <array>
#include <string>

inline std::array<std::string,6> controller_test_rows(const PadState& pad) {
    std::array<std::string,6> rows{};
    if(!padIsConnected(&pad)) {
        rows[0]="No controller connected";
        return rows;
    }
    const auto styles=padGetStyleSet(&pad);
    const auto held=padGetButtons(&pad);
    nfsu::GamepadState pedals{};
    const auto source=sample_race_pedals(pedals,pad,PedalMode::solo);
    rows[0]=source==PedalSource::dualsense?"DualSense (MissionControl)":
        (styles&HidNpadStyleTag_NpadGc)?"GameCube HID":
        (styles&HidNpadStyleTag_NpadFullKey)?"Pro Controller HID":
        padIsHandheld(&pad)?"Handheld HID":"Joy-Con HID";
    rows[1]=pedals.has_trigger_pressure?"Triggers: analog":"Triggers: digital";
    for(unsigned i=0;i<2;++i) {
        if(source==PedalSource::dualsense)rows[2]+=i?"    R2: ":"L2: ";
        else rows[2]+=i?"    ZR: ":"ZL: ";
        if(pedals.has_trigger_pressure)
            rows[2]+=std::to_string((pedals.trigger_pressure[i]*100U+nfsu::kAxisMax/2)/nfsu::kAxisMax)+"%";
        else rows[2]+=(held&(i?HidNpadButton_ZR:HidNpadButton_ZL))?"ON":"OFF";
        const auto stick=padGetStickPos(&pad,i);
        rows[i+3]=(i?"R stick: ":"L stick: ")+std::to_string(stick.x)+", "+std::to_string(stick.y);
    }
    struct Key {u64 bit;const char* name;};
    constexpr Key keys[]={{HidNpadButton_A,"A"},{HidNpadButton_B,"B"},{HidNpadButton_X,"X"},
        {HidNpadButton_Y,"Y"},{HidNpadButton_L,"L"},{HidNpadButton_R,"R"},{HidNpadButton_Minus,"-"},
        {HidNpadButton_StickL,"LS"},{HidNpadButton_StickR,"RS"},{HidNpadButton_Left,"Left"},
        {HidNpadButton_Right,"Right"},{HidNpadButton_Up,"Up"},{HidNpadButton_Down,"Down"}};
    for(const auto& key:keys)if(held&key.bit)rows[5]+=(rows[5].empty()?"":" ")+std::string(key.name);
    if(rows[5].empty())rows[5]="Buttons: -";
    return rows;
}
