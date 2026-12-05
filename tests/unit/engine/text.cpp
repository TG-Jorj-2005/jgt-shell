#include "../../text_corpus.hpp"

#include <jgt/engine/widgets.hpp>

#include <catch2/catch_test_macros.hpp>
#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>

using namespace jgt::engine;

namespace {

// Check advertised font coverage independently of the shaper under test.
std::string coveringFamily(std::initializer_list<FcChar32> characters, bool color = false) {
    const std::unique_ptr<FcCharSet, decltype(&FcCharSetDestroy)> charset{FcCharSetCreate(), FcCharSetDestroy};
    const std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)> pattern{FcPatternCreate(), FcPatternDestroy};
    const std::unique_ptr<FcObjectSet, decltype(&FcObjectSetDestroy)> properties{
        FcObjectSetBuild(FC_FAMILY, nullptr), FcObjectSetDestroy};
    REQUIRE(charset);
    REQUIRE(pattern);
    REQUIRE(properties);
    for (const auto character : characters) {
        REQUIRE(FcCharSetAddChar(charset.get(), character));
    }
    REQUIRE(FcPatternAddCharSet(pattern.get(), FC_CHARSET, charset.get()));
    if (color) {
        REQUIRE(FcPatternAddBool(pattern.get(), FC_COLOR, FcTrue));
    }
    const std::unique_ptr<FcFontSet, decltype(&FcFontSetDestroy)> fonts{
        FcFontList(nullptr, pattern.get(), properties.get()), FcFontSetDestroy};
    REQUIRE(fonts);
    if (fonts->nfont == 0) {
        return {};
    }
    FcChar8* family = nullptr;
    REQUIRE(FcPatternGetString(fonts->fonts[0], FC_FAMILY, 0, &family) == FcResultMatch);
    return reinterpret_cast<const char*>(family);
}

void requireFont(const jgt::test::TextSample& sample) {
    if (!jgt::test::matchFont(sample)) {
        SKIP("Required font family " << sample.family << " lacks coverage or is unavailable for " << sample.name);
    }
}

ShapedText checkShaping(const TextShaper& shaper, std::string_view sample,
                        std::string_view family = "sans-serif", std::optional<bool> rtl = false) {
    auto shaped = shaper.shape({sample, family});
    REQUIRE(shaped);
    CHECK(shaped->missingGlyphs == 0);
    REQUIRE_FALSE(shaped->glyphs.empty());
    CHECK(shaped->size.width > 0);
    CHECK(shaped->size.height > 0);
    for (const auto& glyph : shaped->glyphs) {
        CHECK(glyph.fontId != 0);
        CHECK(glyph.index != 0);
        REQUIRE(glyph.cluster < sample.size());
        CHECK(glyph.baseline.y > 0);
        if (rtl) {
            CHECK(glyph.rightToLeft == *rtl);
        }
    }
    return std::move(*shaped);
}

ShapedText checkFallback(const jgt::test::TextSample& sample, const jgt::test::TextSample& primary,
                         bool rtl = false) {
    requireFont(sample);
    requireFont(primary);

    const auto primaryMatch = jgt::test::matchFont(primary);
    REQUIRE(primaryMatch);
    FcCharSet* coverage = nullptr;
    REQUIRE(FcPatternGetCharSet(primaryMatch.get(), FC_CHARSET, 0, &coverage) == FcResultMatch);
    for (const auto cp : sample.codepoints) {
        REQUIRE_FALSE(FcCharSetHasChar(coverage, cp));
    }

    const TextShaper shaper;
    const std::string families = std::string{primary.family} + ", " + sample.family;
    const auto reference = checkShaping(shaper, primary.text, families, primary.language == std::string_view{"ar"});
    auto fallback = checkShaping(shaper, sample.text, families, rtl);
    for (const auto& glyph : fallback.glyphs) {
        if (sample.text[glyph.cluster] != ' ') {
            CHECK(glyph.fontId != reference.glyphs.front().fontId);
        }
    }
    return fallback;
}

class RecordingBackend : public RenderBackend {
public:
    struct Texture {
        TextureFormat format;
        PhysicalSize size;
    };

    struct Upload {
        TextureId texture;
        PhysicalRect rect;
        std::size_t stride;
        std::vector<std::byte> bytes;
    };

    std::map<std::uint64_t, Texture> live;
    std::vector<TextureId> created;
    std::vector<TextureId> destroyed;
    std::vector<Upload> uploaded;

    jgt::Result<TextureId> createTexture(TextureFormat format, PhysicalSize size) override {
        const TextureId texture{created.size() + 1};
        created.push_back(texture);
        live.emplace(texture.value, Texture{format, size});
        return texture;
    }

    jgt::Result<void> updateTexture(TextureId id, PhysicalRect rect, std::span<const std::byte> bytes,
                                    std::size_t stride) override {
        REQUIRE(live.contains(id.value));
        const auto texture = live.at(id.value);
        CHECK(rect.x >= 0);
        CHECK(rect.y >= 0);
        CHECK(rect.x + rect.width <= texture.size.width);
        CHECK(rect.y + rect.height <= texture.size.height);
        const auto channels = texture.format == TextureFormat::R8 ? 1U : 4U;
        CHECK(stride == static_cast<std::size_t>(rect.width) * channels);
        CHECK(bytes.size() == stride * static_cast<std::size_t>(rect.height));
        uploaded.push_back({id, rect, stride, {bytes.begin(), bytes.end()}});
        return {};
    }

    jgt::Result<void> destroyTexture(TextureId id) override {
        CHECK(live.erase(id.value) == 1);
        destroyed.push_back(id);
        return {};
    }

    jgt::Result<FramePlan> beginFrame(TargetId, const FrameInput&) override { FAIL("Unexpected frame"); }
    jgt::Result<void> draw(const FramePlan&, std::span<const DrawCommand>) override { FAIL("Unexpected draw"); }
    jgt::Result<PresentReceipt> present(FramePlan&&, std::optional<std::span<const LogicalRect>>) override {
        FAIL("Unexpected present");
    }
    void abandon(FramePlan&&) noexcept override {}
    jgt::Result<void> rebuild() override { FAIL("Unexpected rebuild"); }
    RenderStats stats() const noexcept override { return {}; }
};

bool overlaps(PhysicalRect a, PhysicalRect b) {
    return a.x < b.x + b.width && b.x < a.x + a.width &&
           a.y < b.y + b.height && b.y < a.y + a.height;
}

constexpr auto white = Color::fromStraight(1, 1, 1, 1);

} // namespace

TEST_CASE("Engine shapes Latin with Pango", "[unit][engine]") {
    requireFont(jgt::test::latin);
    checkShaping(TextShaper{}, jgt::test::latin.text);
    checkFallback(jgt::test::latin, jgt::test::arabic);
}

TEST_CASE("Engine shapes Romanian comma-below diacritics with Pango fallback", "[unit][engine]") {
    const auto shaped = checkFallback(jgt::test::romanian, jgt::test::arabic);
    for (std::size_t offset = 0; offset < jgt::test::romanian.text.size(); offset += 3) {
        CAPTURE(offset);
        CHECK(std::ranges::any_of(shaped.glyphs, [offset](const auto& glyph) {
            return glyph.cluster == offset && glyph.index != 0;
        }));
    }
}

TEST_CASE("Engine shapes Arabic with Pango fallback and right-to-left positions", "[unit][engine]") {
    requireFont(jgt::test::arabic);
    checkShaping(TextShaper{}, jgt::test::arabic.text, "sans-serif", true);
    checkFallback(jgt::test::arabic, jgt::test::latin, true);
}

TEST_CASE("Engine shapes CJK with Pango fallback", "[unit][engine]") {
    requireFont(jgt::test::cjk);
    checkShaping(TextShaper{}, jgt::test::cjk.text);
    checkFallback(jgt::test::cjk, jgt::test::latin);
}

TEST_CASE("Engine shapes emoji with Pango fallback", "[unit][engine]") {
    requireFont(jgt::test::emoji);
    checkShaping(TextShaper{}, jgt::test::emoji.text);
    checkFallback(jgt::test::emoji, jgt::test::latin);
}

TEST_CASE("Engine shapes the emoji ZWJ family as one cluster", "[unit][engine]") {
    const auto shaped = checkFallback(jgt::test::familyEmoji, jgt::test::latin);
    CHECK(std::ranges::all_of(shaped.glyphs, [](const auto& glyph) { return glyph.cluster == 0; }));
}

TEST_CASE("Engine orders mixed LTR and RTL text visually", "[unit][engine]") {
    requireFont(jgt::test::latin);
    requireFont(jgt::test::arabic);
    const auto shaped = checkShaping(TextShaper{}, jgt::test::mixedBidi, "Noto Sans, Noto Sans Arabic", {});
    // UTF-8 byte offsets from left to right, excluding the two spaces.
    constexpr std::array<std::size_t, 11> expected{0, 1, 2, 12, 10, 8, 6, 4, 15, 16, 17};
    std::vector<std::size_t> visualOrder;
    float previous = -1;
    for (const auto& glyph : shaped.glyphs) {
        if (jgt::test::mixedBidi[glyph.cluster] == ' ') {
            continue;
        }
        CHECK(glyph.rightToLeft == (glyph.cluster >= 4 && glyph.cluster <= 12));
        // A cluster can shape to several glyphs (Noto Sans Arabic draws beh's dot as an attached
        // glyph with a negative offset), so order is checked per cluster, at its first glyph.
        if (!visualOrder.empty() && visualOrder.back() == glyph.cluster) {
            continue;
        }
        CHECK(glyph.baseline.x > previous);
        previous = glyph.baseline.x;
        visualOrder.push_back(glyph.cluster);
    }
    CHECK(std::ranges::equal(visualOrder, expected));
}

TEST_CASE("Engine glyph atlas packs coverage and reuses uploads", "[unit][engine]") {
    const TextShaper shaper;
    const auto shaped = shaper.shape({"AB"});
    REQUIRE(shaped);
    REQUIRE(shaped->glyphs.size() == 2);

    RecordingBackend backend;
    constexpr int side = 64;
    constexpr std::size_t pageBytes = side * side;
    DrawList commands;
    {
        GlyphAtlas atlas(backend, {pageBytes, 0}, side);
        CHECK_FALSE(atlas.emit(*shaped, {}, {}, white, commands));
        REQUIRE(atlas.beginFrame());
        REQUIRE(atlas.emit(*shaped, {}, {}, white, commands));
        REQUIRE(commands.size() == 1);
        REQUIRE(backend.created.size() == 1);
        REQUIRE(backend.uploaded.size() == 2);
        CHECK(backend.live.begin()->second.format == TextureFormat::R8);
        CHECK(backend.live.begin()->second.size == PhysicalSize{side, side});
        const auto& run = std::get<GlyphRun>(commands.front());
        CHECK(run.coverage == GlyphCoverage::R8);
        CHECK(run.atlas == backend.created.front());
        REQUIRE(run.quads.size() == 2);
        CHECK_FALSE(overlaps(backend.uploaded[0].rect, backend.uploaded[1].rect));
        for (std::size_t i = 0; i < run.quads.size(); ++i) {
            const auto& upload = backend.uploaded[i];
            const auto& quad = run.quads[i];
            CHECK(upload.texture == run.atlas);
            CHECK(quad.uv == LogicalRect{static_cast<float>(upload.rect.x + 1) / side,
                                         static_cast<float>(upload.rect.y + 1) / side,
                                         static_cast<float>(upload.rect.width - 2) / side,
                                         static_cast<float>(upload.rect.height - 2) / side});
            CHECK(std::ranges::all_of(std::span(upload.bytes).first(upload.stride),
                                      [](auto value) { return value == std::byte{}; }));
            CHECK(std::ranges::any_of(upload.bytes, [](auto value) { return value != std::byte{}; }));
        }
        CHECK(atlas.bytes().coverage == pageBytes);
        CHECK(atlas.bytes().color == 0);
        atlas.endFrame();

        REQUIRE(atlas.beginFrame());
        REQUIRE(atlas.emit(*shaped, {}, {5, 6}, white, commands));
        atlas.endFrame();
        CHECK(backend.uploaded.size() == 2);
        CHECK(backend.destroyed.empty());
    }
    CHECK(backend.destroyed == backend.created);
    CHECK(backend.live.empty());
}

TEST_CASE("Engine glyph atlas enforces its budget and evicts the least recently used unpinned page",
          "[unit][engine]") {
    const TextShaper shaper;
    auto shaped = shaper.shape({"O", "sans-serif", 26});
    REQUIRE(shaped);
    REQUIRE(shaped->glyphs.size() == 1);
    // Quarter-pixel offsets give distinct cache entries for the same glyph.
    shaped->glyphs.front().baseline.x = 0;

    constexpr int side = 32;
    constexpr std::size_t pageBytes = side * side;
    RecordingBackend backend;
    DrawList commands;
    GlyphAtlas undersized(backend, {pageBytes - 1, 0}, side);
    REQUIRE(undersized.beginFrame());
    const auto overBudget = undersized.emit(*shaped, {}, {}, white, commands);
    REQUIRE_FALSE(overBudget);
    CHECK(overBudget.error().code == jgt::ErrorCode::RES_002);
    CHECK(undersized.bytes().coverage == 0);
    CHECK(backend.created.empty());

    {
        RecordingBackend retryBackend;
        GlyphAtlas retryAtlas(retryBackend, {pageBytes, 0}, side);
        auto twoPhases = *shaped;
        twoPhases.glyphs.push_back(shaped->glyphs.front());
        twoPhases.glyphs.back().baseline.x = 0.25F;
        REQUIRE(retryAtlas.beginFrame());
        REQUIRE_FALSE(retryAtlas.emit(twoPhases, {}, {}, white, commands));
        CHECK(commands.empty());
        REQUIRE(retryBackend.created.size() == 1);
        REQUIRE(retryAtlas.emit(*shaped, {}, {0.25F, 0}, white, commands));
        CHECK(retryBackend.destroyed == std::vector{retryBackend.created.front()});
        retryAtlas.endFrame();
        commands.clear();
    }

    GlyphAtlas atlas(backend, {2 * pageBytes, 0}, side);
    const auto emit = [&](float offset) { return atlas.emit(*shaped, {}, {offset, 0}, white, commands); };
    REQUIRE(atlas.beginFrame());
    REQUIRE(emit(0));
    REQUIRE(emit(0.25F));
    REQUIRE(backend.created.size() == 2);
    const auto oldest = backend.created[0];
    const auto retained = backend.created[1];
    const auto allPinned = emit(0.5F);
    REQUIRE_FALSE(allPinned);
    CHECK(allPinned.error().code == jgt::ErrorCode::RES_002);
    CHECK(atlas.bytes().coverage == 2 * pageBytes);
    CHECK(backend.destroyed.empty());
    CHECK(commands.size() == 2);
    atlas.endFrame();

    commands.clear();
    REQUIRE(atlas.beginFrame());
    REQUIRE(emit(0.5F));
    CHECK(backend.destroyed == std::vector{oldest});
    CHECK(atlas.bytes().coverage == 2 * pageBytes);
    REQUIRE(emit(0.25F));
    CHECK(std::get<GlyphRun>(commands.back()).atlas == retained);
    CHECK(backend.uploaded.size() == 3);
    atlas.endFrame();

    // Touch the older of the remaining entries and prove recency beats creation order.
    commands.clear();
    REQUIRE(atlas.beginFrame());
    REQUIRE(emit(0.25F));
    atlas.endFrame();
    commands.clear();
    REQUIRE(atlas.beginFrame());
    REQUIRE(emit(0.75F));
    REQUIRE(backend.destroyed.size() == 2);
    CHECK(backend.destroyed.back() == backend.created[2]);
    CHECK(atlas.bytes().coverage == 2 * pageBytes);
    atlas.endFrame();
}

TEST_CASE("Engine label emits color emoji with a separate RGBA atlas budget", "[unit][engine]") {
    const auto family = coveringFamily({U'😀'}, true);
    if (family.empty()) {
        SKIP("No installed color font such as Noto Color Emoji covers the emoji sample");
    }

    const TextShaper shaper;
    LabelStyle style;
    style.family = family;
    SceneRoot scene(std::make_unique<Label>(shaper, "😀", style));
    scene.layout({100, 40});
    RecordingBackend backend;
    constexpr int side = 64;
    constexpr std::size_t pageBytes = 4 * side * side;
    DrawList commands;

    GlyphAtlas undersized(backend, {side * side, pageBytes - 1}, side);
    REQUIRE(undersized.beginFrame());
    REQUIRE_FALSE(scene.emit(commands, &undersized));
    CHECK(commands.empty());
    CHECK(scene.needsFrame());
    CHECK(backend.created.empty());

    GlyphAtlas atlas(backend, {0, pageBytes}, side);
    REQUIRE(atlas.beginFrame());
    REQUIRE(scene.emit(commands, &atlas));
    atlas.endFrame();
    CHECK_FALSE(scene.needsFrame());
    REQUIRE(backend.created.size() == 1);
    REQUIRE(backend.uploaded.size() == 1);
    CHECK(backend.live.begin()->second.format == TextureFormat::RGBA8);
    CHECK(atlas.bytes().coverage == 0);
    CHECK(atlas.bytes().color == pageBytes);
    const auto run = std::ranges::find_if(commands, [](const auto& command) {
        return std::holds_alternative<GlyphRun>(command);
    });
    REQUIRE(run != commands.end());
    CHECK(std::get<GlyphRun>(*run).coverage == GlyphCoverage::ColorRgba);
    CHECK(std::get<GlyphRun>(*run).atlas == backend.created.front());
}
