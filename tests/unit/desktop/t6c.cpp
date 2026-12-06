#include <catch2/catch_test_macros.hpp>

#include <array>
#include <fstream>
#include <utility>

#include <jgt/desktop/dock_visibility.hpp>
#include <jgt/desktop/notification_views.hpp>
#include <jgt/desktop/wallpaper_gallery.hpp>

#include "../os/test_directory.hpp"

using namespace jgt;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

TEST_CASE("Toast stack is bounded and expires without changing notification history", "[unit][desktop][t6c]") {
    core::MonoTime now{};
    desktop::ToastStack stack([&] noexcept { return now; });
    services::NotificationState state;
    for (std::uint32_t id = 1; id <= 5; ++id) {
        auto& item = state.notifications.emplace_back();
        item.target = {id, id};
    }
    state.notifications.back().stickyToast = true;
    stack.update(state, true);
    REQUIRE(stack.visible().size() == 4);
    CHECK(stack.visible().front().id == 5);
    CHECK(stack.visible().back().id == 2);
    CHECK(stack.deadline() == now + 4s);
    now += 4s;
    stack.update(state, true);
    REQUIRE(stack.visible().size() == 1);
    CHECK(stack.visible().front().id == 5);
    CHECK_FALSE(stack.deadline());
    CHECK(state.notifications.size() == 5);
}

TEST_CASE("Toast stack respects DND and keeps critical notifications", "[unit][desktop][t6c]") {
    desktop::ToastStack stack;
    services::NotificationState state;
    auto& normal = state.notifications.emplace_back();
    normal.target = {1, 1};
    auto& critical = state.notifications.emplace_back();
    critical.target = {2, 2};
    critical.urgency = services::NotificationUrgency::Critical;
    state.doNotDisturb = true;
    stack.update(state, true);
    REQUIRE(stack.visible().size() == 1);
    CHECK(stack.visible().front().id == 2);
    stack.update(state, false);
    CHECK(stack.visible().empty());
}

TEST_CASE("Notification cards and center route user actions to the displayed target", "[unit][desktop][t6c]") {
    using namespace engine;
    theme::ThemeEngine themes;
    desktop::Style style(themes.active());
    TextShaper shaper;
    services::NotificationState state;
    state.availability = core::Availability::Available;
    auto& notification = state.notifications.emplace_back();
    notification.target = {42, 3};
    notification.summary = "Test notification";
    notification.actions = {{"default", "Open"}};
    std::vector<std::string> calls;
    const auto action = [&](auto target, std::string_view key) {
        CHECK(target == notification.target);
        calls.emplace_back(key);
    };

    const std::array targets{notification.target};
    SceneRoot toast(desktop::notificationToasts(shaper, style, state, targets, action));
    toast.layout({340, 92});
    toast.dispatch(PointerEnter{{170, 80}});
    toast.dispatch(PointerButton{PointerButtonKind::Primary, true});
    toast.dispatch(PointerButton{PointerButtonKind::Primary, false});
    CHECK(calls == std::vector<std::string>{"default"});

    SceneRoot center(desktop::notificationCenter(shaper, style, state, action,
        [&] { calls.emplace_back("dismiss-all"); }, [&] { calls.emplace_back("close"); }));
    center.layout({400, 460});
    center.focus(center.node().id());
    const KeyEvent tab{.keysym = std::to_underlying(KeySymbol::Tab), .utf8 = {}, .modifiers = {}};
    const KeyEvent enter{.keysym = std::to_underlying(KeySymbol::Enter), .utf8 = {}, .modifiers = {}};
    REQUIRE(center.dispatch(tab)); // Close
    REQUIRE(center.dispatch(tab)); // Dismiss all
    CHECK(center.dispatch(enter));
    REQUIRE(center.dispatch(tab)); // Open
    CHECK(center.dispatch(enter));
    REQUIRE(center.dispatch(tab)); // Dismiss
    CHECK(center.dispatch(enter));
    CHECK(center.dispatch(KeyEvent{.keysym = 0xff1b, .utf8 = {}, .modifiers = {}}));
    CHECK(calls == std::vector<std::string>{"default", "dismiss-all", "default", "", "close"});
}

TEST_CASE("Dock stays visible across the edge handoff and hides after its deadline", "[unit][desktop][t6c]") {
    desktop::DockVisibility dock;
    const core::MonoTime now{};
    dock.configure(true, true, 250ms);
    CHECK(dock.trigger());
    CHECK_FALSE(dock.visible());
    dock.edge(true, now);
    CHECK(dock.visible());
    dock.edge(false, now);
    dock.dock(true, now);
    CHECK_FALSE(dock.deadline());
    dock.dock(false, now);
    dock.expire(now + 249ms);
    CHECK(dock.visible());
    dock.expire(now + 250ms);
    CHECK_FALSE(dock.visible());
    dock.edge(true, now + 1s);
    dock.suppress(true);
    CHECK_FALSE(dock.trigger());
    dock.edge(true, now + 1s);
    CHECK_FALSE(dock.visible());
    dock.suppress(false);
    CHECK(dock.trigger());
    CHECK_FALSE(dock.visible());
    dock.configure(true, false, 250ms);
    CHECK(dock.visible());
    CHECK_FALSE(dock.trigger());
    dock.configure(false, false, 250ms);
    CHECK_FALSE(dock.visible());
}

TEST_CASE("Wallpaper gallery bounds reads and rejects paths outside its directory", "[unit][desktop][t6c]") {
    test::TempDirectory temporary;
    const auto gallery = temporary.path / "gallery";
    fs::create_directory(gallery);
    std::ofstream(temporary.path / "outside.png").put('x');
    std::ofstream(gallery / "good.PNG").put('x');
    std::ofstream(gallery / "huge.webp").put('x');
    fs::resize_file(gallery / "huge.webp", engine::ImageDecoder::encodedLimit + 1);
    std::ofstream(gallery / "unsupported.svg").put('x');
    fs::create_directory(gallery / "folder.jpg");
    fs::create_symlink(temporary.path / "outside.png", gallery / "escape.png");
    const auto directoryAlias = temporary.path / "alias";
    fs::create_directory_symlink(gallery, directoryAlias);
    REQUIRE(desktop::openWallpaper(gallery, "good.PNG"));
    REQUIRE(desktop::openWallpaper(gallery, gallery / "good.PNG"));
    REQUIRE(desktop::openWallpaper(gallery / "", gallery / "good.PNG"));
    CHECK_FALSE(desktop::openWallpaper(directoryAlias / "", "good.PNG"));
    CHECK_FALSE(desktop::openWallpaper(directoryAlias / ".", "good.PNG"));
    CHECK_FALSE(desktop::openWallpaper(gallery, "escape.png"));
    CHECK_FALSE(desktop::openWallpaper(gallery, "../outside.png"));
    CHECK_FALSE(desktop::openWallpaper(gallery, temporary.path / "outside.png"));
    CHECK_FALSE(desktop::openWallpaper(gallery, gallery / "folder.jpg" / ".." / "good.PNG"));
    CHECK_FALSE(desktop::openWallpaper(gallery, "huge.webp"));
    CHECK_FALSE(desktop::openWallpaper(gallery, "folder.jpg"));
    auto initial = desktop::scanWallpapers(gallery);
    REQUIRE(initial);
    CHECK(*initial == std::vector<std::string>{"good.PNG"});
    for (std::size_t n = 0; n < desktop::wallpaperScanLimit + 1; ++n)
        std::ofstream(gallery / (std::to_string(n) + ".jpg")).put('x');
    auto bounded = desktop::scanWallpapers(gallery);
    REQUIRE(bounded);
    CHECK(bounded->size() <= desktop::wallpaperScanLimit);
    CHECK(bounded->size() >= desktop::wallpaperScanLimit - 4);
}

TEST_CASE("Wallpaper thumbnail cache key identifies encoded contents", "[unit][desktop][t6c]") {
    const auto first = desktop::thumbnailKey(std::string_view{"a\0b", 3});
    const auto same = desktop::thumbnailKey(std::string_view{"a\0b", 3});
    const auto changed = desktop::thumbnailKey(std::string_view{"a\0c", 3});
    REQUIRE(first);
    REQUIRE(same);
    REQUIRE(changed);
    CHECK(first->size() == 64);
    CHECK(*first == *same);
    CHECK(*first != *changed);
}
