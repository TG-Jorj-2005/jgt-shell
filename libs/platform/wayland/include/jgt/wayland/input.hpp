#pragma once

#include <cstdint>
#include <string>

namespace jgt::wayland {

struct InputEvent {
    enum class Kind {
        PointerEnter, PointerLeave, Motion, Button, Axis, AxisSource, AxisStop,
        AxisDiscrete, AxisValue120, AxisRelativeDirection, PointerFrame,
        KeyboardEnter, KeyboardLeave, Key, Modifiers
    };

    Kind kind{};
    std::uint64_t surface = 0;
    std::uint64_t seat = 0;
    std::uint32_t serial = 0;
    std::uint32_t timeMs = 0; // Compositor clock, wraps at 32 bits.
    double x = 0;
    double y = 0;
    double value = 0;
    std::uint32_t code = 0; // Linux input code, axis, or axis source.
    std::uint32_t keysym = 0;
    std::uint32_t depressed = 0;
    std::uint32_t latched = 0;
    std::uint32_t locked = 0;
    std::uint32_t group = 0;
    bool pressed = false;
    bool repeated = false;
    std::string text{};
};

enum class Cursor { Default, Pointer, Text, Crosshair, Move, Wait };

} // namespace jgt::wayland
