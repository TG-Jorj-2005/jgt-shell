#include <jgt/desktop/views.hpp>

#include <algorithm>
#include <array>

#include <catch2/catch_test_macros.hpp>

using namespace jgt;
using namespace jgt::desktop;
using namespace jgt::engine;
using namespace std::chrono;

namespace {

class FakeBackend final : public RenderBackend {
public:
    Result<TextureId> createTexture(TextureFormat, PhysicalSize) override { return TextureId{++textures}; }
    Result<void> updateTexture(TextureId id, PhysicalRect, std::span<const std::byte>, std::size_t) override {
        CHECK(id.value > 0);
        ++uploads;
        return {};
    }
    Result<void> destroyTexture(TextureId) override { return {}; }
    Result<FramePlan> beginFrame(TargetId id, const FrameInput&) override { return FramePlan{id, 1}; }
    Result<void> draw(const FramePlan&, std::span<const DrawCommand> list) override {
        commands.assign(list.begin(), list.end());
        return {};
    }
    Result<PresentReceipt> present(FramePlan&& plan,
                                   std::optional<std::span<const LogicalRect>>) override {
        return PresentReceipt{plan.target, plan.serial, 1};
    }
    void abandon(FramePlan&&) noexcept override {}
    Result<void> rebuild() override { return {}; }
    RenderStats stats() const noexcept override { return {}; }

    unsigned textures = 0;
    unsigned uploads = 0;
    DrawList commands;
};

struct Fixture {
    theme::ThemeEngine themes;
    Style style{themes.active()};
    TextShaper shaper;
    FakeBackend backend;
    GlyphAtlas atlas{backend};
    std::vector<Intent> intents;

    IntentSink sink() { return [this](Intent value) { intents.push_back(std::move(value)); }; }

    void paint(SceneRoot& scene, PhysicalSize pixels) {
        const LogicalSize logical{static_cast<float>(pixels.width), static_cast<float>(pixels.height)};
        scene.layout(logical);
        REQUIRE(scene.needsFrame());
        const auto plan = backend.beginFrame(TargetId{1}, {pixels, {}, {}, {}, 1, {}});
        REQUIRE(plan);
        DrawList commands;
        REQUIRE(atlas.beginFrame());
        REQUIRE(scene.emit(commands, &atlas));
        REQUIRE(backend.draw(*plan, commands));
        REQUIRE(backend.present(FramePlan(*plan), {}));
        atlas.endFrame();
        CHECK_FALSE(scene.needsFrame());
        CHECK_FALSE(backend.commands.empty());
    }

    bool hasFill(Color color) const {
        return std::ranges::any_of(backend.commands, [color](const DrawCommand& command) {
            const auto* fill = std::get_if<RoundedRect>(&command);
            return fill && std::get_if<Color>(&fill->fill) && std::get<Color>(fill->fill) == color;
        });
    }
};

void click(SceneRoot& scene, LogicalPoint point) {
    scene.dispatch(PointerEnter{point});
    scene.dispatch(PointerButton{PointerButtonKind::Primary, true});
    scene.dispatch(PointerButton{PointerButtonKind::Primary, false});
}
} // namespace

TEST_CASE("Desktop bar renders output workspaces and emits focus and clock intents", "[unit][desktop]") {
    Fixture fixture;
    auto node = std::make_unique<Bar>(fixture.shaper, fixture.style, fixture.sink());
    auto& bar = *node;
    SceneRoot scene(std::move(node));
    fixture.style.apply(scene, true);

    platform::CompositorSnapshot snapshot;
    snapshot.workspacesStale = false;
    snapshot.windowsStale = false;
    snapshot.workspaces = {
        {{8, 2}, 3, {}, "DP-1", true, false},
        {{9, 2}, 1, {}, "HDMI-1", true, true},
        {{7, 2}, 2, {}, "DP-1", true, true},
    };
    snapshot.windows = {{{31, 2}, {}, "example.app", "Private title", true, false}};
    bar.update(&snapshot, "DP-1");
    bar.setTime(sys_days(2024y / February / 29) + 10h, false);
    fixture.paint(scene, {640, 40});
    CHECK(fixture.backend.uploads > 0);
    CHECK(fixture.hasFill(fixture.style.color("accent")));
    CHECK(fixture.hasFill(fixture.style.color("raised")));

    snapshot.windows.front().title = "Title changed";
    bar.update(&snapshot, "DP-1");
    CHECK_FALSE(scene.needsFrame());

    click(scene, {16, 20});
    click(scene, {58, 20});
    REQUIRE(fixture.intents.size() == 2);
    CHECK(std::get<platform::FocusWorkspace>(fixture.intents[0]).workspace == platform::WorkspaceId{7, 2});
    CHECK(std::get<platform::FocusWorkspace>(fixture.intents[1]).workspace == platform::WorkspaceId{8, 2});

    const auto clock = bar.clockBounds();
    REQUIRE(bar.pressClock({clock.x + clock.width / 2, clock.y + clock.height / 2}));
    REQUIRE(fixture.intents.size() == 3);
    CHECK(std::holds_alternative<ToggleCalendar>(fixture.intents.back()));

    bar.update(nullptr, "DP-1");
    fixture.paint(scene, {640, 40});
    click(scene, {16, 20});
    CHECK(fixture.intents.size() == 3);
}

TEST_CASE("Desktop dock groups windows and targets the most recent observed focus", "[unit][desktop]") {
    Fixture fixture;
    DockModel model;
    platform::CompositorSnapshot snapshot;
    snapshot.generation = 1;
    snapshot.windowsStale = false;
    snapshot.windows = {{{1, 1}, {}, "org.example.A", {}, false, false},
                        {{2, 1}, {}, "org.example.A", {}, true, false},
                        {{3, 1}, {}, "org.example.B", {}, false, false}};
    const std::array<std::string, 2> pins{"org.example.C", "org.example.A"};
    auto apps = model.update(&snapshot, pins);
    REQUIRE(apps.size() == 3);
    CHECK(apps[0] == DockApp{"org.example.C", {}, false});
    CHECK(apps[1] == DockApp{"org.example.A", platform::WindowId{2, 1}, true});
    snapshot.windows[1].focused = false;
    snapshot.windows[2].focused = true;
    apps = model.update(&snapshot, pins);
    CHECK(apps[1] == DockApp{"org.example.A", platform::WindowId{2, 1}, false});
    CHECK(apps[2] == DockApp{"org.example.B", platform::WindowId{3, 1}, true});

    auto node = std::make_unique<Dock>(fixture.shaper, fixture.style, fixture.sink());
    node->update(apps);
    SceneRoot scene(std::move(node));
    fixture.style.apply(scene, false);
    fixture.paint(scene, {320, 40});
    CHECK(fixture.hasFill(fixture.style.color("accent")));
    click(scene, {124, 20});
    CHECK(fixture.intents.empty());
    click(scene, {160, 20});
    REQUIRE(fixture.intents.size() == 1);
    CHECK(std::get<platform::FocusWindow>(fixture.intents.front()).window == platform::WindowId{2, 1});
}

TEST_CASE("Desktop calendar paints today and handles navigation and dismissal", "[unit][desktop]") {
    const auto grid = calendarGrid(2024y / February);
    CHECK(grid.firstWeekday == 3);
    CHECK(grid.days == 29);
    CHECK(calendarGrid(2023y / January).firstWeekday == 6);
    CHECK(calendarGrid(2023y / February).days == 28);

    Fixture fixture;
    auto node = std::make_unique<CalendarPopup>(fixture.shaper, fixture.style, fixture.sink(),
                                               2024y / February / 29);
    auto& calendar = *node;
    SceneRoot scene(std::move(node));
    fixture.style.apply(scene, true);
    REQUIRE(scene.focus(calendar.id()));
    fixture.paint(scene, {336, 284});
    CHECK(fixture.hasFill(fixture.style.color("accent")));
    REQUIRE(scene.dispatch(KeyEvent{.keysym = 0xff53, .utf8 = {}, .modifiers = {}}));
    CHECK(calendar.month() == 2024y / March);
    fixture.paint(scene, {336, 284});
    CHECK_FALSE(fixture.hasFill(fixture.style.color("accent")));
    REQUIRE(scene.dispatch(KeyEvent{.keysym = 0xff51, .utf8 = {}, .modifiers = {}}));
    CHECK(calendar.month() == 2024y / February);
    REQUIRE(scene.dispatch(KeyEvent{.keysym = 0xff1b, .utf8 = {}, .modifiers = {}}));
    REQUIRE(fixture.intents.size() == 1);
    CHECK(std::holds_alternative<CloseCalendar>(fixture.intents.front()));
}

TEST_CASE("Desktop clock aligns to the next wall clock boundary", "[unit][desktop]") {
    const auto midnight = sys_days(2024y / February / 29);
    CHECK(untilClockBoundary(midnight, false) == 1min);
    CHECK(untilClockBoundary(midnight + 59s + 900ms, false) == 100ms);
    CHECK(untilClockBoundary(midnight + 500ms, true) == 500ms);
    CHECK(untilClockBoundary(midnight - 500ms, true) == 500ms);
}
