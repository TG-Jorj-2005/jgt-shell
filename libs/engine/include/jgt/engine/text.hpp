#pragma once

#include <limits>
#include <memory>
#include <string_view>

#include <jgt/engine/render_backend.hpp>

namespace jgt::engine {

bool validUtf8(std::string_view text) noexcept;

struct TextRequest {
    std::string_view text;
    std::string_view family = "sans-serif";
    float size = 14;
    int weight = 400;
    float maxWidth = std::numeric_limits<float>::infinity();
    bool multiline = false;
    bool ellipsize = false;
    // Zero lets wrapped text use as many lines as needed.
    unsigned maxLines = 0;
};

class FontFace;

struct PositionedGlyph {
    std::uint64_t fontId = 0;
    std::uint32_t index = 0;
    LogicalPoint baseline;
    float size = 0;
    std::size_t cluster = 0; // UTF-8 byte offset in the request.
    bool rightToLeft = false;

private:
    friend class TextShaper;
    friend class GlyphAtlas;
    std::shared_ptr<const FontFace> face_;
};

struct ShapedText {
    LogicalSize size;
    std::vector<PositionedGlyph> glyphs;
    unsigned missingGlyphs = 0;
};

class TextShaper {
public:
    TextShaper();
    ~TextShaper();
    TextShaper(const TextShaper&) = delete;
    TextShaper& operator=(const TextShaper&) = delete;

    Result<ShapedText> shape(const TextRequest&) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

enum class AtlasProfile { Lite, Balanced, Ultra };

struct AtlasByteBudget {
    std::size_t coverage;
    std::size_t color;
};

AtlasByteBudget atlasBudget(AtlasProfile) noexcept;

// The backend must outlive the atlas. Keep the frame open through submission.
class GlyphAtlas {
public:
    explicit GlyphAtlas(RenderBackend&, AtlasProfile = AtlasProfile::Balanced);
    GlyphAtlas(RenderBackend&, AtlasByteBudget, int pageSide = 512);
    ~GlyphAtlas();
    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;

    Result<void> beginFrame();
    void endFrame() noexcept;
    // Call after a backend rebuild has invalidated all texture IDs.
    void invalidate() noexcept;
    AtlasByteBudget bytes() const noexcept;
    // Glyph map storage excludes allocator overhead and atlas texture pages.
    struct Usage { std::size_t pages, glyphs, glyphRecordBytes; };
    Usage usage() const noexcept;

    Result<void> emit(const ShapedText&, Scale, LogicalPoint origin, Color, DrawList&);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jgt::engine
