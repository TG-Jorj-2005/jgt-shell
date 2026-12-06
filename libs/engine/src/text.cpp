#include <jgt/engine/text.hpp>

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <utility>

namespace jgt::engine {
namespace {

template <typename T, auto Destroy>
using Owned = std::unique_ptr<T, decltype(Destroy)>;

constexpr float units = PANGO_SCALE;
constexpr float maxFontSize = 512;
constexpr auto maxTextBytes = 64 * 1024;
constexpr float maxLayoutWidth = 65536;

int pangoWidth(float width) {
    return static_cast<int>(std::round(std::min(width, maxLayoutWidth) * units));
}

} // namespace

class FontFace {
public:
    explicit FontFace(cairo_scaled_font_t* scaled) : scaled_(cairo_scaled_font_reference(scaled)) {}
    ~FontFace() { cairo_scaled_font_destroy(scaled_); }
    FontFace(const FontFace&) = delete;
    FontFace& operator=(const FontFace&) = delete;

    cairo_scaled_font_t* scaled() const noexcept { return scaled_; }
    std::uint64_t id() const noexcept { return reinterpret_cast<std::uintptr_t>(scaled_); }

private:
    cairo_scaled_font_t* scaled_;
};

struct TextShaper::Impl {
    Owned<PangoFontMap, g_object_unref> map{pango_cairo_font_map_new(), g_object_unref};
    Owned<PangoContext, g_object_unref> context{pango_font_map_create_context(map.get()), g_object_unref};

    Impl() {
        const Owned<cairo_font_options_t, cairo_font_options_destroy> options{
            cairo_font_options_create(), cairo_font_options_destroy};
        cairo_font_options_set_hint_metrics(options.get(), CAIRO_HINT_METRICS_OFF);
        cairo_font_options_set_antialias(options.get(), CAIRO_ANTIALIAS_GRAY);
        pango_cairo_context_set_font_options(context.get(), options.get());
        pango_context_set_round_glyph_positions(context.get(), false);
    }
};

TextShaper::TextShaper() : impl_(std::make_unique<Impl>()) {}
TextShaper::~TextShaper() = default;

bool validUtf8(std::string_view text) noexcept {
    return text.empty() || (std::in_range<gssize>(text.size()) &&
        g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr));
}

Result<ShapedText> TextShaper::shape(const TextRequest& request) const try {
    if (request.text.size() > maxTextBytes || request.family.size() > 256 ||
        request.size <= 0 || request.size > maxFontSize || !std::isfinite(request.size) ||
        std::isnan(request.maxWidth) || request.maxWidth < 0 || request.maxLines > 4096 ||
        request.family.find('\0') != std::string_view::npos || !validUtf8(request.text)) {
        return fail(ErrorCode::CORE_003, "Invalid or oversized text shaping request");
    }
    if (request.text.empty()) {
        return ShapedText{};
    }

    const Owned<PangoLayout, g_object_unref> layout{pango_layout_new(impl_->context.get()), g_object_unref};
    const Owned<PangoFontDescription, pango_font_description_free> font{
        pango_font_description_new(), pango_font_description_free};
    const std::string family{request.family};
    pango_font_description_set_family(font.get(), family.c_str());
    pango_font_description_set_absolute_size(font.get(), std::max(1.0F, request.size * units));
    pango_font_description_set_weight(font.get(), static_cast<PangoWeight>(std::clamp(request.weight, 100, 1000)));
    pango_layout_set_font_description(layout.get(), font.get());
    pango_layout_set_text(layout.get(), request.text.data(), static_cast<int>(request.text.size()));
    pango_layout_set_single_paragraph_mode(layout.get(), !request.multiline);
    pango_layout_set_wrap(layout.get(), PANGO_WRAP_WORD_CHAR);
    const auto lineLimit = request.multiline ? request.maxLines : 1U;
    if (std::isfinite(request.maxWidth)) {
        pango_layout_set_width(layout.get(), pangoWidth(request.maxWidth));
        if (request.ellipsize) {
            pango_layout_set_ellipsize(layout.get(), PANGO_ELLIPSIZE_END);
            const auto height = lineLimit == 0 ? G_MAXINT :
                (lineLimit == 1 ? 0 : -static_cast<int>(lineLimit));
            pango_layout_set_height(layout.get(), height);
        }
    }

    ShapedText result;
    result.missingGlyphs = static_cast<unsigned>(pango_layout_get_unknown_glyphs_count(layout.get()));
    const Owned<PangoLayoutIter, pango_layout_iter_free> iter{
        pango_layout_get_iter(layout.get()), pango_layout_iter_free};
    const PangoLayoutLine* previous = nullptr;
    unsigned lineCount = 0;
    do {
        const auto* line = pango_layout_iter_get_line_readonly(iter.get());
        if (line != previous) {
            if (lineLimit && lineCount == lineLimit) {
                break;
            }
            previous = line;
            ++lineCount;
            PangoRectangle logical;
            pango_layout_iter_get_line_extents(iter.get(), nullptr, &logical);
            result.size.width = std::max(result.size.width, static_cast<float>(logical.width) / units);
            result.size.height = static_cast<float>(logical.y + logical.height) / units;
        }
        const auto* run = pango_layout_iter_get_run_readonly(iter.get());
        if (!run || !run->item->analysis.font) {
            continue;
        }
        auto* scaled = pango_cairo_font_get_scaled_font(PANGO_CAIRO_FONT(run->item->analysis.font));
        if (!scaled || cairo_scaled_font_status(scaled) != CAIRO_STATUS_SUCCESS) {
            return fail(ErrorCode::CORE_003, "Could not resolve the Cairo glyph font");
        }
        const auto face = std::make_shared<const FontFace>(scaled);
        PangoRectangle logical;
        pango_layout_iter_get_run_extents(iter.get(), nullptr, &logical);
        float x = static_cast<float>(logical.x) / units;
        const auto baseline = static_cast<float>(pango_layout_iter_get_run_baseline(iter.get())) / units;
        for (int i = 0; i < run->glyphs->num_glyphs; ++i) {
            const auto& item = run->glyphs->glyphs[i];
            if (item.glyph != PANGO_GLYPH_EMPTY) {
                PositionedGlyph glyph;
                glyph.fontId = face->id();
                glyph.index = (item.glyph & PANGO_GLYPH_UNKNOWN_FLAG) == 0 ? item.glyph : 0;
                glyph.baseline = {x + static_cast<float>(item.geometry.x_offset) / units,
                                  baseline - static_cast<float>(item.geometry.y_offset) / units};
                glyph.size = request.size;
                glyph.cluster = static_cast<std::size_t>(run->item->offset + run->glyphs->log_clusters[i]);
                glyph.rightToLeft = (run->item->analysis.level & 1) != 0;
                glyph.face_ = face;
                result.glyphs.push_back(std::move(glyph));
            }
            x += static_cast<float>(item.geometry.width) / units;
        }
    } while (pango_layout_iter_next_run(iter.get()));
    result.size.width = std::min(result.size.width, request.maxWidth);
    return result;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::RES_002, "Could not allocate shaped text");
}

AtlasByteBudget atlasBudget(AtlasProfile profile) noexcept {
    constexpr std::size_t mib = 1024 * 1024;
    switch (profile) {
    case AtlasProfile::Lite: return {mib, 2 * mib};
    case AtlasProfile::Balanced: return {2 * mib, 4 * mib};
    case AtlasProfile::Ultra: return {4 * mib, 8 * mib};
    }
    return {};
}

namespace {

struct GlyphKey {
    std::uint64_t face;
    std::uint32_t glyph;
    int xSize, ySize; // Physical sizes in 1/64 px.
    unsigned phase;
    auto operator<=>(const GlyphKey&) const = default;
};

struct Raster {
    int left = 0, top = 0, width = 0, height = 0;
    TextureFormat format = TextureFormat::R8;
    std::vector<std::byte> bytes;
};

std::size_t bytesPerPixel(TextureFormat format) {
    return format == TextureFormat::R8 ? 1U : 4U;
}

Result<Raster> rasterize(const FontFace& face, const GlyphKey& key, int side) {
    cairo_matrix_t matrix, identity;
    cairo_scaled_font_get_font_matrix(face.scaled(), &matrix);
    // Preserve the resolved font instance's matrix, including synthesized styles.
    const auto xLength = std::hypot(matrix.xx, matrix.xy);
    const auto yLength = std::hypot(matrix.yx, matrix.yy);
    if (xLength <= 0 || yLength <= 0) {
        return fail(ErrorCode::CORE_003, "Invalid glyph font matrix");
    }
    matrix.xx *= key.xSize / (64 * xLength);
    matrix.xy *= key.xSize / (64 * xLength);
    matrix.yx *= key.ySize / (64 * yLength);
    matrix.yy *= key.ySize / (64 * yLength);
    matrix.x0 = matrix.y0 = 0;
    cairo_matrix_init_identity(&identity);
    const Owned<cairo_font_options_t, cairo_font_options_destroy> options{
        cairo_font_options_create(), cairo_font_options_destroy};
    cairo_scaled_font_get_font_options(face.scaled(), options.get());
    const Owned<cairo_scaled_font_t, cairo_scaled_font_destroy> font{
        cairo_scaled_font_create(cairo_scaled_font_get_font_face(face.scaled()), &matrix, &identity, options.get()),
        cairo_scaled_font_destroy};
    if (cairo_scaled_font_status(font.get()) != CAIRO_STATUS_SUCCESS) {
        return fail(ErrorCode::CORE_003, "Could not scale the Cairo glyph font");
    }
    const auto phase = static_cast<double>(key.phase) / 4;
    cairo_glyph_t glyph{key.glyph, 0, 0};
    cairo_text_extents_t extents{};
    cairo_scaled_font_glyph_extents(font.get(), &glyph, 1, &extents);
    if (extents.width == 0 || extents.height == 0) {
        return Raster{};
    }
    const auto left = std::floor(extents.x_bearing + phase);
    const auto top = std::floor(extents.y_bearing);
    const auto width = std::ceil(extents.x_bearing + extents.width + phase) - left;
    const auto height = std::ceil(extents.y_bearing + extents.height) - top;
    if (!(width > 0 && height > 0 && width + 2 <= side && height + 2 <= side &&
          std::abs(left) <= 65536 && std::abs(top) <= 65536)) {
        return fail(ErrorCode::RES_002, "Glyph footprint exceeds an atlas page");
    }
    Raster result{static_cast<int>(left), static_cast<int>(top), static_cast<int>(width),
                  static_cast<int>(height), TextureFormat::R8, {}};
    const Owned<cairo_surface_t, cairo_surface_destroy> surface{
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, result.width, result.height), cairo_surface_destroy};
    const Owned<cairo_t, cairo_destroy> cr{cairo_create(surface.get()), cairo_destroy};
    cairo_set_scaled_font(cr.get(), font.get());
    // Magenta marks coverage-only pixels in the ARGB32 output.
    cairo_set_source_rgb(cr.get(), 1, 0, 1);
    glyph.x = phase - left;
    glyph.y = -top;
    cairo_show_glyphs(cr.get(), &glyph, 1);
    if (cairo_status(cr.get()) != CAIRO_STATUS_SUCCESS) {
        return fail(ErrorCode::CORE_003, "Could not rasterize the Cairo glyph");
    }
    cairo_surface_flush(surface.get());
    const auto* data = cairo_image_surface_get_data(surface.get());
    const auto stride = static_cast<std::size_t>(cairo_image_surface_get_stride(surface.get()));
    const auto pixel = [data, stride](int x, int y) {
        std::uint32_t value;
        std::memcpy(&value, data + static_cast<std::size_t>(y) * stride +
                    static_cast<std::size_t>(x) * sizeof(value), sizeof(value));
        return value;
    };
    bool ink = false;
    for (int y = 0; y < result.height; ++y) {
        for (int x = 0; x < result.width; ++x) {
            const auto value = pixel(x, y);
            const auto alpha = value >> 24;
            ink |= alpha != 0;
            if ((value & 0x00ffffff) != ((alpha << 16) | alpha)) {
                result.format = TextureFormat::RGBA8;
            }
        }
    }
    if (!ink) {
        return Raster{};
    }

    // Upload a one-pixel transparent gutter for bilinear filtering.
    const auto channels = bytesPerPixel(result.format);
    const auto pitch = static_cast<std::size_t>(result.width + 2) * channels;
    result.bytes.resize(pitch * static_cast<std::size_t>(result.height + 2));
    for (int y = 0; y < result.height; ++y) {
        for (int x = 0; x < result.width; ++x) {
            const auto value = pixel(x, y);
            auto* dst = result.bytes.data() + static_cast<std::size_t>(y + 1) * pitch +
                        static_cast<std::size_t>(x + 1) * channels;
            if (result.format == TextureFormat::R8) {
                dst[0] = static_cast<std::byte>(value >> 24);
            } else {
                dst[0] = static_cast<std::byte>((value >> 16) & 255);
                dst[1] = static_cast<std::byte>((value >> 8) & 255);
                dst[2] = static_cast<std::byte>(value & 255);
                dst[3] = static_cast<std::byte>(value >> 24);
            }
        }
    }
    return result;
}

struct Shelf {
    int x = 0, y = 0, height = 0;

    std::optional<PhysicalRect> reserve(int width, int rows, int side) {
        if (width > side - x) {
            x = 0;
            y += height;
            height = 0;
        }
        if (rows > side - y) {
            return {};
        }
        const PhysicalRect region{x, y, width, rows};
        x += width;
        height = std::max(height, rows);
        return region;
    }
};

struct Entry {
    LogicalRect uv;
    int left, top, width, height;
    std::shared_ptr<const FontFace> face; // Prevent pointer identity reuse while cached.
};

struct Page {
    TextureId texture;
    TextureFormat format;
    Shelf shelf;
    std::map<GlyphKey, Entry> entries;
    std::uint64_t lastUsed = 0;
    std::uint64_t pinnedAt = 0;
};

} // namespace

struct GlyphAtlas::Impl {
    RenderBackend& backend;
    AtlasByteBudget budget;
    int side;
    bool active = false;
    std::uint64_t tick = 0;
    std::vector<Page> pages;

    std::size_t pageBytes(TextureFormat format) const noexcept {
        return static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * bytesPerPixel(format);
    }

    std::size_t bytes(TextureFormat format) const noexcept {
        return static_cast<std::size_t>(std::ranges::count(pages, format, &Page::format)) * pageBytes(format);
    }

    Result<Page*> addPage(TextureFormat format) {
        const auto cap = format == TextureFormat::R8 ? budget.coverage : budget.color;
        if (pageBytes(format) > cap) {
            return fail(ErrorCode::RES_002, "Glyph atlas budget cannot hold a page");
        }
        if (bytes(format) > cap - pageBytes(format)) {
            auto victim = pages.end();
            for (auto it = pages.begin(); it != pages.end(); ++it) {
                if (it->format == format && it->pinnedAt == 0 &&
                    (victim == pages.end() || it->lastUsed < victim->lastUsed)) {
                    victim = it;
                }
            }
            if (victim == pages.end()) {
                return fail(ErrorCode::RES_002, "Glyph atlas pages are pinned for this frame");
            }
            if (auto destroyed = backend.destroyTexture(victim->texture); !destroyed) {
                return std::unexpected(destroyed.error());
            }
            pages.erase(victim);
        }
        // Reserve storage before asking the backend to create a texture.
        pages.reserve(pages.size() + 1);
        auto texture = backend.createTexture(format, {side, side});
        if (!texture) {
            return std::unexpected(texture.error());
        }
        return &pages.emplace_back(Page{*texture, format, {}, {}});
    }

    Result<Page*> place(const GlyphKey& key, const Raster& raster, std::shared_ptr<const FontFace> face) {
        const auto width = raster.width + 2;
        const auto height = raster.height + 2;
        Page* page = nullptr;
        Shelf next;
        std::optional<PhysicalRect> region;
        for (auto& candidate : pages) {
            if (candidate.format == raster.format) {
                next = candidate.shelf;
                if ((region = next.reserve(width, height, side))) {
                    page = &candidate;
                    break;
                }
            }
        }
        if (!page) {
            auto fresh = addPage(raster.format);
            if (!fresh) {
                return std::unexpected(fresh.error());
            }
            page = *fresh;
            next = page->shelf;
            region = next.reserve(width, height, side);
        }
        const auto stride = static_cast<std::size_t>(width) * bytesPerPixel(raster.format);
        if (auto uploaded = backend.updateTexture(page->texture, *region, raster.bytes, stride); !uploaded) {
            return std::unexpected(uploaded.error());
        }
        const auto dimension = static_cast<float>(side);
        const LogicalRect uv{static_cast<float>(region->x + 1) / dimension,
                             static_cast<float>(region->y + 1) / dimension,
                             static_cast<float>(raster.width) / dimension,
                             static_cast<float>(raster.height) / dimension};
        page->entries.emplace(key, Entry{uv, raster.left, raster.top, raster.width, raster.height, std::move(face)});
        page->shelf = next;
        return page;
    }
};

GlyphAtlas::GlyphAtlas(RenderBackend& backend, AtlasProfile profile)
    : GlyphAtlas(backend, atlasBudget(profile)) {}

GlyphAtlas::GlyphAtlas(RenderBackend& backend, AtlasByteBudget budget, int pageSide)
    : impl_(std::make_unique<Impl>(Impl{backend, budget, std::clamp(pageSide, 4, 1024), false, 0, {}})) {}

GlyphAtlas::~GlyphAtlas() {
    for (const auto& page : impl_->pages) {
        static_cast<void>(impl_->backend.destroyTexture(page.texture));
    }
}

Result<void> GlyphAtlas::beginFrame() {
    if (impl_->active) {
        return fail(ErrorCode::CORE_003, "Glyph atlas frame is already open");
    }
    impl_->active = true;
    return {};
}

void GlyphAtlas::endFrame() noexcept {
    for (auto& page : impl_->pages) {
        page.pinnedAt = 0;
    }
    impl_->active = false;
}

void GlyphAtlas::invalidate() noexcept {
    impl_->pages.clear();
    impl_->active = false;
}

AtlasByteBudget GlyphAtlas::bytes() const noexcept {
    return {impl_->bytes(TextureFormat::R8), impl_->bytes(TextureFormat::RGBA8)};
}

GlyphAtlas::Usage GlyphAtlas::usage() const noexcept {
    Usage result{impl_->pages.size(), 0, 0};
    for (const auto& page : impl_->pages) {
        result.glyphs += page.entries.size();
        result.glyphRecordBytes += page.entries.size() * sizeof(decltype(page.entries)::value_type);
    }
    return result;
}

Result<void> GlyphAtlas::emit(const ShapedText& shaped, Scale scale, LogicalPoint origin, Color color,
                             DrawList& out) try {
    if (!impl_->active || !(scale.x > 0 && scale.x <= 16 && scale.y > 0 && scale.y <= 16)) {
        return fail(ErrorCode::CORE_003, "Glyph emission requires an open atlas frame and a valid scale");
    }
    // Keep earlier draws' pins while releasing pins acquired by a failed emission.
    struct PinRollback {
        std::vector<Page>& pages;
        const std::uint64_t start;
        bool committed = false;

        ~PinRollback() {
            if (!committed) {
                for (auto& page : pages) {
                    if (page.pinnedAt > start) {
                        page.pinnedAt = 0;
                    }
                }
            }
        }
    } pins{impl_->pages, impl_->tick};
    DrawList staged;
    for (const auto& glyph : shaped.glyphs) {
        const auto x = (origin.x + glyph.baseline.x) * scale.x;
        const auto y = (origin.y + glyph.baseline.y) * scale.y;
        if (!glyph.face_ || !std::isfinite(x) || !std::isfinite(y) ||
            !(glyph.size > 0 && glyph.size <= maxFontSize)) {
            return fail(ErrorCode::CORE_003, "Invalid shaped glyph");
        }
        const auto anchor = std::floor(x);
        const auto phase = static_cast<unsigned>((x - anchor) * 4);
        cairo_matrix_t matrix;
        cairo_scaled_font_get_font_matrix(glyph.face_->scaled(), &matrix);
        const auto xSize = std::hypot(matrix.xx, matrix.xy) * scale.x * 64;
        const auto ySize = std::hypot(matrix.yx, matrix.yy) * scale.y * 64;
        if (!(xSize > 0 && xSize <= maxFontSize * 16 * 64 &&
              ySize > 0 && ySize <= maxFontSize * 16 * 64)) {
            return fail(ErrorCode::RES_002, "Glyph pixel size exceeds the raster limit");
        }
        const GlyphKey key{glyph.face_->id(), glyph.index, std::max(1, static_cast<int>(std::lround(xSize))),
                           std::max(1, static_cast<int>(std::lround(ySize))), phase};
        Page* page = nullptr;
        for (auto& candidate : impl_->pages) {
            if (candidate.entries.contains(key)) {
                page = &candidate;
                break;
            }
        }
        if (!page) {
            const auto raster = rasterize(*glyph.face_, key, impl_->side);
            if (!raster) {
                return std::unexpected(raster.error());
            }
            if (raster->bytes.empty()) {
                continue;
            }
            auto stored = impl_->place(key, *raster, glyph.face_);
            if (!stored) {
                return std::unexpected(stored.error());
            }
            page = *stored;
        }
        page->lastUsed = ++impl_->tick;
        if (page->pinnedAt == 0) {
            page->pinnedAt = page->lastUsed;
        }
        const auto& entry = page->entries.at(key);
        const LogicalRect dest{(anchor + static_cast<float>(entry.left)) / scale.x,
                               (y + static_cast<float>(entry.top)) / scale.y,
                               static_cast<float>(entry.width) / scale.x,
                               static_cast<float>(entry.height) / scale.y};
        auto* run = staged.empty() ? nullptr : std::get_if<GlyphRun>(&staged.back());
        if (!run || run->atlas != page->texture) {
            const auto coverage = page->format == TextureFormat::R8 ? GlyphCoverage::R8 : GlyphCoverage::ColorRgba;
            run = &std::get<GlyphRun>(staged.emplace_back(GlyphRun{page->texture, {}, coverage}));
        }
        run->quads.push_back({dest, entry.uv, color});
    }
    out.insert(out.end(), std::make_move_iterator(staged.begin()), std::make_move_iterator(staged.end()));
    pins.committed = true;
    return {};
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::RES_002, "Could not allocate glyph atlas entries");
}

} // namespace jgt::engine
