#pragma once

#include <cstdint>

namespace jgt::engine {

struct LogicalPoint {
    float x = 0;
    float y = 0;
    bool operator==(const LogicalPoint&) const = default;
};

struct LogicalSize {
    float width = 0;
    float height = 0;
    bool operator==(const LogicalSize&) const = default;
};

struct LogicalRect {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
    bool operator==(const LogicalRect&) const = default;
};

struct PhysicalSize {
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool operator==(const PhysicalSize&) const = default;
};

struct PhysicalRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool operator==(const PhysicalRect&) const = default;
};

// Pixels per logical unit. Fractional buffer rounding can yield different axes.
struct Scale {
    float x = 1;
    float y = 1;

    constexpr Scale() = default;
    constexpr explicit Scale(float uniform) : x(uniform), y(uniform) {}
    constexpr Scale(float horizontal, float vertical) : x(horizontal), y(vertical) {}
};

struct Transform2D {
    float xx = 1;
    float xy = 0;
    float yx = 0;
    float yy = 1;
    float tx = 0;
    float ty = 0;

    constexpr LogicalPoint map(LogicalPoint p) const noexcept {
        return {xx * p.x + xy * p.y + tx, yx * p.x + yy * p.y + ty};
    }

    // Apply the child first, then its parent.
    constexpr Transform2D operator*(Transform2D child) const noexcept {
        const auto origin = map({child.tx, child.ty});
        return {xx * child.xx + xy * child.yx, xx * child.xy + xy * child.yy,
                yx * child.xx + yy * child.yx, yx * child.xy + yy * child.yy,
                origin.x, origin.y};
    }

    bool operator==(const Transform2D&) const = default;
};

} // namespace jgt::engine
