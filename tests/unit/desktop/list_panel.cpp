#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include <jgt/desktop/list_panel.hpp>

using namespace jgt;

TEST_CASE("List panel navigation wraps, pages and clamps", "[unit][desktop][list-panel]") {
    desktop::ListInput input;
    using enum desktop::ListInput::Action;
    CHECK(input.key(0xff54, "", false) == None);
    CHECK(input.key(0xff0d, "", false) == None);
    input.setCount(16);
    CHECK(input.key(0xff52, "", false) == Move); // Up
    CHECK(input.selected() == 15);
    CHECK(input.firstVisible() == 14);
    CHECK(input.key(0xff54, "", true) == Move); // Down can repeat.
    CHECK(input.selected() == 0);
    CHECK(input.key(0xfe20, "", false) == Move); // Shift+Tab
    CHECK(input.selected() == 15);
    CHECK(input.key(0xff09, "", false) == Move);
    CHECK(input.selected() == 0);
    CHECK(input.key(0xff57, "", false) == Move); // End
    CHECK(input.selected() == 15);
    CHECK(input.key(0xff50, "", false) == Move); // Home
    CHECK(input.selected() == 0);
    input.select(8);
    CHECK(input.firstVisible() == 7);
    input.setCount(3);
    CHECK(input.selected() == 2);
    input.setCount(0);
    CHECK(input.selected() == 0);
}

TEST_CASE("List panel keys repeat only for navigation and adjustment", "[unit][desktop][list-panel]") {
    desktop::ListInput input;
    input.setCount(1);
    using enum desktop::ListInput::Action;
    for (const auto key : {0xff0dU, 0xff8dU, 0x20U}) {
        CHECK(input.key(key, "", false) == Activate);
        CHECK(input.key(key, "", true) == None);
    }
    CHECK(input.key(0xff51, "", false) == Decrease);
    CHECK(input.key(0xff51, "", true) == Decrease);
    CHECK(input.key(0xff53, "", false) == Increase);
    CHECK(input.key(0xff53, "", true) == Increase);
    CHECK(input.key(0xff1b, "", false) == Close);
    CHECK(input.key(0xff1b, "", true) == None);
    for (const auto text : {"c", "C"}) {
        CHECK(input.key(0, text, false) == Cancel);
        CHECK(input.key(0, text, true) == None);
    }
    for (const auto text : {"r", "R"}) {
        CHECK(input.key(0, text, false) == Rollback);
        CHECK(input.key(0, text, true) == None);
    }
    CHECK(input.key(0, "rc", false) == None);
}

TEST_CASE("List panel focus uses the theme focus outline", "[unit][desktop][list-panel]") {
    theme::ThemeEngine themes;
    const desktop::Style normal(themes.snapshot());
    const desktop::Style contrast(themes.snapshot(), {.highContrast = true});
    CHECK(desktop::rowStyle(normal, false) == normal.panel());
    const auto focused = desktop::rowStyle(normal, true);
    CHECK(focused.background == normal.color("raised"));
    CHECK(focused.border == normal.color("focus"));
    CHECK(focused.borderWidth == normal.metric("border", "focusWidth"));
    CHECK(desktop::rowStyle(contrast, true).borderWidth >= 3.0F);
    CHECK(desktop::rowStyle(contrast, true).borderWidth > focused.borderWidth);
}

TEST_CASE("List settings edit global booleans, choices and bounded numbers", "[unit][desktop][list-panel]") {
    const auto schema = config::settingsSchema();
    const auto spec = [schema](std::string_view id) -> const config::SettingSpec& {
        const auto found = std::ranges::find(schema, id, &config::SettingSpec::id);
        REQUIRE(found != schema.end());
        return *found;
    };
    using desktop::formatSetting;
    using desktop::stepSetting;

    const auto& motion = spec("accessibility.reduceMotion");
    CHECK(desktop::panelEditable(motion));
    CHECK_FALSE(desktop::panelEditable(spec("general.theme")));
    CHECK_FALSE(desktop::panelEditable(spec("dock.hideDelayMs")));
    CHECK(stepSetting(motion, false, 0) == config::SettingValue(true));
    CHECK(stepSetting(motion, true, -1) == config::SettingValue(false));
    CHECK(stepSetting(motion, false, 1) == config::SettingValue(true));
    CHECK_FALSE(stepSetting(motion, true, 1));
    CHECK(formatSetting(motion, true) == "On");
    CHECK(formatSetting(motion, false) == "Off");

    const auto& edge = spec("bar.position");
    REQUIRE(edge.perMonitor);
    CHECK(desktop::panelEditable(edge));
    const auto first = std::string(edge.choices.front());
    const auto last = std::string(edge.choices.back());
    CHECK(stepSetting(edge, first, -1) == config::SettingValue(last));
    CHECK(stepSetting(edge, last, 0) == config::SettingValue(first));
    CHECK(stepSetting(edge, last, 1) == config::SettingValue(first));
    CHECK(formatSetting(edge, first) == first);

    const auto& scale = spec("accessibility.textScale");
    CHECK(desktop::panelEditable(scale));
    CHECK(stepSetting(scale, 1.03, 1) == config::SettingValue(1.10));
    CHECK(stepSetting(scale, 1.03, -1) == config::SettingValue(1.00));
    CHECK(stepSetting(scale, 1.99, 1) == config::SettingValue(2.00));
    CHECK_FALSE(stepSetting(scale, 0.75, -1));
    CHECK_FALSE(stepSetting(scale, 2.0, 1));
    CHECK_FALSE(stepSetting(scale, 1.0, 0));
    CHECK(formatSetting(scale, 1.1) == "1.10");

    const auto& height = spec("bar.height");
    CHECK(stepSetting(height, 40.0, 1) == config::SettingValue(41.0));
    CHECK(formatSetting(height, 40.0) == "40");
    const auto& width = spec("bar.maxWidth");
    CHECK(stepSetting(width, 1000.0, 1) == config::SettingValue(1010.0));
    CHECK(stepSetting(width, 7679.0, 1) == config::SettingValue(7680.0));
}
