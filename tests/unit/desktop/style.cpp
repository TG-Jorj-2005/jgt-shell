#include <catch2/catch_test_macros.hpp>

#include <limits>

#include <jgt/desktop/views.hpp>

using namespace jgt;

TEST_CASE("Style scales typography and clamps the text scale", "[unit][desktop][style]") {
    theme::ThemeEngine themes;
    const desktop::Style base(themes.snapshot());
    const desktop::Style larger(themes.snapshot(), {.textScale = 1.5F, .highContrast = false});
    CHECK(larger.label("body").size == base.label("body").size * 1.5F);
    CHECK(desktop::Style(themes.snapshot(), {.textScale = 9.0F}).accessibility().textScale == 2.0F);
    CHECK(desktop::Style(themes.snapshot(), {.textScale = 0.1F}).accessibility().textScale == 0.75F);
    CHECK(desktop::Style(themes.snapshot(), {.textScale = std::numeric_limits<float>::quiet_NaN()})
              .accessibility().textScale == 1.0F);
    // Geometry is unchanged: only text grows.
    CHECK(larger.metric("geometry", "controlMin") == base.metric("geometry", "controlMin"));
}

TEST_CASE("High contrast promotes secondary text and outlines and makes panels opaque", "[unit][desktop][style]") {
    theme::ThemeEngine themes;
    const desktop::Style normal(themes.snapshot());
    const desktop::Style contrast(themes.snapshot(), {.textScale = 1.0F, .highContrast = true});
    REQUIRE_FALSE(normal.color("textMuted") == normal.color("text"));
    CHECK(contrast.color("textMuted") == normal.color("text"));
    CHECK(contrast.color("border") == normal.color("text"));
    CHECK(contrast.color("textDisabled") == normal.color("textMuted"));
    CHECK(contrast.color("accent") == normal.color("accent"));
    CHECK(contrast.metric("opacity", "panel") == 1.0F);
    CHECK(contrast.panel().background.a == 1.0F);
    CHECK(contrast.metric("border", "width") >= 2.0F);
    CHECK(contrast.metric("border", "focusWidth") >= 3.0F);
}

TEST_CASE("Style keeps its theme after the engine switches", "[unit][desktop][style]") {
    theme::ThemeEngine themes;
    const desktop::Style before(themes.snapshot());
    const auto background = before.color("background");
    const auto copy = before;
    REQUIRE(themes.switchTheme("builtin:jgt-light"));
    const desktop::Style after(themes.snapshot());
    REQUIRE_FALSE(after.color("background") == background);
    CHECK(before.color("background") == background);
    CHECK(copy.color("background") == background);
    CHECK(before.theme().id == "builtin:jgt-dark");
}
