#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>

#include <jgt/desktop/launcher_view.hpp>
#include <jgt/theme/theme.hpp>

using namespace jgt;
using desktop::LauncherInput;
using Action = LauncherInput::Action;

namespace {

constexpr std::uint32_t escape = 0xff1b;
constexpr std::uint32_t f5 = 0xffc2;
constexpr std::uint32_t enter = 0xff0d;
constexpr std::uint32_t up = 0xff52;
constexpr std::uint32_t down = 0xff54;
constexpr std::uint32_t tab = 0xff09;
constexpr std::uint32_t shiftTab = 0xfe20;
constexpr std::uint32_t backspace = 0xff08;

} // namespace

TEST_CASE("Launcher input edits a bounded UTF-8 query", "[unit][desktop][launcher]") {
    LauncherInput input;
    CHECK(input.key('f', "f", false) == Action::Search);
    CHECK(input.key(0, "ă", false) == Action::Search);
    CHECK(input.query() == "fă");
    CHECK(input.key(0, "\x01", false) == Action::None);
    CHECK(input.key(0, "\x7f", false) == Action::None);
    CHECK(input.key(0, "\xc3", false) == Action::None);
    CHECK(input.query() == "fă");
    CHECK(input.key(backspace, {}, false) == Action::Search);
    CHECK(input.query() == "f");
    CHECK(input.key(backspace, {}, true) == Action::Search);
    CHECK(input.query().empty());
    CHECK(input.key(backspace, {}, false) == Action::None);

    const std::string block(LauncherInput::maxQueryBytes - 1, 'a');
    CHECK(input.key(0, block, false) == Action::Search);
    CHECK(input.key(0, "é", false) == Action::None);
    CHECK(input.key('b', "b", false) == Action::Search);
    CHECK(input.query().size() == LauncherInput::maxQueryBytes);
    CHECK(input.key('c', "c", false) == Action::None);
}

TEST_CASE("Launcher input navigates, activates and closes", "[unit][desktop][launcher]") {
    LauncherInput input;
    CHECK(input.key(down, {}, false) == Action::None);
    CHECK(input.key(enter, {}, false) == Action::None);
    input.setCount(3);
    CHECK(input.key(down, {}, false) == Action::Move);
    CHECK(input.key(tab, {}, false) == Action::Move);
    CHECK(input.selected() == 2);
    CHECK(input.key(down, {}, true) == Action::Move);
    CHECK(input.selected() == 0);
    CHECK(input.key(up, {}, false) == Action::Move);
    CHECK(input.selected() == 2);
    CHECK(input.key(shiftTab, {}, false) == Action::Move);
    CHECK(input.selected() == 1);
    CHECK(input.key(enter, {}, false) == Action::Activate);
    CHECK(input.key(enter, {}, true) == Action::None);
    input.setCount(1);
    CHECK(input.selected() == 0);
    CHECK(input.key(f5, {}, false) == Action::Rescan);
    CHECK(input.key(escape, {}, true) == Action::None);
    CHECK(input.key(escape, {}, false) == Action::Close);
    input.resetSelection();
    CHECK(input.key(enter, {}, false) == Action::None);
}

TEST_CASE("Launcher view pages its rows around the selection", "[unit][desktop][launcher]") {
    LauncherInput input;
    input.setCount(9);
    for (int i = 0; i < 7; ++i) REQUIRE(input.key(down, {}, false) == Action::Move);
    CHECK(input.selected() == 7);
    CHECK(input.firstVisible() == LauncherInput::visibleRows);

    theme::ThemeEngine themes;
    const desktop::Style style(themes.active());
    const engine::TextShaper shaper;
    std::array<desktop::LauncherRow, 9> rows;
    for (std::size_t i = 0; i < rows.size(); ++i) rows[i] = {"Row " + std::to_string(i), i % 2 ? "Detail" : ""};
    for (const auto mode : {desktop::LauncherMode::Universal, desktop::LauncherMode::Clipboard,
                            desktop::LauncherMode::Emoji}) {
        engine::SceneRoot scene(desktop::launcherView(shaper, style, mode, input, rows, "No results"));
        scene.layout({520, 360});
        CHECK(scene.node().id().value != 0);
    }
}
