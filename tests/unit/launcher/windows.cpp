#include <chrono>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <jgt/launcher/windows.hpp>

namespace {

using namespace jgt;
using namespace jgt::extensions;

LauncherQuery request(std::string text, std::size_t budget = 8192) {
    return {1, std::move(text), 5, budget, core::deadlineAfter(std::chrono::seconds(1))};
}

LauncherResults query(launcher::WindowsProvider& provider, LauncherQuery request) {
    std::optional<LauncherResults> results;
    REQUIRE(provider.query(std::move(request), {}, [&](Result<LauncherResults> reply) {
        REQUIRE(reply);
        results = std::move(*reply);
    }));
    REQUIRE(results);
    return std::move(*results);
}

} // namespace

TEST_CASE("Windows provider searches the current snapshot and reports stale availability", "[unit][launcher]") {
    core::Publisher<platform::CompositorSnapshot> snapshots;
    launcher::WindowsProvider provider(snapshots.observable(), {});
    CHECK(query(provider, request("")).availability == core::Availability::Unavailable);

    platform::CompositorSnapshot snapshot;
    snapshot.generation = 12;
    snapshot.windowsStale = false;
    snapshot.windows.push_back({{4, 12}, {}, "example.editor", "Private marker 48821"});
    REQUIRE(snapshots.publish(snapshot));

    const auto found = query(provider, request("marker"));
    REQUIRE(found.entries.size() == 1);
    CHECK(found.entries.front().title == "Private marker 48821");
    CHECK(found.entries.front().id == "12:4");
    CHECK(query(provider, request("EXAMPLE.EDITOR")).entries.size() == 1);
    CHECK(query(provider, request("marker", 5)).entries.empty());

    snapshot.windowsStale = true;
    REQUIRE(snapshots.publish(snapshot));
    const auto stale = query(provider, request("marker"));
    CHECK(stale.entries.empty());
    CHECK(stale.availability == core::Availability::Unavailable);
}

TEST_CASE("Windows provider revalidates the target generation before focusing", "[unit][launcher]") {
    core::Publisher<platform::CompositorSnapshot> snapshots;
    std::optional<platform::WindowId> focus;
    launcher::WindowsProvider provider(snapshots.observable(), [&](platform::WindowId id) -> Result<void> {
        focus = id;
        return {};
    });

    platform::CompositorSnapshot snapshot;
    snapshot.generation = 20;
    snapshot.windowsStale = false;
    snapshot.windows.push_back({{7, 20}, {}, "editor", "private-window-marker"});
    REQUIRE(snapshots.publish(snapshot));
    const auto found = query(provider, request("private-window-marker"));
    REQUIRE(found.entries.size() == 1);
    auto activate = [&](const std::string& id) {
        Result<ActionReceipt> reply;
        REQUIRE(provider.activate(id, {core::deadlineAfter(std::chrono::seconds(1))},
                                  [&](Result<ActionReceipt> result) { reply = std::move(result); }));
        return reply;
    };

    REQUIRE(activate(found.entries.front().id));
    CHECK(focus == platform::WindowId{7, 20});
    snapshot.generation = 21;
    snapshot.windows.front().id.generation = 21;
    REQUIRE(snapshots.publish(snapshot));
    focus.reset();
    const auto stale = activate(found.entries.front().id);
    REQUIRE_FALSE(stale);
    CHECK(stale.error().code == ErrorCode::LAUNCHER_009);
    CHECK_FALSE(stale.error().message.contains("private-window-marker"));
    CHECK_FALSE(focus);
    CHECK_FALSE(activate("021:7"));
    const auto oversized = activate(std::string(4096, '9') + ":7");
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().code == ErrorCode::LAUNCHER_009);
    CHECK_FALSE(focus);
    REQUIRE(activate("21:7"));
    CHECK(focus == platform::WindowId{7, 21});
}
