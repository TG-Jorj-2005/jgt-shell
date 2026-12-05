#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jgt/config/config.hpp>

#include "../os/test_directory.hpp"

namespace {
namespace fs = std::filesystem;
using namespace jgt;
using namespace jgt::config;

struct Fixture {
    test::TempDirectory temp;
    test::EnvironmentVariable config{"XDG_CONFIG_HOME"};
    test::EnvironmentVariable state{"XDG_STATE_HOME"};

    os::XdgPaths paths() {
        config.set(temp.path / "config");
        state.set(temp.path / "state");
        auto result = os::XdgPaths::fromEnvironment();
        REQUIRE(result);
        return *result;
    }
};
constexpr auto defaultJson = R"({"schemaVersion":1})";
constexpr auto topBar = R"({"schemaVersion":1,"bar":{"position":"top"}})";

} // namespace

TEST_CASE("Config defaults and typed settings", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto loaded = ConfigStore(paths).load();
    REQUIRE(loaded);
    CHECK(loaded->valid());
    CHECK(loaded->source == Source::Defaults);
    CHECK(loaded->snapshot.theme == "jgt-dark");
    CHECK(loaded->snapshot.graphics.eglVendor == EglVendor::Auto);
    CHECK_FALSE(loaded->revision);
    CHECK_FALSE(fs::exists(paths.path(os::XdgDir::Config)));

    const auto parsed = validate(R"({
        "schemaVersion":1,
        "general":{"theme":"user:custom"},
        "profiles":{"graphics":{"mode":"lite"},"energy":{"mode":"eco"}},
        "bar":{"position":"left","height":40.5,"showSeconds":true},
        "dock":{"enabled":false,"pinnedApps":["x.desktop"]},
        "wallpaper":{"path":"/wallpaper.png","color":"#202020"},
        "graphics":{"softwareRendering":"allow","eglVendor":"mesa"},
        "render":{"partialRedraw":true},
        "diagnostics":{"verbosity":{"ipc":"warn"}},
        "accessibility":{"reducedMotion":true},
        "unrecognized/key~":123
    })");
    REQUIRE(parsed.valid());
    CHECK(parsed.snapshot.profile == Profile::Lite);
    CHECK(parsed.snapshot.energy == Energy::Eco);
    CHECK(parsed.snapshot.theme == "user:custom");
    CHECK(parsed.snapshot.bar.position == Edge::Left);
    CHECK(parsed.snapshot.bar.height == 40.5);
    CHECK(parsed.snapshot.bar.showSeconds);
    CHECK_FALSE(parsed.snapshot.dock.enabled);
    CHECK(parsed.snapshot.dock.pinnedApps == std::vector<std::string>{"x.desktop"});
    CHECK(parsed.snapshot.wallpaper.path == "/wallpaper.png");
    CHECK(parsed.snapshot.wallpaper.color == "#202020");
    CHECK(parsed.snapshot.graphics.softwareRendering == SoftwareRendering::Allow);
    CHECK(parsed.snapshot.graphics.eglVendor == EglVendor::Mesa);
    CHECK(parsed.snapshot.render.partialRedraw);
    CHECK(parsed.snapshot.diagnostics.verbosity.at("ipc") == Verbosity::Warn);
    CHECK(parsed.snapshot.accessibility.reducedMotion);
    REQUIRE(parsed.issues.size() == 1);
    CHECK(parsed.issues[0].pointer == "/unrecognized~1key~0");
    CHECK(parsed.issues[0].warning);
}

TEST_CASE("Config accepts the EGL vendor policy choices", "[unit][config]") {
    const auto automatic = validate(R"({"schemaVersion":1,"graphics":{"eglVendor":"auto"}})");
    REQUIRE(automatic.valid());
    CHECK(automatic.snapshot.graphics.eglVendor == EglVendor::Auto);
    const auto system = validate(R"({"schemaVersion":1,"graphics":{"eglVendor":"system"}})");
    REQUIRE(system.valid());
    CHECK(system.snapshot.graphics.eglVendor == EglVendor::System);
    CHECK_FALSE(validate(R"({"schemaVersion":1,"graphics":{"eglVendor":"nvidia"}})").valid());
}

TEST_CASE("Config merges only present monitor settings and replaces arrays", "[unit][config]") {
    const auto parsed = validate(R"({
        "schemaVersion":1,
        "bar":{"enabled":false,"position":"bottom","height":52.5,"widthPercent":85,
               "marginX":16,"edgeMargin":8,"maxWidth":960,"radius":6,
               "reserveSpace":false,"showDate":false,"showSeconds":true,
               "widgetOrder":["workspaces","privacy","clock"]},
        "dock":{"position":"top","autoHide":false,"iconSize":48,"hideDelayMs":200,
                "triggerSize":3.5,"showRunning":false,"groupWindows":false,
                "pinnedApps":["x.desktop","y.desktop"]},
        "wallpaper":{"path":"/image.png","color":"#202020"},
        "monitors":{
            "DP-1":{"bar":{"enabled":true,"height":40,"showSeconds":false,"widgetOrder":["clock"]},
                    "dock":{"enabled":false,"autoHide":true,"pinnedApps":[]},
                    "wallpaper":{"path":null}},
            "A|B|123":{"bar":{"position":"top","showDate":true},"wallpaper":{"backgroundColor":"#abcdef"}},
            "e.d/p~1":{"bar":{},"dock":{}}
        }
    })");
    REQUIRE(parsed.valid());
    const auto base = parsed.snapshot.effective("absent");
    CHECK(base.bar.widthPercent == 85);
    CHECK(base.bar.marginX == 16);
    CHECK(base.bar.edgeMargin == 8);
    CHECK(base.bar.maxWidth == 960);
    CHECK(base.bar.radius == 6);
    CHECK_FALSE(base.bar.reserveSpace);
    CHECK(base.dock.position == Edge::Top);
    CHECK(base.dock.iconSize == 48);
    CHECK(base.dock.hideDelayMs == 200);
    CHECK(base.dock.triggerSize == 3.5);
    CHECK_FALSE(base.dock.showRunning);
    CHECK_FALSE(base.dock.groupWindows);
    CHECK(parsed.snapshot.effective("e.d/p~1") == base);

    auto expected = base;
    expected.bar.enabled = true;
    expected.bar.height = 40;
    expected.bar.showSeconds = false;
    expected.bar.widgetOrder = {BarWidget::Clock};
    expected.dock.enabled = false;
    expected.dock.autoHide = true;
    expected.dock.pinnedApps.clear();
    expected.wallpaper.path.reset();
    CHECK(parsed.snapshot.effective("DP-1") == expected);

    expected = base;
    expected.bar.position = Edge::Top;
    expected.bar.showDate = true;
    expected.wallpaper.color = "#abcdef";
    CHECK(parsed.snapshot.effective("A|B|123") == expected);
}

TEST_CASE("Config enforces bar, dock and monitor bounds at their JSON pointers", "[unit][config]") {
    const auto minimum = validate(R"({"schemaVersion":1,
        "bar":{"height":32,"widthPercent":30,"marginX":0,"edgeMargin":0,"maxWidth":400,"radius":0,"widgetOrder":[]},
        "dock":{"iconSize":24,"hideDelayMs":0,"triggerSize":1}})");
    REQUIRE(minimum.valid());
    CHECK(minimum.snapshot.bar.widgetOrder.empty());
    CHECK(validate(R"({"schemaVersion":1,
        "bar":{"height":96,"widthPercent":100,"marginX":400,"edgeMargin":200,"maxWidth":7680,"radius":24},
        "dock":{"iconSize":96,"hideDelayMs":5000.0,"triggerSize":20}})").valid());
    const auto bad = validate(R"({"schemaVersion":1,
        "bar":{"height":31.9,"widthPercent":101,"marginX":401,"edgeMargin":-1,"maxWidth":399,"radius":24.1},
        "dock":{"iconSize":23.9,"hideDelayMs":350.5,"triggerSize":21,"surprise":false},
        "monitors":{"A/B~C":{"bar":{"widgetOrder":["clock","clock","not-a-widget"]},"other":{}},"":{}}})");
    REQUIRE_FALSE(bad.valid());
    for (const auto* pointer : {"/bar/height", "/bar/widthPercent", "/bar/marginX", "/bar/edgeMargin",
                                "/bar/maxWidth", "/bar/radius", "/dock/iconSize", "/dock/hideDelayMs",
                                "/dock/triggerSize", "/dock/surprise", "/monitors/",
                                "/monitors/A~1B~0C/bar/widgetOrder/1", "/monitors/A~1B~0C/bar/widgetOrder/2",
                                "/monitors/A~1B~0C/other"}) {
        CHECK(std::ranges::any_of(bad.issues, [pointer](const auto& issue) {
            return issue.pointer == pointer && !issue.warning;
        }));
    }

    constexpr auto all = R"(["branding","workspaces","focusedApp","media","tray","network","bluetooth",
                             "audio","battery","clock","notifications","power","privacy"])";
    const auto oversizedOrder = validate(std::string(R"({"schemaVersion":1,"bar":{"widgetOrder":)") + all + "}}");
    REQUIRE_FALSE(oversizedOrder.valid());
    CHECK(oversizedOrder.issues.front().pointer == "/bar/widgetOrder");
    const auto defaults = validate(defaultJson).snapshot.bar.widgetOrder;
    REQUIRE(defaults.size() == 12);
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        CHECK(defaults[i] == static_cast<BarWidget>(i));
    }

    std::string monitors = R"({"schemaVersion":1,"monitors":{)";
    for (int i = 0; i < 63; ++i) {
        monitors += "\"DP-" + std::to_string(i) + "\":{},";
    }
    const auto limit = "\"" + std::string(512, 'x');
    CHECK(validate(monitors + limit + "\":{}}}").valid());
    const auto longKey = validate(monitors + limit + "x\":{}}}");
    REQUIRE_FALSE(longKey.valid());
    CHECK(longKey.issues.front().pointer == "/monitors/" + std::string(513, 'x'));
    const auto tooMany = validate(monitors + limit + "\":{},\"extra\":{}}}");
    REQUIRE_FALSE(tooMany.valid());
    CHECK(tooMany.issues.front().pointer == "/monitors");
}

TEST_CASE("Config rejects corrupt, oversized, deeply nested and unsupported inputs", "[unit][config]") {
    CHECK_FALSE(validate("{").valid());
    CHECK_FALSE(validate(R"({"schemaVersion":1,"schemaVersion":1})").valid());
    CHECK_FALSE(validate(std::string(defaultJson).append("\0tail", 5)).valid());
    CHECK_FALSE(validate(std::string(maxBytes + 1, ' ')).valid());
    const std::string depth63 = R"({"schemaVersion":1,"nested":)" +
        std::string(63, '[') + "0" + std::string(63, ']') + "}";
    CHECK(validate(depth63).valid());
    const std::string depth64 = R"({"schemaVersion":1,"nested":)" +
        std::string(64, '[') + "0" + std::string(64, ']') + "}";
    CHECK_FALSE(validate(depth64).valid());
    const auto future = validate(R"({"schemaVersion":18446744073709551615})");
    REQUIRE_FALSE(future.valid());
    CHECK(future.issues.front().code == ErrorCode::CONFIG_003);
    CHECK(future.issues.front().pointer == "/schemaVersion");
    for (const auto version : {R"({"schemaVersion":0})", R"({"schemaVersion":1.0})", "{}"}) {
        const auto result = validate(version);
        REQUIRE_FALSE(result.valid());
        CHECK(result.issues.front().pointer == "/schemaVersion");
    }
    const auto wrong = validate(R"({"schemaVersion":1,"bar":{"height":"40"},"dock":{"pinnedApps":[3]}})");
    REQUIRE(wrong.issues.size() == 2);
    CHECK(wrong.issues[0].pointer == "/bar/height");
    CHECK(wrong.issues[1].pointer == "/dock/pinnedApps/0");
}

TEST_CASE("Config preserves invalid originals and restores last-known-good", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto directory = paths.path(os::XdgDir::Config);
    ConfigStore store(paths);
    auto revision = store.commit(topBar, {});
    REQUIRE(revision);
    REQUIRE(store.markLastKnownGood(*revision));
    const auto active = directory / "config.json";
    const std::string corrupt = "{ broken";
    REQUIRE(os::atomicWrite(active, corrupt));
    const auto inspected = store.inspect();
    REQUIRE(inspected);
    CHECK_FALSE(inspected->valid());
    CHECK(inspected->source == Source::LastKnownGood);
    CHECK(std::ranges::none_of(fs::directory_iterator(directory), [](const auto& entry) {
        return entry.path().filename().string().starts_with("config.json.invalid-");
    }));
    const auto loaded = store.load();
    REQUIRE(loaded);
    CHECK_FALSE(loaded->valid());
    CHECK(loaded->source == Source::LastKnownGood);
    CHECK(loaded->snapshot.bar.position == Edge::Top);
    bool preserved = false;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().string().starts_with("config.json.invalid-")) {
            CHECK(os::readFileBounded(entry.path(), maxBytes) == corrupt);
            preserved = true;
        }
    }
    CHECK(preserved);
    REQUIRE(store.restoreLastKnownGood());
    CHECK(os::readFileBounded(active, maxBytes) == topBar);
}

TEST_CASE("Config recovery refuses a symlinked application state directory", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    ConfigStore store(paths);
    const auto revision = store.commit(topBar, {});
    REQUIRE(revision);
    REQUIRE(store.markLastKnownGood(*revision));
    const auto directory = paths.path(os::XdgDir::State);
    const auto redirected = fixture.temp.path / "redirected";
    fs::rename(directory, redirected);
    fs::create_directory_symlink(redirected, directory);

    const auto active = paths.path(os::XdgDir::Config) / "config.json";
    REQUIRE(os::atomicWrite(active, "invalid"));
    const auto inspected = store.inspect();
    REQUIRE(inspected);
    CHECK(inspected->source == Source::Defaults);
    REQUIRE(fs::remove(active));
    CHECK_FALSE(store.restoreLastKnownGood());
    CHECK_FALSE(fs::exists(active));
}

TEST_CASE("A missing active config uses the validated last-known-good copy", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    ConfigStore store(paths);
    const auto revision = store.commit(topBar, {});
    REQUIRE(revision);
    REQUIRE(store.markLastKnownGood(*revision));
    const auto active = paths.path(os::XdgDir::Config) / "config.json";
    REQUIRE(fs::remove(active));

    for (const auto& loaded : {store.inspect(), store.load()}) {
        REQUIRE(loaded);
        CHECK(loaded->valid());
        CHECK(loaded->issues.empty());
        CHECK_FALSE(loaded->revision);
        CHECK(loaded->source == Source::LastKnownGood);
        CHECK(loaded->snapshot.bar.position == Edge::Top);
    }
    CHECK_FALSE(fs::exists(active));
}

TEST_CASE("Config detects a stale base and keeps five backups", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    ConfigStore store(paths);
    auto base = store.commit(defaultJson, {});
    REQUIRE(base);
    const auto changed = store.commit(topBar, *base);
    REQUIRE(changed);
    const auto conflict = store.commit(defaultJson, *base);
    REQUIRE_FALSE(conflict);
    CHECK(conflict.error().code == ErrorCode::CONFIG_004);
    CHECK_FALSE(store.markLastKnownGood(*base));

    base = changed;
    for (unsigned i = 0; i < 7; ++i) {
        base = store.commit(defaultJson + std::string(i, ' '), *base);
        REQUIRE(base);
    }
    const auto backups = paths.path(os::XdgDir::State) / "backups";
    CHECK(std::ranges::count_if(fs::directory_iterator(backups), [](const auto& entry) {
        return entry.path().filename().string().starts_with("backup-");
    }) == 5);
}

TEST_CASE("Config preserves an oversized file through explicit recovery", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    ConfigStore store(paths);
    const auto revision = store.commit(defaultJson, {});
    REQUIRE(revision);
    REQUIRE(store.markLastKnownGood(*revision));
    const auto directory = paths.path(os::XdgDir::Config);
    const auto bad = std::string(maxBytes + 1, 'x');
    REQUIRE(os::atomicWrite(directory / "config.json", bad));
    const auto invalid = store.load();
    REQUIRE(invalid);
    CHECK_FALSE(invalid->valid());
    CHECK(invalid->source == Source::LastKnownGood);
    REQUIRE(store.restoreLastKnownGood());
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().string().starts_with("config.json.invalid-")) {
            REQUIRE(os::readFileBounded(entry.path(), maxBytes + 1) == bad);
            return;
        }
    }
    FAIL("No oversized original was preserved");
}

TEST_CASE("Config archives an oversized invalid original independently of subsequent edits", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto directory = paths.path(os::XdgDir::Config);
    const auto active = directory / "config.json";
    REQUIRE(paths.ensureDir(os::XdgDir::Config));
    const auto original = std::string(maxBytes + 1, 'x');
    REQUIRE(os::atomicWrite(active, original));
    const auto loaded = ConfigStore(paths).load();
    REQUIRE(loaded);
    REQUIRE_FALSE(loaded->valid());
    REQUIRE(loaded->issues.size() == 1);
    {
        std::ofstream editor(active, std::ios::trunc);
        editor << defaultJson;
        REQUIRE(editor.good());
    }
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().string().starts_with("config.json.invalid-")) {
            CHECK(os::readFileBounded(entry.path(), maxBytes + 1) == original);
            return;
        }
    }
    FAIL("No oversized original was preserved");
}

TEST_CASE("Config archival is bounded across repeated launches", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto directory = paths.path(os::XdgDir::Config);
    const auto active = directory / "config.json";
    REQUIRE(paths.ensureDir(os::XdgDir::Config));
    const auto archives = [&] {
        std::vector<fs::path> found;
        for (const auto& entry : fs::directory_iterator(directory)) {
            if (entry.path().filename().string().starts_with("config.json.invalid-")) {
                found.push_back(entry.path());
            }
        }
        return found;
    };

    // An unchanged invalid file is archived once, not on every launch.
    REQUIRE(os::atomicWrite(active, "{ broken"));
    for (int launch = 0; launch < 3; ++launch) {
        const auto loaded = ConfigStore(paths).load();
        REQUIRE(loaded);
        CHECK_FALSE(loaded->valid());
    }
    CHECK(archives().size() == 1);

    // A file above the archive cap is kept as its first archiveCopyBytes only.
    REQUIRE(os::atomicWrite(active, std::string(archiveCopyBytes + 4096, 'x')));
    REQUIRE(ConfigStore(paths).load());
    const auto truncated = std::ranges::count_if(archives(), [](const auto& path) {
        return path.filename().string().ends_with("-truncated") && fs::file_size(path) == archiveCopyBytes;
    });
    CHECK(truncated == 1);

    // Distinct invalid revisions are pruned to the newest archiveKeep.
    for (std::size_t index = 0; index < archiveKeep + 2; ++index) {
        REQUIRE(os::atomicWrite(active, "{ broken " + std::to_string(index)));
        REQUIRE(ConfigStore(paths).load());
    }
    CHECK(archives().size() == archiveKeep);
}
