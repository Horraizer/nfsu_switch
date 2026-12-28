#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace nfsu {

// Marker order in speed.exe 0x6F0400. All fifteen participate in the weak
// impact veto, even when only the six window fields are being rendered.
struct CarDamageLayout {
    std::array<float,2> low{},high{};
    std::array<std::int8_t,15> sectors;
    // Body-space attachment coordinates for panel break effects (PC 569A00).
    std::array<std::array<float,3>,15> anchors{};
    CarDamageLayout() { sectors.fill(-1); }
    bool ready() const noexcept { return high[0]>low[0] && high[1]>low[1]; }

    int sector(float x,float y) const noexcept {
        // 58D420: compare the two diagonals before selecting a perimeter bin.
        const double u=(double(x)-low[0])/(double(high[0])-low[0]);
        const double v=(double(y)-low[1])/(double(high[1])-low[1]);
        const int i=int(std::clamp(8*u,0.,7.)),j=int(std::clamp(8*v,0.,7.));
        if(u>v) return u>1-v ? 8-j : 16-i;
        return u>1-v ? 24+i : 16+j;
    }
};

struct CarPanelDamage {
    std::array<std::uint8_t,32> values{};
    std::uint32_t parts=0;

    void hit(const CarDamageLayout& layout,float x,float y,float strength) noexcept {
        if(!(strength>=.05F) || !layout.ready()) return;
        const int center=layout.sector(x,y);
        auto apply=[&](int bin,float amount) {
            auto& previous=values[bin&31];
            const unsigned next=unsigned(std::min(1.,previous/128.+amount)*128.);
            if(next==previous) return;
            auto mask=parts;
            for(unsigned i=0;i<layout.sectors.size();++i) {
                if(layout.sectors[i]!=(bin&31)) continue;
                // Thresholds from 6F0400, rounded up in 1/128 units.
                unsigned middle=64,high=96;
                if(i==4 || i==5) { middle=45;high=64; }
                if(i==6 || i==7) { middle=58;high=84; }
                const unsigned low=i==14?90:32;
                if(i==14) { middle=109;high=122; }
                const unsigned level=(next>=low)+(next>=middle)+(next>=high);
                mask=(mask&~(3u<<(2*i)))|(level<<(2*i));
            }
            // 58DA60 rejects the byte itself when a weak hit would change
            // any part's published two-bit state.
            if(mask!=parts && strength<.2F) return;
            previous=static_cast<std::uint8_t>(next);
            parts=mask;
        };
        apply(center,strength);
        float amount=strength;
        for(int i=1;i<=4;++i) {
            amount*=.5F;
            apply(center+i,amount);
            apply(center-i,amount);
        }
    }
};

constexpr unsigned car_window_level(std::uint32_t parts,unsigned pane) noexcept {
    return (parts>>(16+2*pane))&3U;
}
} // namespace nfsu
