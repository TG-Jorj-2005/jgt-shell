#pragma once

#include <optional>

#include <jgt/engine/render_backend.hpp>

namespace jgt::gles::detail {

using namespace engine;

inline constexpr std::size_t maxQuads = 65536;
inline constexpr std::size_t maxDamageRects = 256;

enum class Mode { Solid, Rounded, Image, CoverageGlyph, ColorGlyph };

struct Vertex {
    LogicalPoint pixel;
    LogicalPoint local;
    LogicalPoint uv;
    Color color;
};

struct RoundedStyle {
    LogicalSize size;
    CornerRadii radii;
    float borderWidth = 0;
    Color border;
    LinearGradient gradient{{}, {}, {}, 0};
    bool operator==(const RoundedStyle&) const = default;
};

struct ClipMask {
    Transform2D pixelToLocal;
    LogicalSize size;
    float radius;
    bool operator==(const ClipMask&) const = default;
};

struct BatchKey {
    Mode mode = Mode::Solid;
    TextureId texture;
    PhysicalRect scissor;
    std::optional<ClipMask> mask;
    RoundedStyle rounded;
    bool operator==(const BatchKey&) const = default;
};

struct Batch {
    BatchKey key;
    std::size_t firstIndex;
    std::size_t indexCount;
};

struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Batch> batches;
};

bool valid(Color color) noexcept;
bool valid(Scale scale) noexcept;
Result<Geometry> buildGeometry(std::span<const DrawCommand>, PhysicalSize, Scale);

// Logical top-left coordinates to EGL bottom-left damage. An empty result
// requests full damage (first frame, unspecified or excessive damage).
std::vector<PhysicalRect> bufferDamage(std::span<const LogicalRect>, PhysicalSize, Scale);

} // namespace jgt::gles::detail
