#pragma once

#include <array>
#include <span>
#include <variant>
#include <vector>

#include <jgt/engine/geometry.hpp>

namespace jgt::engine {

struct Color {
    float r = 0;
    float g = 0;
    float b = 0;
    float a = 0;

    static constexpr Color fromStraight(float red, float green, float blue, float alpha) {
        return {red * alpha, green * alpha, blue * alpha, alpha};
    }

    constexpr Color withOpacity(float opacity) const noexcept {
        return {r * opacity, g * opacity, b * opacity, a * opacity};
    }

    bool operator==(const Color&) const = default;
};

struct TextureId {
    std::uint64_t value = 0;
    bool operator==(const TextureId&) const = default;
};

enum class TextureFormat { R8, RGBA8 }; // RGBA8 stores premultiplied color.

struct FillRect {
    LogicalRect rect;
    Color color;
};

struct GradientStop {
    float offset = 0; // In [0, 1], ordered by offset.
    Color color;
    bool operator==(const GradientStop&) const = default;
};

struct LinearGradient {
    LogicalPoint start; // Relative to the destination rectangle's top-left.
    LogicalPoint end;
    std::array<GradientStop, 4> stops;
    std::uint8_t count = 2;
    bool operator==(const LinearGradient&) const = default;
};

struct CornerRadii {
    float topLeft = 0;
    float topRight = 0;
    float bottomRight = 0;
    float bottomLeft = 0;
    bool operator==(const CornerRadii&) const = default;
};

struct RoundedRect {
    LogicalRect rect;
    CornerRadii radii;
    std::variant<Color, LinearGradient> fill;
    float borderWidth = 0; // Inset from the outer edge, in logical units.
    Color borderColor;
};

struct Image {
    TextureId texture;
    LogicalRect uv; // Normalized, with (0,0) at the first uploaded pixel row.
    LogicalRect dest;
    float opacity = 1;
};

enum class GlyphCoverage { R8, ColorRgba };

struct GlyphQuad {
    LogicalRect dest;
    LogicalRect uv;
    Color color; // Coverage tint for R8, alpha modulation only for RGBA.
};

struct GlyphRun {
    TextureId atlas;
    std::vector<GlyphQuad> quads;
    GlyphCoverage coverage = GlyphCoverage::R8;
};

struct PushClip {
    LogicalRect rect;
    float radius = 0;
};
struct PopClip {};
struct PushOpacity { float opacity = 1; };
struct PopOpacity {};
struct PushTransform { Transform2D transform; };
struct PopTransform {};

using DrawCommand = std::variant<FillRect, RoundedRect, Image, GlyphRun, PushClip, PopClip,
                                 PushOpacity, PopOpacity, PushTransform, PopTransform>;
using DrawList = std::vector<DrawCommand>;

} // namespace jgt::engine
