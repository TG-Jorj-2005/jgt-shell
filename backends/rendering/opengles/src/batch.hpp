#pragma once

#include <array>

#include <jgt/engine/render_backend.hpp>

namespace jgt::gles::detail {

using namespace engine;

inline constexpr std::size_t maxQuads = 65536;
inline constexpr std::size_t maxDamageRects = 256;
// The clip shader stores three padded rows per mask in a uniform buffer.
inline constexpr std::size_t maxClipDepth = 64;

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
    std::size_t parent;
};

struct BatchKey {
    Mode mode = Mode::Solid;
    TextureId texture;
    PhysicalRect scissor;
    std::size_t mask = 0; // One-based index into Geometry::masks, or zero.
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
    std::vector<ClipMask> masks;
};

bool valid(Color color) noexcept;
bool valid(Scale scale) noexcept;
PhysicalRect intersect(PhysicalRect a, PhysicalRect b);
// Reuses the vectors' capacity. Geometry is ready to draw only on success.
Result<void> buildGeometry(Geometry&, std::span<const DrawCommand>, PhysicalSize, Scale);

// Logical top-left coordinates to EGL bottom-left damage. An empty result
// requests full damage (first frame, unspecified or excessive damage).
std::span<const PhysicalRect> bufferDamage(std::span<PhysicalRect, maxDamageRects> storage,
                                          std::span<const LogicalRect>, PhysicalSize, Scale);

// Buffer-age repair (ADR-0004, render.partialRedraw). Rects are buffer pixels with a
// top-left origin. The history keeps the damage of the most recent presented frames,
// newest first, so a back buffer of age N needs this frame's damage plus N - 1 entries.
inline constexpr std::size_t repairHistoryFrames = 3;

struct RepairHistory {
    std::array<PhysicalRect, repairHistoryFrames> rects{};
    std::size_t count = 0;

    void reset() noexcept { count = 0; }
    void push(PhysicalRect damage) noexcept;
};

struct RepairPlan {
    PhysicalRect damage; // what changed since the previous presented frame
    PhysicalRect repair; // what must be redrawn in this back buffer
    bool partial = false;
};

PhysicalRect unite(PhysicalRect a, PhysicalRect b) noexcept;
PhysicalRect flipY(PhysicalRect rect, PhysicalSize size) noexcept;
// Bounding box of the logical damage in top-left buffer pixels, or the full buffer
// when the damage is empty, invalid or too large.
PhysicalRect sceneDamage(std::span<const LogicalRect>, PhysicalSize, Scale);
// comparable: the previous presented frame had the same size, scale, clear colour and
// configure generation. age: EGL_BUFFER_AGE_EXT, 0 when unknown or unused.
RepairPlan planRepair(bool partialRedraw, bool comparable, PhysicalRect damage, PhysicalSize size,
                      int age, const RepairHistory& history) noexcept;

} // namespace jgt::gles::detail
