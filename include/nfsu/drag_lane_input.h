#pragma once
#include <array>
#include <cstdint>

namespace nfsu {
// One device poll in PC registration order: digital left/right, analog left/right.
// Both releases call the same handler. An empty slot does not change its mode.
enum class DragLaneEvent : std::uint8_t { none, release, left, right };
using DragLaneEvents=std::array<DragLaneEvent,4>;

constexpr DragLaneEvents drag_lane_command(int direction) noexcept {
    return {direction<0?DragLaneEvent::left:direction>0?DragLaneEvent::right:DragLaneEvent::release};
}
}
