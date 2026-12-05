#include "batch.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace jgt::gles::detail {
namespace {
using jgt::gles::detail::valid;

template <typename... Values>
bool finite(Values... values) noexcept {
    return (... && std::isfinite(values));
}

bool valid(LogicalRect rect) {
    return finite(rect.x, rect.y, rect.width, rect.height, rect.x + rect.width, rect.y + rect.height)
        && rect.width >= 0 && rect.height >= 0;
}

bool valid(Transform2D t) {
    return finite(t.xx, t.xy, t.yx, t.yy, t.tx, t.ty);
}

bool unit(float number) {
    return number >= 0 && number <= 1;
}

auto invalid(std::string_view message) {
    return fail(ErrorCode::GPU_002, message);
}

struct Bounds {
    double left;
    double top;
    double right;
    double bottom;
};

Bounds bounds(const std::array<LogicalPoint, 4>& points) {
    Bounds result{points[0].x, points[0].y, points[0].x, points[0].y};
    for (auto point : points) {
        result.left = std::min(result.left, static_cast<double>(point.x));
        result.top = std::min(result.top, static_cast<double>(point.y));
        result.right = std::max(result.right, static_cast<double>(point.x));
        result.bottom = std::max(result.bottom, static_cast<double>(point.y));
    }
    return result;
}

PhysicalRect pixels(Bounds b, PhysicalSize size, bool outward) {
    auto edge = [&](double value, std::int32_t limit, bool leading) {
        const double rounded = outward ? (leading ? std::floor(value) : std::ceil(value))
                                       : std::ceil(value - 0.5);
        return static_cast<std::int32_t>(std::clamp(rounded, 0.0, static_cast<double>(limit)));
    };
    const auto x = edge(b.left, size.width, true);
    const auto y = edge(b.top, size.height, true);
    return {x, y, edge(b.right, size.width, false) - x, edge(b.bottom, size.height, false) - y};
}

std::array<LogicalPoint, 4> corners(LogicalRect r) {
    return {{{r.x, r.y}, {r.x + r.width, r.y},
             {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}}};
}

std::array<LogicalPoint, 4> mapCorners(LogicalRect r, Transform2D transform) {
    auto points = corners(r);
    for (auto& p : points) {
        p = transform.map(p);
    }
    return points;
}

bool valid(const std::array<LogicalPoint, 4>& points) {
    return std::ranges::all_of(points, [](auto point) { return finite(point.x, point.y); });
}

std::optional<Transform2D> inverse(Transform2D t) {
    const double determinant = static_cast<double>(t.xx) * t.yy - static_cast<double>(t.xy) * t.yx;
    if (determinant == 0) {
        return {};
    }
    Transform2D inv{static_cast<float>(t.yy / determinant), static_cast<float>(-t.xy / determinant),
                    static_cast<float>(-t.yx / determinant), static_cast<float>(t.xx / determinant)};
    const auto translation = inv.map({-t.tx, -t.ty});
    inv.tx = translation.x;
    inv.ty = translation.y;
    return valid(inv) ? std::optional(inv) : std::nullopt;
}

CornerRadii normalize(CornerRadii r, LogicalSize size) {
    auto ratio = [](float edge, float a, float b) {
        const double sum = static_cast<double>(a) + b;
        return sum > edge ? static_cast<float>(edge / sum) : 1.0F;
    };
    const float factor = std::min({ratio(size.width, r.topLeft, r.topRight),
                                  ratio(size.width, r.bottomLeft, r.bottomRight),
                                  ratio(size.height, r.topLeft, r.bottomLeft),
                                  ratio(size.height, r.topRight, r.bottomRight)});
    return {r.topLeft * factor, r.topRight * factor, r.bottomRight * factor, r.bottomLeft * factor};
}

constexpr std::size_t maxDepth = 64;
constexpr std::size_t maxCommands = maxQuads * 4;

struct Clip {
    PhysicalRect scissor;
    std::size_t mask = 0;
};

struct Builder {
    Geometry& geometry;
    PhysicalSize size;
    std::array<Transform2D, maxDepth + 1> transforms{};
    std::array<float, maxDepth + 1> opacities{1};
    std::array<Clip, maxClipDepth + 1> clips{};
    std::size_t transformDepth = 0;
    std::size_t opacityDepth = 0;
    std::size_t clipDepth = 0;
    std::size_t quadCount = 0;

    Builder(Geometry& output, PhysicalSize physical, Scale scale) : geometry(output), size(physical) {
        transforms[0] = {scale.x, 0, 0, scale.y, 0, 0};
        clips[0].scissor = {0, 0, size.width, size.height};
    }

    Result<void> quad(LogicalRect rect, LogicalRect uv, Color tint, BatchKey key) {
        if (++quadCount > maxQuads || !valid(rect) || !valid(uv) || !valid(tint)) {
            return invalid("Quad geometry, color or count exceeds the renderer limits");
        }
        const auto& clip = clips[clipDepth];
        if (rect.width == 0 || rect.height == 0 || clip.scissor.width == 0 || clip.scissor.height == 0) {
            return {};
        }
        const auto points = mapCorners(rect, transforms[transformDepth]);
        if (!valid(points)) {
            return invalid("Transformed quad coordinates are out of range");
        }
        const auto local = corners({0, 0, rect.width, rect.height});
        const auto tex = corners(uv);
        const auto firstVertex = static_cast<std::uint32_t>(geometry.vertices.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            geometry.vertices.push_back({points[i], local[i], tex[i], tint});
        }
        key.scissor = clip.scissor;
        key.mask = clip.mask;
        if (geometry.batches.empty() || geometry.batches.back().key != key) {
            geometry.batches.push_back({key, geometry.indices.size(), 0});
        }
        for (std::uint32_t i : {0U, 1U, 2U, 0U, 2U, 3U}) {
            geometry.indices.push_back(firstVertex + i);
        }
        geometry.batches.back().indexCount += 6;
        return {};
    }

    Result<void> process(const FillRect& rect) {
        if (!valid(rect.color)) {
            return invalid("Fill color must be premultiplied RGBA");
        }
        return quad(rect.rect, {}, rect.color.withOpacity(opacities[opacityDepth]), {});
    }

    Result<void> process(const RoundedRect& rect) {
        const auto& r = rect.radii;
        if (!finite(r.topLeft, r.topRight, r.bottomRight, r.bottomLeft, rect.borderWidth) ||
            std::min({r.topLeft, r.topRight, r.bottomRight, r.bottomLeft, rect.borderWidth}) < 0 ||
            !valid(rect.rect) || !valid(rect.borderColor)) {
            return invalid("Invalid rounded rectangle radii, geometry or border");
        }
        BatchKey key;
        key.mode = Mode::Rounded;
        auto& style = key.rounded;
        style.size = {rect.rect.width, rect.rect.height};
        style.radii = normalize(r, style.size);
        style.borderWidth = std::min(rect.borderWidth, 0.5F * std::min(style.size.width, style.size.height));
        const auto opacity = opacities[opacityDepth];
        style.border = rect.borderColor.withOpacity(opacity);
        Color tint{1, 1, 1, 1};
        if (const auto* color = std::get_if<Color>(&rect.fill)) {
            if (!valid(*color)) {
                return invalid("Rounded fill color must be premultiplied RGBA");
            }
            tint = color->withOpacity(opacity);
        } else {
            const auto& gradient = std::get<LinearGradient>(rect.fill);
            if (gradient.count < 2 || gradient.count > gradient.stops.size() ||
                !finite(gradient.start.x, gradient.start.y, gradient.end.x, gradient.end.y)) {
                return invalid("Linear gradient requires two to four valid stops");
            }
            style.gradient = gradient;
            for (std::size_t i = 0; i < style.gradient.stops.size(); ++i) {
                auto& stop = style.gradient.stops[i];
                if (i >= gradient.count) {
                    stop = {};
                } else if (!unit(stop.offset) || !valid(stop.color) ||
                           (i > 0 && stop.offset < gradient.stops[i - 1].offset)) {
                    return invalid("Linear gradient stops must be ordered and premultiplied");
                } else {
                    stop.color = stop.color.withOpacity(opacity);
                }
            }
        }
        return quad(rect.rect, {}, tint, key);
    }

    Result<void> process(const Image& image) {
        if (!image.texture.value || !unit(image.opacity)) {
            return invalid("Image texture or opacity is invalid");
        }
        const auto opacity = image.opacity * opacities[opacityDepth];
        BatchKey key;
        key.mode = Mode::Image;
        key.texture = image.texture;
        return quad(image.dest, image.uv, {opacity, opacity, opacity, opacity}, key);
    }

    Result<void> process(const GlyphRun& run) {
        if (!run.atlas.value || run.quads.size() > maxQuads - quadCount ||
            (run.coverage != GlyphCoverage::R8 && run.coverage != GlyphCoverage::ColorRgba)) {
            return invalid("Glyph atlas, coverage mode or run length is invalid");
        }
        BatchKey key;
        key.mode = run.coverage == GlyphCoverage::R8 ? Mode::CoverageGlyph : Mode::ColorGlyph;
        key.texture = run.atlas;
        for (const auto& glyph : run.quads) {
            if (!valid(glyph.color)) {
                return invalid("Glyph color must be premultiplied RGBA");
            }
            auto added = quad(glyph.dest, glyph.uv, glyph.color.withOpacity(opacities[opacityDepth]), key);
            if (!added) {
                return added;
            }
        }
        return {};
    }

    Result<void> process(const PushClip& clip) {
        if (clipDepth == maxClipDepth || !valid(clip.rect) || !finite(clip.radius) || clip.radius < 0) {
            return invalid("Clip stack or clip geometry is out of range");
        }
        const auto transform = transforms[transformDepth];
        const auto points = mapCorners(clip.rect, transform);
        if (!valid(points)) {
            return invalid("Transformed clip is out of range");
        }
        const auto parent = clips[clipDepth];
        // A scissor includes the leading edge and excludes the trailing edge.
        // Reflected axes need a shader mask to retain that rule in local space.
        const bool aligned = (transform.xy == 0 && transform.yx == 0 && transform.xx > 0 && transform.yy > 0) ||
                             (transform.xx == 0 && transform.yy == 0 && transform.xy > 0 && transform.yx > 0);
        const bool needsMask = clip.radius > 0 || !aligned;
        const auto scissor = intersect(parent.scissor, pixels(bounds(points), size, needsMask));
        auto& state = clips[++clipDepth];
        state = {scissor, parent.mask};
        if (clip.rect.width == 0 || clip.rect.height == 0) {
            state.scissor.width = 0;
        } else if (needsMask && scissor.width > 0 && scissor.height > 0) {
            auto local = transform;
            local.tx = points[0].x;
            local.ty = points[0].y;
            if (const auto inv = inverse(local)) {
                const auto radius = std::min(clip.radius, 0.5F * std::min(clip.rect.width, clip.rect.height));
                geometry.masks.push_back({*inv, {clip.rect.width, clip.rect.height}, radius, parent.mask});
                state.mask = geometry.masks.size();
            } else {
                state.scissor.width = 0;
            }
        }
        return {};
    }

    Result<void> process(PopClip) { return pop(clipDepth); }
    Result<void> process(PopOpacity) { return pop(opacityDepth); }
    Result<void> process(PopTransform) { return pop(transformDepth); }

    Result<void> process(const PushOpacity& opacity) {
        if (opacityDepth == maxDepth || !unit(opacity.opacity)) {
            return invalid("Opacity stack or opacity value is out of range");
        }
        const auto combined = opacities[opacityDepth] * opacity.opacity;
        opacities[++opacityDepth] = combined;
        return {};
    }

    Result<void> process(const PushTransform& transform) {
        const auto combined = transforms[transformDepth] * transform.transform;
        if (transformDepth == maxDepth || !valid(combined)) {
            return invalid("Transform stack or affine values are out of range");
        }
        transforms[++transformDepth] = combined;
        return {};
    }

    static Result<void> pop(std::size_t& depth) {
        if (depth == 0) {
            return invalid("Draw list stack underflow");
        }
        --depth;
        return {};
    }
};

} // namespace

bool valid(Color c) noexcept {
    return unit(c.a) && c.r >= 0 && c.r <= c.a && c.g >= 0 && c.g <= c.a &&
           c.b >= 0 && c.b <= c.a;
}

bool valid(Scale scale) noexcept {
    return finite(scale.x, scale.y) && scale.x > 0 && scale.y > 0;
}

PhysicalRect intersect(PhysicalRect a, PhysicalRect b) {
    const auto x = std::max(a.x, b.x);
    const auto y = std::max(a.y, b.y);
    return {x, y, std::max(0, std::min(a.x + a.width, b.x + b.width) - x),
                  std::max(0, std::min(a.y + a.height, b.y + b.height) - y)};
}

Result<void> buildGeometry(Geometry& geometry, std::span<const DrawCommand> commands,
                           PhysicalSize size, Scale scale) try {
    geometry.vertices.clear();
    geometry.indices.clear();
    geometry.batches.clear();
    geometry.masks.clear();
    if (commands.size() > maxCommands || size.width <= 0 || size.height <= 0 || !valid(scale)) {
        return invalid("Draw list or framebuffer dimensions exceed renderer limits");
    }
    Builder builder(geometry, size, scale);
    for (const auto& command : commands) {
        auto result = std::visit([&](const auto& entry) { return builder.process(entry); }, command);
        if (!result) {
            return result;
        }
    }
    if (builder.clipDepth || builder.opacityDepth || builder.transformDepth) {
        return invalid("Draw list stacks must be balanced");
    }
    return {};
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not allocate quad batches");
}

std::span<const PhysicalRect> bufferDamage(std::span<PhysicalRect, maxDamageRects> storage,
                                          std::span<const LogicalRect> damage, PhysicalSize size, Scale scale) {
    if (damage.size() > storage.size()) {
        return {};
    }
    std::size_t count = 0;
    for (const auto rect : damage) {
        if (!valid(rect)) {
            return {};
        }
        if (rect.width == 0 || rect.height == 0) {
            continue;
        }
        const auto x = static_cast<double>(rect.x);
        const auto y = static_cast<double>(rect.y);
        auto box = pixels({x * scale.x, y * scale.y, (x + rect.width) * scale.x,
                           (y + rect.height) * scale.y}, size, true);
        if (box.width > 0 && box.height > 0) {
            box.y = size.height - box.y - box.height;
            storage[count++] = box;
        }
    }
    return storage.first(count);
}

void RepairHistory::push(PhysicalRect damage) noexcept {
    for (auto i = rects.size() - 1; i > 0; --i) {
        rects[i] = rects[i - 1];
    }
    rects[0] = damage;
    count = std::min(count + 1, rects.size());
}

PhysicalRect unite(PhysicalRect a, PhysicalRect b) noexcept {
    const auto x = std::min(a.x, b.x);
    const auto y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x,
                  std::max(a.y + a.height, b.y + b.height) - y};
}

PhysicalRect flipY(PhysicalRect rect, PhysicalSize size) noexcept {
    rect.y = size.height - rect.y - rect.height;
    return rect;
}

PhysicalRect sceneDamage(std::span<const LogicalRect> damage, PhysicalSize size, Scale scale) {
    std::array<PhysicalRect, maxDamageRects> storage;
    const auto rects = bufferDamage(storage, damage, size, scale);
    if (rects.empty()) {
        return {0, 0, size.width, size.height};
    }
    auto bounds = rects.front();
    for (const auto rect : rects.subspan(1)) {
        bounds = unite(bounds, rect);
    }
    return flipY(bounds, size);
}

RepairPlan planRepair(bool partialRedraw, bool comparable, PhysicalRect damage, PhysicalSize size,
                      int age, const RepairHistory& history) noexcept {
    const PhysicalRect full{0, 0, size.width, size.height};
    if (!partialRedraw || !comparable) {
        return {full, full, false};
    }
    damage = intersect(damage, full);
    // Age 0 is undefined content. An age beyond the kept history cannot be repaired.
    if (age <= 0 || static_cast<std::size_t>(age - 1) > history.count) {
        return {damage, full, false};
    }
    auto repair = damage;
    for (std::size_t i = 0; i + 1 < static_cast<std::size_t>(age); ++i) {
        repair = unite(repair, history.rects[i]);
    }
    repair = intersect(repair, full);
    return {damage, repair, repair != full};
}

} // namespace jgt::gles::detail
