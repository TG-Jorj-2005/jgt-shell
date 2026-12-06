#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <poll.h>
#include <string>
#include <sys/inotify.h>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jgt/config/config.hpp>
#include <jgt/config/migration.hpp>
#include <jgt/config/settings.hpp>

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

TEST_CASE("Config reads the launcher terminal argv and opt-in clipboard capture", "[unit][config]") {
    const auto defaults = validate(R"({"schemaVersion":1})").snapshot;
    CHECK(defaults.launcher.terminal.empty());
    CHECK_FALSE(defaults.clipboard.enabled);
    CHECK_FALSE(defaults.clipboard.persist);
    CHECK_FALSE(defaults.clipboard.images);

    const auto single = validate(R"({"schemaVersion":1,"launcher":{"terminal":"foot"},
        "clipboard":{"enabled":true,"persist":true,"images":true}})");
    REQUIRE(single.valid());
    CHECK(single.snapshot.launcher.terminal == std::vector<std::string>{"foot"});
    CHECK(single.snapshot.clipboard.enabled);
    CHECK(single.snapshot.clipboard.persist);
    CHECK(single.snapshot.clipboard.images);

    const auto argv = validate(R"({"schemaVersion":1,"launcher":{"terminal":["/usr/bin/alacritty","-e",""]}})");
    REQUIRE(argv.valid());
    CHECK(argv.snapshot.launcher.terminal == std::vector<std::string>{"/usr/bin/alacritty", "-e", ""});
    CHECK(validate(R"({"schemaVersion":1,"launcher":{"terminal":null}})").valid());

    for (const auto* bad : {R"({"schemaVersion":1,"launcher":{"terminal":""}})",
                            R"({"schemaVersion":1,"launcher":{"terminal":[]}})",
                            R"({"schemaVersion":1,"launcher":{"terminal":["","-e"]}})",
                            R"({"schemaVersion":1,"launcher":{"terminal":["foot",3]}})",
                            R"({"schemaVersion":1,"launcher":{"terminal":"a\u0000b"}})",
                            R"({"schemaVersion":1,"clipboard":{"enabled":"yes"}})"}) {
        CAPTURE(bad);
        CHECK_FALSE(validate(bad).valid());
    }
    std::string many = R"({"schemaVersion":1,"launcher":{"terminal":["foot")";
    for (int i = 0; i < 32; ++i) many += R"(,"x")";
    CHECK_FALSE(validate(many + "]}}").valid());
}

TEST_CASE("Config reads bounded text scale and high contrast", "[unit][config]") {
    const auto defaults = validate(R"({"schemaVersion":1})").snapshot.accessibility;
    CHECK(defaults.textScale == 1.0F);
    CHECK_FALSE(defaults.highContrast);
    const auto set = validate(R"({"schemaVersion":1,"accessibility":{"textScale":1.25,"highContrast":true,
        "reduceMotion":true}})");
    REQUIRE(set.valid());
    CHECK(set.snapshot.accessibility.textScale == 1.25F);
    CHECK(set.snapshot.accessibility.highContrast);
    CHECK(validate(R"({"schemaVersion":1,"accessibility":{"textScale":0.75}})").valid());
    CHECK(validate(R"({"schemaVersion":1,"accessibility":{"textScale":2}})").valid());
    for (const auto* bad : {R"({"schemaVersion":1,"accessibility":{"textScale":0.74}})",
                            R"({"schemaVersion":1,"accessibility":{"textScale":2.01}})",
                            R"({"schemaVersion":1,"accessibility":{"textScale":"1"}})",
                            R"({"schemaVersion":1,"accessibility":{"highContrast":1}})"}) {
        CAPTURE(bad);
        CHECK_FALSE(validate(bad).valid());
    }
    const auto specs = settingsSchema();
    const auto scale = std::ranges::find(specs, "accessibility.textScale", &SettingSpec::id);
    REQUIRE(scale != specs.end());
    CHECK(scale->type == SettingType::Number);
    CHECK(scale->minimum == 0.75);
    CHECK(scale->maximum == 2.0);
    CHECK(std::ranges::find(specs, "accessibility.highContrast", &SettingSpec::id) != specs.end());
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

TEST_CASE("Config commit with a lock deadline leaves the store unchanged when the lock stays held",
          "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    ConfigStore store(paths);
    auto revision = store.commit(topBar, {});
    REQUIRE(revision);
    const auto active = paths.path(os::XdgDir::Config) / "config.json";
    {
        const auto held = os::FileLock::acquire(paths.path(os::XdgDir::Config));
        REQUIRE(held);
        const auto refused = store.commit(R"({"schemaVersion":1})", *revision, BackupStyle::Rotating,
                                          core::deadlineAfter(std::chrono::milliseconds(40)));
        REQUIRE_FALSE(refused);
        CHECK(refused.error().systemError == EWOULDBLOCK);
        CHECK(os::readFileBounded(active, maxBytes) == topBar);
    }
    CHECK(store.commit(R"({"schemaVersion":1})", *revision, BackupStyle::Rotating,
                       core::deadlineAfter(std::chrono::milliseconds(40))));
}

TEST_CASE("Config commit uses the same deadline for the backup lock", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const ConfigStore store(paths);
    const auto revision = store.commit(topBar, {});
    REQUIRE(revision);
    REQUIRE(paths.ensureDir(os::XdgDir::State));
    const auto backups = paths.path(os::XdgDir::State) / "backups";
    REQUIRE(fs::create_directory(backups));
    const auto held = os::FileLock::acquire(backups);
    REQUIRE(held);

    const auto refused = store.commit(defaultJson, *revision, BackupStyle::Rotating,
                                      core::deadlineAfter(std::chrono::milliseconds(40)));
    REQUIRE_FALSE(refused);
    CHECK(refused.error().systemError == EWOULDBLOCK);
    CHECK(refused.error().outcome == ErrorOutcome::NotApplied);
    CHECK(os::readFileBounded(paths.path(os::XdgDir::Config) / "config.json", maxBytes) == topBar);
    CHECK_FALSE(fs::exists(backups / "backup-1"));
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

TEST_CASE("Config publishes to its locked directory after the path is replaced", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const ConfigStore store(paths);
    const auto base = store.commit(defaultJson, {});
    REQUIRE(base);
    REQUIRE(paths.ensureDir(os::XdgDir::State));
    const auto backups = paths.path(os::XdgDir::State) / "backups";
    REQUIRE(fs::create_directory(backups));
    auto holdBackup = os::FileLock::acquire(backups);
    REQUIRE(holdBackup);
    const os::UniqueFd events(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    REQUIRE(events);
    REQUIRE(::inotify_add_watch(events.get(), (backups / ".lock").c_str(), IN_OPEN) >= 0);

    const auto active = paths.path(os::XdgDir::Config);
    const auto original = active.parent_path() / "original";
    auto commit = std::async(std::launch::async, [&] { return store.commit(topBar, *base); });
    pollfd event{events.get(), POLLIN, 0};
    const auto reachedBackup = ::poll(&event, 1, 2000);
    std::error_code moved;
    std::error_code replaced;
    if (reachedBackup == 1) {
        fs::rename(active, original, moved);
        fs::create_directory(active, replaced);
    }
    holdBackup = std::unexpected(Error{});
    const auto result = commit.get();

    REQUIRE(reachedBackup == 1);
    REQUIRE_FALSE(moved);
    REQUIRE_FALSE(replaced);
    REQUIRE(result);
    CHECK_FALSE(fs::exists(active / "config.json"));
    CHECK(os::readFileBounded(original / "config.json", maxBytes) == topBar);
    CHECK(os::readFileBounded(backups / "backup-1", maxBytes) == defaultJson);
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

TEST_CASE("Config keeps the active file when a recovery directory exceeds the scan budget", "[unit][config]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const ConfigStore store(paths);
    const auto base = store.commit(defaultJson, {});
    REQUIRE(base);
    const auto active = paths.path(os::XdgDir::Config) / "config.json";
    fs::path crowded;
    bool invalid = false;
    SECTION("Invalid original") {
        REQUIRE(os::atomicWrite(active, "broken"));
        crowded = active.parent_path();
        invalid = true;
    }
    SECTION("Rotating backups") {
        REQUIRE(paths.ensureDir(os::XdgDir::State));
        crowded = paths.path(os::XdgDir::State) / "backups";
        REQUIRE(fs::create_directory(crowded));
    }
    for (int index = 0; index < 4096; ++index) {
        std::ofstream(crowded / ("unrelated-" + std::to_string(index)));
    }

    if (invalid) {
        const auto loaded = store.load();
        REQUIRE(loaded);
        CHECK(std::ranges::any_of(loaded->issues, [](const auto& issue) {
            return issue.code == ErrorCode::CONFIG_002;
        }));
        CHECK(os::readFileBounded(active, maxBytes) == "broken");
    } else {
        const auto committed = store.commit(topBar, *base);
        REQUIRE_FALSE(committed);
        CHECK(committed.error().code == ErrorCode::CONFIG_002);
        CHECK(committed.error().systemError == EOVERFLOW);
        CHECK(committed.error().outcome == ErrorOutcome::NotApplied);
        CHECK(os::readFileBounded(active, maxBytes) == defaultJson);
        CHECK_FALSE(fs::exists(crowded / "backup-1"));
    }
}

TEST_CASE("Settings validate staged edits and publish only after atomic commit", "[unit][config][settings]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto active = paths.path(os::XdgDir::Config) / "config.json";
    const ConfigStore store(paths);
    REQUIRE(store.commit(R"({"schemaVersion":1,"future":{"value":[1,2]},
        "wallpaper":{"directory":"fixture.png"},"monitors":{"A.B/~1":{"bar":{"height":52}}}})", {}));
    auto model = SettingsModel::open(store);
    REQUIRE(model);
    const auto specs = settingsSchema();
    const auto barHeight = std::ranges::find(specs, "bar.height", &SettingSpec::id);
    REQUIRE(barHeight != specs.end());
    CHECK(barHeight->type == SettingType::Number);
    CHECK(barHeight->minimum == 32);
    CHECK(barHeight->maximum == 96);
    CHECK(std::get<double>(barHeight->defaultValue) == 40);
    CHECK(barHeight->descriptionKey == "settings.bar.height.description");
    CHECK_FALSE(model->set("bar.height", 100));
    CHECK_FALSE(model->set("bar.height", std::string("50")));
    CHECK_FALSE(model->set("general.theme", std::string("my-theme"), "A.B/~1"));
    CHECK_FALSE(model->set("unknown", true));
    CHECK_FALSE(model->set("bar.widgetOrder", std::vector<std::string>{"clock", "clock"}));
    REQUIRE(model->set("bar.height", 44));
    REQUIRE(model->set("wallpaper.path", std::monostate{}));
    REQUIRE(model->set("bar.showSeconds", true, "A.B/~1"));
    auto retained = model->current();
    CHECK(std::get<double>(*model->get("bar.height")) == 40);
    REQUIRE(model->apply());
    CHECK(model->current() != retained);
    CHECK(retained->bar.height == 40);
    CHECK(std::get<double>(*model->get("bar.height")) == 44);
    CHECK(std::get<double>(*model->get("bar.height", "A.B/~1")) == 52);
    CHECK(std::get<bool>(*model->get("bar.showSeconds", "A.B/~1")));
    CHECK(std::holds_alternative<std::monostate>(*model->get("wallpaper.path")));
    const auto written = os::readFileBounded(active, maxBytes);
    REQUIRE(written);
    CHECK(written->contains(R"("future":{"value":[1,2]})"));
    CHECK_FALSE(written->contains("directory"));

    retained = model->current();
    REQUIRE(model->set("shortcuts.clipboard", std::string("Super+d")));
    REQUIRE(model->set("bar.height", 45));
    const auto conflict = model->apply();
    REQUIRE_FALSE(conflict);
    CHECK(conflict.error().code == ErrorCode::SETTINGS_003);
    CHECK(model->current() == retained);
    CHECK(os::readFileBounded(active, maxBytes) == *written);
    model->revert();
    REQUIRE(model->apply());
    CHECK(model->current() == retained);

    const auto base = store.document();
    REQUIRE(base);
    REQUIRE(store.commit(topBar, base->revision));
    REQUIRE(model->set("bar.height", 49));
    const auto stale = model->apply();
    REQUIRE_FALSE(stale);
    CHECK(stale.error().code == ErrorCode::CONFIG_004);
    CHECK(model->current() == retained);
    CHECK(os::readFileBounded(active, maxBytes) == std::string(topBar));
}

TEST_CASE("Shortcut validation canonicalizes duplicates and exports a fixed niri include", "[unit][config][settings]") {
    CHECK_FALSE(normalizeShortcut("Ctrl+Alt+F12"));
    CHECK_FALSE(normalizeShortcut("Mod+Shift+e"));
    CHECK_FALSE(normalizeShortcut("Mod+Ctrl+Ctrl+Q"));
    CHECK_FALSE(normalizeShortcut("Mod+Super+Q"));
    CHECK_FALSE(normalizeShortcut("Mod+unknown_key"));
    CHECK_FALSE(normalizeShortcut("Mod+A; spawn"));
    CHECK_FALSE(normalizeShortcut("Mod+F02"));
    CHECK_FALSE(validate(R"({"schemaVersion":1,"shortcuts":{"clipboard":"shift+super+a"}})").valid());
    const auto configured = validate(R"({"schemaVersion":1,"shortcuts":{
        "launcher":"alt+ctrl+l","notifications":"Mod+N","clipboard":"Mod+V",
        "emoji":"Mod+f10","studio":"Mod+U"}})");
    REQUIRE(configured.valid());
    const auto generated = niriShortcutSnippet(configured.snapshot.shortcuts);
    const auto golden = os::readFileBounded(fs::path(__FILE__).parent_path() / "fixtures/shortcuts.kdl", 4096);
    REQUIRE(golden);
    CHECK(generated == *golden);
    CHECK(niriShortcutSnippet(validate(R"({"schemaVersion":1,"shortcuts":{"launcher":""}})").snapshot.shortcuts)
          ->find("launcher") == std::string::npos);
}

TEST_CASE("Settings keep the current snapshot when backup storage fails", "[unit][config][settings]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const ConfigStore store(paths);
    REQUIRE(store.commit(defaultJson, {}));
    std::ofstream(paths.path(os::XdgDir::State).parent_path()) << "obstruct backup directory creation";
    auto model = SettingsModel::open(store);
    REQUIRE(model);
    const auto current = model->current();
    REQUIRE(model->set("bar.height", 48));
    REQUIRE_FALSE(model->apply());
    CHECK(model->current() == current);
    const auto active = store.document();
    REQUIRE(active);
    CHECK(active->bytes == defaultJson);
}

namespace {

std::map<fs::path, os::ContentHash> treeHashes(const fs::path& directory) {
    std::map<fs::path, os::ContentHash> hashes;
    for (const auto& entry : fs::recursive_directory_iterator(directory)) {
        if (entry.is_regular_file()) {
            std::ifstream file(entry.path(), std::ios::binary);
            REQUIRE(file);
            const std::string bytes{std::istreambuf_iterator<char>(file), {}};
            const auto digest = os::hashContent(bytes);
            REQUIRE(digest);
            hashes.emplace(fs::relative(entry.path(), directory), *digest);
        }
    }
    return hashes;
}

} // namespace

TEST_CASE("QML migration previews and applies with a timestamped backup", "[unit][config][migration]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto source = fixture.temp.path / "qml";
    fs::copy(fs::path(__FILE__).parent_path() / "fixtures/qml", source, fs::copy_options::recursive);
    const auto hashes = treeHashes(source);
    REQUIRE(hashes.size() == 2);
    const auto& destination = paths.path(os::XdgDir::Config);

    const auto preview = migrateQml(paths, source);
    REQUIRE(preview);
    CHECK_FALSE(preview->applied);
    CHECK_FALSE(fs::exists(destination));
    CHECK_FALSE(fs::exists(paths.path(os::XdgDir::State)));
    CHECK(treeHashes(source) == hashes);
    for (const auto kind : {MigrationKind::Mapped, MigrationKind::Unmapped, MigrationKind::Lossy}) {
        CHECK(std::ranges::find(preview->items, kind, &MigrationItem::kind) != preview->items.end());
    }
    CHECK(std::ranges::any_of(preview->items, [](const auto& item) {
        return item.target == "bar.edgeMargin" && item.change == MigrationChange::Added;
    }));
    CHECK(std::ranges::none_of(preview->items, [](const auto& item) {
        return item.source.contains("serial") || item.target.contains("serial") || item.source.contains("private-marker");
    }));

    const ConfigStore store(paths);
    constexpr auto existing = R"({"schemaVersion":1,"bar":{"height":54,"position":"top"},"privateExtension":{}})";
    REQUIRE(store.commit(existing, {}));
    const auto before = treeHashes(destination);
    REQUIRE(migrateQml(paths, source));
    CHECK(treeHashes(destination) == before);
    const auto applied = migrateQml(paths, source, MigrationMode::Apply);
    REQUIRE(applied);
    CHECK(applied->applied);
    CHECK(treeHashes(source) == hashes);
    const auto loaded = store.inspect();
    REQUIRE(loaded);
    REQUIRE(loaded->valid());
    CHECK(loaded->snapshot.bar.height == 46);
    CHECK(loaded->snapshot.bar.edgeMargin == 16);
    CHECK(loaded->snapshot.bar.position == Edge::Top);
    CHECK(loaded->snapshot.accessibility.reducedMotion);
    CHECK(loaded->snapshot.dock.hideDelayMs == 322);
    CHECK(loaded->snapshot.dock.pinnedApps == std::vector<std::string>{"fixture.desktop", "missing.desktop"});
    CHECK(loaded->snapshot.shortcuts.chord(ShortcutAction::Launcher) == "Mod+L");
    const auto effective = loaded->snapshot.effective("display.v2/serial~fixture");
    CHECK(effective.bar.height == 52);
    CHECK(effective.bar.edgeMargin == 16);
    CHECK(effective.dock.pinnedApps.empty());

    const auto document = store.document();
    REQUIRE(document);
    CHECK(document->bytes.contains("privateExtension"));
    CHECK_FALSE(document->bytes.contains("private-marker"));
    CHECK_FALSE(document->bytes.contains("shellServerApproved"));
    CHECK_FALSE(document->bytes.contains("writeNiriInclude"));
    std::size_t backups = 0;
    for (const auto& entry : fs::directory_iterator(destination)) {
        if (entry.path().filename().string().starts_with("config.json.backup-")) {
            CHECK(os::readFileBounded(entry.path(), maxBytes) == std::string(existing));
            ++backups;
        }
    }
    CHECK(backups == 1);
    const auto unchanged = migrateQml(paths, source, MigrationMode::Apply);
    REQUIRE(unchanged);
    CHECK_FALSE(unchanged->applied);
}

TEST_CASE("QML migration rejects malformed, oversized and overlapping sources", "[unit][config][migration]") {
    Fixture fixture;
    const auto paths = fixture.paths();
    const auto source = fixture.temp.path / "qml";
    REQUIRE(fs::create_directory(source));
    const auto legacy = source / "config.json";
    for (const auto& input : std::vector<std::string>{"{", R"({"version":3})", R"({"version":2,"version":2})",
             R"({"bar":[]})", std::string(maxBytes + 1, ' ')}) {
        std::ofstream(legacy) << input;
        const auto result = migrateQml(paths, source, MigrationMode::Apply);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::MIGRATE_001);
        CHECK_FALSE(fs::exists(paths.path(os::XdgDir::Config)));
    }
    const auto overlap = migrateQml(paths, fixture.temp.path, MigrationMode::Apply);
    REQUIRE_FALSE(overlap);
    CHECK(overlap.error().code == ErrorCode::MIGRATE_002);

    std::ofstream(legacy) << R"({"version":2})";
    REQUIRE(paths.ensureDir(os::XdgDir::Config));
    fs::create_hard_link(legacy, paths.path(os::XdgDir::Config) / "config.json");
    const auto hardLink = migrateQml(paths, source, MigrationMode::Apply);
    REQUIRE_FALSE(hardLink);
    CHECK(hardLink.error().code == ErrorCode::MIGRATE_002);

    fs::remove(legacy);
    fs::create_symlink(paths.path(os::XdgDir::Config) / "config.json", legacy);
    const auto symlink = migrateQml(paths, source);
    REQUIRE_FALSE(symlink);
    CHECK(symlink.error().code == ErrorCode::MIGRATE_002);
}
