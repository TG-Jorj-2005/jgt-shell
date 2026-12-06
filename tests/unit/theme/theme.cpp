#include <algorithm>
#include <array>
#include <barrier>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <set>
#include <sys/stat.h>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/atomic_file.hpp>
#include <jgt/theme/theme.hpp>

#include "../os/test_directory.hpp"

namespace {
using namespace jgt;
using namespace jgt::theme;
using Json = nlohmann::json;

void writeTheme(const std::filesystem::path& directory, const std::string& id,
                const std::string& parent, Json tokens = Json::object()) {
    tokens.update({{"schemaVersion", 1}, {"name", id}, {"id", "user:" + id}, {"inherits", parent}});
    std::ofstream file(directory / (id + ".json"));
    file << tokens.dump();
    REQUIRE(file.good());
}
} // namespace

TEST_CASE("Theme built-ins and semantic invalidation", "[unit][theme]") {
    test::TempDirectory temp;
    ThemeEngine engine(temp.path);
    REQUIRE(engine.active().valid());
    const auto light = engine.switchTheme("jgt-light");
    REQUIRE(light);
    CHECK(light->paint);
    CHECK_FALSE(light->layout);
    const auto unchanged = engine.switchTheme("builtin:jgt-light");
    REQUIRE(unchanged);
    CHECK_FALSE(unchanged->paint);
    CHECK_FALSE(unchanged->layout);
    writeTheme(temp.path, "larger", "builtin:jgt-light", {{"geometry", {{"iconSize", 20}}}});
    const auto layout = engine.switchTheme("user:larger");
    REQUIRE(layout);
    CHECK(layout->layout);
    CHECK(engine.active().tokens["geometry"]["iconSize"] == 20);
}

TEST_CASE("Theme inheritance rejects cycles and more than four parent edges", "[unit][theme]") {
    test::TempDirectory temp;
    ThemeEngine engine(temp.path);
    writeTheme(temp.path, "a", "user:b");
    writeTheme(temp.path, "b", "user:a");
    const auto cycle = engine.resolve("user:a");
    REQUIRE_FALSE(cycle.valid());
    REQUIRE(cycle.issues.size() == 1);
    CHECK(cycle.issues[0].pointer == "/inherits");
    writeTheme(temp.path, "a", "builtin:jgt-dark");
    writeTheme(temp.path, "c", "user:b");
    writeTheme(temp.path, "d", "user:c");
    writeTheme(temp.path, "e", "user:d");
    CHECK(engine.resolve("user:d").valid());
    const auto tooDeep = engine.switchTheme("user:e");
    REQUIRE_FALSE(tooDeep);
    CHECK(tooDeep.error().code == ErrorCode::THEME_001);
}

TEST_CASE("Theme contrast rejects unreadable colours and repairs translucent panels", "[unit][theme]") {
    test::TempDirectory temp;
    ThemeEngine engine(temp.path);
    writeTheme(temp.path, "poor-text", "builtin:jgt-dark", {{"colour", {{"text", "#202631"}}}});
    const auto poor = engine.resolve("user:poor-text");
    REQUIRE_FALSE(poor.valid());
    REQUIRE_FALSE(poor.issues.empty());
    CHECK(poor.issues.front().code == ErrorCode::THEME_002);
    CHECK(poor.issues.front().ratio < poor.issues.front().threshold);
    writeTheme(temp.path, "poor-ui", "builtin:jgt-dark", {{"colour", {{"border", "#202631"}}}});
    CHECK_FALSE(engine.resolve("user:poor-ui").valid());

    writeTheme(temp.path, "transparent", "builtin:jgt-dark", {{"opacity", {{"panel", 0.1}}}});
    const auto translucent = engine.resolve("user:transparent");
    REQUIRE(translucent.valid());
    CHECK(translucent.tokens["opacity"]["panel"] == 1);
    CHECK(std::ranges::any_of(translucent.issues, [](const auto& issue) {
        return issue.code == ErrorCode::THEME_002 && issue.whiteBackdrop;
    }));
    CHECK(engine.active().id == "builtin:jgt-dark");
}

TEST_CASE("The catalogue lists every embedded theme and each resolves without issues", "[unit][theme]") {
    const ThemeEngine engine;
    const auto catalogue = engine.catalogue();
    const std::set<std::string> expected{
        "builtin:catppuccin-frappe", "builtin:catppuccin-latte", "builtin:catppuccin-macchiato",
        "builtin:catppuccin-mocha", "builtin:dracula", "builtin:dracula-alucard",
        "builtin:everforest-dark-hard", "builtin:everforest-dark-medium", "builtin:everforest-dark-soft",
        "builtin:everforest-light-hard", "builtin:everforest-light-medium", "builtin:everforest-light-soft",
        "builtin:gruvbox-dark", "builtin:gruvbox-light", "builtin:jgt-dark", "builtin:jgt-light",
        "builtin:kanagawa-dragon", "builtin:kanagawa-lotus", "builtin:kanagawa-wave", "builtin:monochrome",
        "builtin:nord", "builtin:one-dark", "builtin:one-light", "builtin:rose-pine-dawn",
        "builtin:rose-pine-main", "builtin:rose-pine-moon", "builtin:solarized-dark",
        "builtin:solarized-light", "builtin:tokyo-night-day", "builtin:tokyo-night-moon",
        "builtin:tokyo-night-night", "builtin:tokyo-night-storm",
    };
    std::set<std::string> ids;
    REQUIRE(catalogue.size() == expected.size());
    for (const auto& entry : catalogue) {
        CAPTURE(entry.id);
        CHECK(entry.builtin);
        CHECK_FALSE(entry.name.empty());
        CHECK_FALSE(entry.family.empty());
        CHECK_FALSE(entry.variant.empty());
        CHECK(ids.insert(entry.id).second);
        const auto resolved = engine.resolve(entry.id);
        REQUIRE(resolved.valid());
        CHECK(resolved.issues.empty());
        CHECK(resolved.tokens.at("appearance") == entry.appearance);
    }
    CHECK(ids == expected);
}

TEST_CASE("The catalogue validates user attribution and built-in inheritance", "[unit][theme]") {
    test::TempDirectory temp;
    ThemeEngine engine(temp.path);
    const auto builtin = engine.resolve("builtin:catppuccin-mocha");
    const Json attribution{{"family", "Local"}, {"variant", "Large"},
                           {"repo", "example/local"}, {"revision", "1"}, {"licence", "MIT"},
                           {"author", "Fixture Author"},
                           {"adjustments", Json::array({{{"role", "border"}, {"upstreamName", "overlay2"},
                                                         {"mixTarget", "text"}, {"ratio", 0.1}}})}};
    writeTheme(temp.path, "derived", builtin.id,
               {{"geometry", {{"iconSize", 20}}}, {"attribution", attribution}});
    writeTheme(temp.path, "plain", builtin.id);
    writeTheme(temp.path, "unknown", builtin.id, {{"attribution", {{"unknown", "value"}}}});
    auto invalid = attribution;
    invalid["adjustments"][0]["ratio"] = 2;
    writeTheme(temp.path, "bad-adjustment", builtin.id, {{"attribution", invalid}});
    writeTheme(temp.path, "long-revision", builtin.id,
               {{"attribution", {{"revision", std::string(129, 'a')}}}});
    {
        std::ofstream file(temp.path / "catppuccin-mocha.json");
        file << R"({"schemaVersion":1,"id":"builtin:catppuccin-mocha","name":"Impersonator",
                    "inherits":"builtin:jgt-light"})";
    }
    REQUIRE(builtin.valid());
    const auto derived = engine.resolve("user:derived");
    REQUIRE(derived.valid());
    CHECK(derived.tokens.at("colour") == builtin.tokens.at("colour"));
    CHECK(derived.tokens.at("geometry").at("iconSize") == 20);
    CHECK_FALSE(derived.tokens.contains("attribution"));
    CHECK_FALSE(engine.resolve("user:catppuccin-mocha").valid());
    CHECK(engine.resolve(builtin.id).tokens == builtin.tokens);
    for (const auto id : {"user:unknown", "user:bad-adjustment", "user:long-revision"}) {
        const auto invalidTheme = engine.resolve(id);
        CHECK_FALSE(invalidTheme.valid());
        REQUIRE_FALSE(invalidTheme.issues.empty());
        CHECK(invalidTheme.issues.front().pointer.starts_with("/attribution/"));
    }

    const auto catalogue = engine.catalogue();
    REQUIRE(catalogue.size() == 34);
    const auto entry = std::ranges::find(catalogue, "user:derived", &ThemeInfo::id);
    REQUIRE(entry != catalogue.end());
    CHECK_FALSE(entry->builtin);
    CHECK(entry->name == "derived");
    CHECK(entry->family == "Local");
    CHECK(entry->variant == "Large");
    CHECK(entry->appearance == "dark");
    CHECK(entry->attribution.repo == "example/local");
    CHECK(entry->attribution.revision == "1");
    CHECK(entry->attribution.licence == "MIT");
    CHECK(entry->attribution.adjustmentCount == 1);
    CHECK(entry->attribution.author == "Fixture Author");
    const auto plain = std::ranges::find(catalogue, "user:plain", &ThemeInfo::id);
    REQUIRE(plain != catalogue.end());
    CHECK(plain->family.empty());
    CHECK(plain->attribution.repo.empty());
}

TEST_CASE("The catalogue is capped at 256 entries and retains all built-ins", "[unit][theme]") {
    test::TempDirectory temp;
    for (int i = 1260; i >= 1000; --i) {
        writeTheme(temp.path, std::to_string(i), "builtin:jgt-dark");
    }
    const auto catalogue = ThemeEngine(temp.path).catalogue();
    REQUIRE(catalogue.size() == 256);
    CHECK(std::ranges::count(catalogue, true, &ThemeInfo::builtin) == 32);
    CHECK(std::ranges::is_sorted(catalogue, {}, &ThemeInfo::id));
    CHECK(catalogue.back().id == "user:1223");
}

TEST_CASE("Invalid theme files count toward the catalogue validation budget", "[unit][theme]") {
    test::TempDirectory temp;
    for (unsigned index = 1000; index < 1300; ++index) {
        std::ofstream file(temp.path / (std::to_string(index) + ".json"));
        file << "{invalid json";
    }
    writeTheme(temp.path, "sentinel", "builtin:jgt-dark");
    ThemeEngine engine(temp.path);
    CHECK(engine.catalogue().size() == 32);
    CHECK(engine.resolve("user:sentinel").valid());
}

TEST_CASE("Rollback restores the last active snapshot and computes its diff", "[unit][theme]") {
    test::TempDirectory temp;
    ThemeEngine engine(temp.path);
    CHECK_FALSE(engine.rollback());
    writeTheme(temp.path, "larger", "builtin:tokyo-night-storm",
               {{"geometry", {{"iconSize", 20}}}, {"motion", {{"enterMs", 200}}}});
    REQUIRE(engine.switchTheme("user:larger"));
    const auto old = engine.active();
    REQUIRE(engine.switchTheme("builtin:jgt-light"));
    REQUIRE(engine.switchTheme("jgt-light"));
    CHECK_FALSE(engine.switchTheme("builtin:missing"));
    std::filesystem::remove(temp.path / "larger.json");
    const auto rollback = engine.rollback();
    REQUIRE(rollback);
    CHECK(rollback->paint);
    CHECK(rollback->layout);
    CHECK(rollback->motion);
    CHECK(engine.active().id == old.id);
    CHECK(engine.active().tokens == old.tokens);
    CHECK_FALSE(engine.rollback());
}

namespace {
void writeBytes(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream file(path);
    file << bytes;
    REQUIRE(file.good());
}

std::string readBytes(const std::filesystem::path& path) {
    std::ifstream file(path);
    REQUIRE(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

void refreshChecksum(Json& record) {
    record.erase("sha256");
    const auto hash = os::hashContent(record.dump());
    REQUIRE(hash);
    constexpr std::string_view hex = "0123456789abcdef";
    std::string checksum;
    for (const auto byte : *hash) {
        checksum.push_back(hex[byte >> 4]);
        checksum.push_back(hex[byte & 15]);
    }
    record["sha256"] = checksum;
}

constexpr auto activeState = "theme-active.json";
constexpr auto recoveryState = "theme-last-known-good.json";
} // namespace

TEST_CASE("Theme state restores a self-contained custom selection and a previous backup", "[unit][theme]") {
    test::TempDirectory registry;
    test::TempDirectory state;
    writeTheme(registry.path, "parent", "builtin:jgt-dark", {{"geometry", {{"radius", 7}}}});
    writeTheme(registry.path, "custom", "user:parent",
               {{"attribution", {{"author", "Fixture Author"}, {"licence", "MIT"}}}});
    ThemeEngine engine(registry.path, state.path);
    CHECK(engine.startupDiagnostic().source == StartupSource::BuiltinDefault);
    REQUIRE(engine.startupDiagnostic().activeError);
    CHECK(engine.startupDiagnostic().activeError->code == ErrorCode::THEME_001);
    REQUIRE(engine.startupDiagnostic().lastKnownGoodError);
    CHECK_FALSE(std::filesystem::exists(state.path / activeState));
    REQUIRE(engine.switchTheme("jgt-light"));
    REQUIRE(engine.switchTheme("user:custom"));

    const auto activeBytes = readBytes(state.path / activeState);
    const auto record = Json::parse(activeBytes);
    CHECK(record.at("schemaVersion") == 1);
    CHECK(record.at("id") == "user:custom");
    CHECK(record.at("sha256").get<std::string>().size() == 64);
    CHECK_FALSE(record.at("document").contains("inherits"));
    CHECK(record.at("document").at("attribution").at("author") == "Fixture Author");
    std::filesystem::remove(registry.path / "parent.json");
    std::filesystem::remove(registry.path / "custom.json");

    const ThemeEngine restarted(registry.path, state.path);
    CHECK(restarted.startupDiagnostic().source == StartupSource::Active);
    CHECK_FALSE(restarted.startupDiagnostic().activeError);
    CHECK(restarted.active().id == "user:custom");
    CHECK(restarted.active().styles.at("button").at("radius") == 7);

    auto invalidDocument = record;
    invalidDocument["document"]["colour"]["text"] = "#202631";
    refreshChecksum(invalidDocument);
    writeBytes(state.path / activeState, invalidDocument.dump());
    const ThemeEngine afterInvalidDocument({}, state.path);
    CHECK(afterInvalidDocument.startupDiagnostic().source == StartupSource::LastKnownGood);
    REQUIRE(afterInvalidDocument.startupDiagnostic().activeError);
    CHECK(afterInvalidDocument.startupDiagnostic().activeError->code == ErrorCode::THEME_001);
    CHECK(afterInvalidDocument.active().id == "builtin:jgt-light");

    // Restore the exact record to continue exercising the original writer's rollback.
    writeBytes(state.path / activeState, activeBytes);
    REQUIRE(engine.switchTheme("jgt-dark"));
    test::TempDirectory backupOnly;
    writeBytes(backupOnly.path / recoveryState, readBytes(state.path / recoveryState));
    const ThemeEngine recovered({}, backupOnly.path);
    CHECK(recovered.startupDiagnostic().source == StartupSource::LastKnownGood);
    CHECK(recovered.active().id == "user:custom");
    REQUIRE(engine.rollback());
    CHECK(ThemeEngine(registry.path, state.path).active().id == "user:custom");
    CHECK_FALSE(engine.rollback());
}

TEST_CASE("Theme startup falls back through missing, truncated, corrupt and wrong-version records", "[unit][theme]") {
    test::TempDirectory state;
    ThemeEngine engine({}, state.path);
    REQUIRE(engine.switchTheme("jgt-light"));
    REQUIRE(engine.switchTheme("nord"));

    const auto activePath = state.path / activeState;
    const auto backupPath = state.path / recoveryState;
    const auto live = readBytes(activePath);
    const auto saved = readBytes(backupPath);
    const auto damage = [](const std::filesystem::path& path, const std::string& bytes, int mode) {
        if (mode == 0) {
            REQUIRE(std::filesystem::remove(path));
        } else if (mode == 1) {
            writeBytes(path, bytes.substr(0, bytes.size() / 2));
        } else {
            auto record = Json::parse(bytes);
            if (mode == 2) {
                record["id"] = "builtin:dracula";
            } else if (mode == 3) {
                record["id"] = "builtin:missing";
                refreshChecksum(record);
            } else {
                record["schemaVersion"] = 2;
                refreshChecksum(record);
            }
            writeBytes(path, record.dump());
        }
    };
    for (int mode = 0; mode < 5; ++mode) {
        CAPTURE(mode);
        writeBytes(activePath, live);
        writeBytes(backupPath, saved);
        damage(activePath, live, mode);
        ThemeEngine recovered({}, state.path);
        CHECK(recovered.startupDiagnostic().source == StartupSource::LastKnownGood);
        REQUIRE(recovered.startupDiagnostic().activeError);
        CHECK(recovered.startupDiagnostic().activeError->code == ErrorCode::THEME_001);
        CHECK_FALSE(recovered.startupDiagnostic().lastKnownGoodError);
        CHECK(recovered.active().id == "builtin:jgt-light");

        damage(backupPath, saved, mode);
        ThemeEngine fallback({}, state.path);
        CHECK(fallback.startupDiagnostic().source == StartupSource::BuiltinDefault);
        REQUIRE(fallback.startupDiagnostic().lastKnownGoodError);
        CHECK(fallback.startupDiagnostic().lastKnownGoodError->code == ErrorCode::THEME_001);
        CHECK(fallback.active().id == "builtin:jgt-dark");
    }

    writeBytes(activePath, "truncated");
    ThemeEngine recovery({}, state.path);
    REQUIRE(recovery.switchTheme("jgt-dark"));
    CHECK(ThemeEngine({}, state.path).startupDiagnostic().source == StartupSource::Active);
    bool activeArchived = false;
    bool backupArchived = false;
    for (const auto& entry : std::filesystem::directory_iterator(state.path)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("theme-active.json.invalid-")) {
            CHECK(readBytes(entry.path()) == "truncated");
            activeArchived = true;
        } else if (name.starts_with("theme-last-known-good.json.invalid-")) {
            CHECK(Json::parse(readBytes(entry.path())).at("schemaVersion") == 2);
            backupArchived = true;
        }
    }
    CHECK(activeArchived);
    CHECK(backupArchived);
}

TEST_CASE("Theme switches reject invalid candidates and conflicting state writes atomically", "[unit][theme]") {
    test::TempDirectory registry;
    test::TempDirectory state;
    ThemeEngine engine(registry.path, state.path);
    REQUIRE(engine.switchTheme("jgt-light"));
    const auto old = engine.snapshot();
    const auto persisted = readBytes(state.path / activeState);
    unsigned notifications = 0;
    auto subscribed = engine.subscribe(TokenGroup::Colours, [&](const auto&) { ++notifications; });
    REQUIRE(subscribed);

    writeTheme(registry.path, "invalid", "builtin:jgt-dark", {{"colour", {{"text", "#202631"}}}});
    const auto rejected = engine.switchTheme("user:invalid");
    REQUIRE_FALSE(rejected);
    CHECK(rejected.error().code == ErrorCode::THEME_002);
    CHECK(engine.snapshot() == old);
    CHECK(readBytes(state.path / activeState) == persisted);

    const auto backup = state.path / recoveryState;
    REQUIRE(std::filesystem::remove(backup));
    REQUIRE(std::filesystem::create_directory(backup));
    CHECK_FALSE(engine.switchTheme("nord"));
    CHECK(engine.snapshot() == old);
    CHECK(readBytes(state.path / activeState) == persisted);
    CHECK(notifications == 0);
    REQUIRE(std::filesystem::remove(backup));

    ThemeEngine writer(registry.path, state.path);
    REQUIRE(writer.switchTheme("nord"));
    CHECK_FALSE(engine.switchTheme("dracula"));
    CHECK(engine.snapshot() == old);
    CHECK(notifications == 0);
    CHECK(ThemeEngine(registry.path, state.path).active().id == "builtin:nord");
}

TEST_CASE("Theme repairs oversized state without replacing a newer valid selection", "[unit][theme]") {
    test::TempDirectory state;
    const auto active = state.path / activeState;
    const auto recovery = state.path / recoveryState;
    const std::string oversized(300 * 1024, 'x');
    writeBytes(active, oversized);
    writeBytes(recovery, oversized);
    ThemeEngine engine({}, state.path);
    ThemeEngine stale({}, state.path);
    const auto& startup = engine.startupDiagnostic();
    CHECK(startup.source == StartupSource::BuiltinDefault);
    REQUIRE(startup.activeError);
    REQUIRE(startup.lastKnownGoodError);
    CHECK(startup.activeError->systemError == EFBIG);
    CHECK(startup.lastKnownGoodError->systemError == EFBIG);
    CHECK(std::filesystem::file_size(active) == oversized.size());

    REQUIRE(engine.switchTheme("nord"));
    REQUIRE_FALSE(stale.switchTheme("jgt-light"));
    CHECK(stale.active().id == "builtin:jgt-dark");
    CHECK(ThemeEngine({}, state.path).active().id == "builtin:nord");

    for (const auto* record : {activeState, recoveryState}) {
        const auto prefix = std::string(record) + ".invalid-";
        const auto archives = std::ranges::count_if(std::filesystem::directory_iterator(state.path),
            [&](const auto& entry) {
                const auto name = entry.path().filename().string();
                if (!name.starts_with(prefix)) return false;
                CHECK(name.ends_with("-truncated"));
                const auto bytes = readBytes(entry.path());
                CHECK(bytes.size() == 256 * 1024 + 512);
                CHECK(oversized.starts_with(bytes));
                return true;
            });
        CHECK(archives == 1);
    }
}

TEST_CASE("Theme revisions notify exactly the changed token groups", "[unit][theme]") {
    test::TempDirectory registry;
    ThemeEngine engine(registry.path);
    struct Change {
        TokenGroup group;
        Json override;
    };
    const std::array changes{
        Change{TokenGroup::Colours, {{"colour", {{"shadow", "#010203"}}}}},
        Change{TokenGroup::Typography, {{"typography", {{"roles", {{"body", {{"size", 16}}}}}}}}},
        Change{TokenGroup::Spacing, {{"spacing", {{"md", 13}}}}},
        Change{TokenGroup::Radii, {{"geometry", {{"panelRadius", 15}}}}},
        Change{TokenGroup::Motion, {{"motion", {{"enterMs", 200}}}}},
        Change{TokenGroup::Opacity, {{"opacity", {{"overlay", 0.8}}}}},
        Change{TokenGroup::Effects, {{"effects", {{"blur", true}}}}},
    };
    std::array<unsigned, changes.size()> calls{};
    std::vector<core::Subscription> subscriptions;
    for (std::size_t index = 0; index < changes.size(); ++index) {
        auto handle = engine.subscribe(changes[index].group, [&, index](const auto& revision) {
            ++calls[index];
            CHECK(revision.value == engine.snapshot());
        });
        REQUIRE(handle);
        subscriptions.push_back(std::move(*handle));
    }
    const auto initial = engine.snapshot();
    for (std::size_t index = 0; index < changes.size(); ++index) {
        CAPTURE(index);
        calls.fill(0);
        writeTheme(registry.path, "changed", "builtin:jgt-dark", changes[index].override);
        const auto diff = engine.switchTheme("user:changed");
        REQUIRE(diff);
        CHECK(diff->snapshot == engine.snapshot());
        CHECK(diff->snapshot->revision == initial->revision + 2 * index + 1);
        for (std::size_t other = 0; other < changes.size(); ++other) {
            CHECK(diff->changed(changes[other].group) == (index == other));
            CHECK(calls[other] == (index == other ? 1u : 0u));
        }
        REQUIRE(engine.rollback());
        CHECK(engine.active().tokens == initial->theme.tokens);
    }
    CHECK(initial->theme.id == "builtin:jgt-dark");
    CHECK(initial->revision < engine.snapshot()->revision);
}

TEST_CASE("Theme styles resolve role overrides and reject invalid inheritance", "[unit][theme]") {
    test::TempDirectory registry;
    ThemeEngine engine(registry.path);
    Json styles{
        {"a", {{"tokens", {{"radius", "panelRadius"}, {"foreground", "textMuted"}}}}},
        {"b", {{"inherits", "a"}, {"tokens", {{"radius", "radius"}}}}},
        {"c", {{"inherits", "b"}}}, {"d", {{"inherits", "c"}}}, {"e", {{"inherits", "d"}}},
    };
    writeTheme(registry.path, "styles", "builtin:jgt-dark", {{"styles", styles}});
    const auto resolved = engine.resolve("user:styles");
    REQUIRE(resolved.valid());
    CHECK(resolved.styles.at("e").at("radius") == resolved.tokens.at("geometry").at("radius"));
    CHECK(resolved.styles.at("e").at("foreground") == resolved.tokens.at("colour").at("textMuted"));
    CHECK(resolved.styles.contains("bar"));
    CHECK(resolved.styles.contains("tooltip"));

    const auto applied = engine.switchTheme("user:styles");
    REQUIRE(applied);
    CHECK(applied->radii);
    CHECK(applied->colours);
    CHECK_FALSE(applied->spacing);

    SECTION("too many edges") { styles["f"] = {{"inherits", "e"}}; }
    SECTION("cycle") { styles["a"]["inherits"] = "b"; }
    SECTION("missing style") { styles["a"]["inherits"] = "missing"; }
    SECTION("unknown token role") { styles["a"]["tokens"]["radius"] = "iconSize"; }
    writeTheme(registry.path, "bad-styles", "builtin:jgt-dark", {{"styles", styles}});
    const auto invalid = engine.resolve("user:bad-styles");
    REQUIRE_FALSE(invalid.valid());
    REQUIRE_FALSE(invalid.issues.empty());
    CHECK(invalid.issues.back().pointer == "/styles");
}

TEST_CASE("Theme import validates bounds and export preserves portable metadata", "[unit][theme]") {
    test::TempDirectory registry;
    test::TempDirectory staging;
    ThemeEngine engine(registry.path);
    Json overrides{{"attribution", {{"author", "Fixture Author"}, {"licence", "MIT"}}}};
    overrides["styles"]["panel"]["tokens"]["padding"] = "lg";
    writeTheme(staging.path, "candidate", "builtin:jgt-dark", overrides);
    const auto input = staging.path / "candidate.json";
    const auto original = readBytes(input);
    const auto imported = engine.importTheme(input);
    REQUIRE(imported);
    CHECK(std::filesystem::is_empty(registry.path));
    CHECK(engine.active().id == "builtin:jgt-dark");

    const auto exported = engine.exportTheme(*imported);
    REQUIRE(exported);
    REQUIRE(engine.exportTheme(*imported) == *exported);
    const auto document = Json::parse(*exported);
    CHECK_FALSE(document.contains("inherits"));
    CHECK(document.at("attribution").at("licence") == "MIT");
    CHECK(document.at("attribution").at("author") == "Fixture Author");
    CHECK(readBytes(input) == original);
    const auto directory = os::openStorageDirectory(registry.path);
    REQUIRE(directory);
    const auto deadline = core::deadlineAfter(std::chrono::seconds(5));
    REQUIRE(engine.installTheme(*imported, directory->get(), {deadline, 256, {}}));
    CHECK_FALSE(engine.installTheme(*imported, directory->get(), {deadline, 256, {}}));
    struct stat status {};
    REQUIRE(::stat((registry.path / "candidate.json").c_str(), &status) == 0);
    CHECK((status.st_mode & 0777) == 0600);
    CHECK(engine.resolve("user:candidate").styles == imported->styles);

    writeBytes(input, original + std::string(256 * 1024 - original.size(), ' '));
    REQUIRE(engine.importTheme(input));
    writeBytes(input, original + std::string(256 * 1024 + 1 - original.size(), ' '));
    CHECK_FALSE(engine.importTheme(input));
    writeBytes(input, std::string(17, '[') + std::string(17, ']'));
    CHECK_FALSE(engine.importTheme(input));
    writeBytes(input, R"({"schemaVersion":1,"id":"user:duplicate","id":"user:duplicate","name":"Fixture"})");
    CHECK_FALSE(engine.importTheme(input));
    writeTheme(staging.path, "candidate", "builtin:jgt-dark", {{"colour", {{"text", "#202631"}}}});
    const auto inaccessible = engine.importTheme(input);
    REQUIRE_FALSE(inaccessible);
    CHECK(inaccessible.error().code == ErrorCode::THEME_003);
    writeTheme(staging.path, "candidate", "builtin:jgt-dark", {{"spacing", {{"xs", 13}}}});
    CHECK_FALSE(engine.importTheme(input));

    std::filesystem::create_symlink(input, staging.path / "alias.json");
    CHECK_FALSE(engine.importTheme(staging.path / "alias.json"));
    writeBytes(staging.path / "export.json", *exported);
    const auto roundtrip = engine.importTheme(staging.path / "export.json");
    REQUIRE(roundtrip);
    CHECK(engine.exportTheme(*roundtrip) == *exported);
}

TEST_CASE("Theme installation refuses a full registry or a cancelled publish", "[unit][theme]") {
    test::TempDirectory registry;
    test::TempDirectory staging;
    ThemeEngine engine(registry.path);
    writeTheme(staging.path, "candidate", "builtin:jgt-dark");
    const auto candidate = engine.importTheme(staging.path / "candidate.json");
    REQUIRE(candidate);
    const auto directory = os::openStorageDirectory(registry.path);
    REQUIRE(directory);

    SECTION("quota reached") {
        for (std::size_t index = 0; index < 256; ++index) {
            writeBytes(registry.path / (std::to_string(index) + ".json"), "{}");
        }
        const auto result = engine.installTheme(*candidate, directory->get(),
            {core::deadlineAfter(std::chrono::seconds(5)), 256, {}});
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::THEME_003);
        CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    }
    SECTION("cancelled before publication") {
        const auto result = engine.installTheme(*candidate, directory->get(),
            {core::deadlineAfter(std::chrono::seconds(5)), 256, [] { return true; }});
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::CORE_003);
        CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    }
    CHECK_FALSE(std::filesystem::exists(registry.path / "candidate.json"));
}

TEST_CASE("Concurrent installs share the last slot in the pinned theme registry", "[unit][theme]") {
    test::TempDirectory temp;
    const auto registry = temp.path / "themes";
    const auto pinned = temp.path / "pinned";
    REQUIRE(std::filesystem::create_directory(registry));
    const auto directory = os::openStorageDirectory(registry);
    REQUIRE(directory);
    std::filesystem::rename(registry, pinned);
    REQUIRE(std::filesystem::create_directory(registry));

    ThemeEngine engine(registry);
    writeTheme(temp.path, "first", "builtin:jgt-dark");
    writeTheme(temp.path, "second", "builtin:jgt-dark");
    const auto first = engine.importTheme(temp.path / "first.json");
    const auto second = engine.importTheme(temp.path / "second.json");
    REQUIRE(first);
    REQUIRE(second);
    const InstallLimits limits{core::deadlineAfter(std::chrono::seconds(5)), 1, {}};
    std::barrier start(2);
    Result<void> firstInstall;
    std::jthread installFirst([&] {
        start.arrive_and_wait();
        firstInstall = engine.installTheme(*first, directory->get(), limits);
    });
    start.arrive_and_wait();
    const auto secondInstall = engine.installTheme(*second, directory->get(), limits);
    installFirst.join();

    REQUIRE(firstInstall.has_value() != secondInstall.has_value());
    CHECK((firstInstall ? secondInstall : firstInstall).error().message == "Installed theme quota reached");
    CHECK(std::filesystem::exists(pinned / "first.json") == firstInstall.has_value());
    CHECK(std::filesystem::exists(pinned / "second.json") == secondInstall.has_value());
    CHECK(std::filesystem::is_empty(registry));
}

TEST_CASE("Theme installation preserves uncertainty after a published file fails directory sync", "[unit][theme]") {
    test::TempDirectory registry;
    test::TempDirectory staging;
    ThemeEngine engine(registry.path);
    writeTheme(staging.path, "candidate", "builtin:jgt-dark");
    const auto candidate = engine.importTheme(staging.path / "candidate.json");
    REQUIRE(candidate);
    // O_PATH permits descriptor-relative publication and makes fsync fail with EBADF.
    const os::UniqueFd directory(::open(registry.path.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    REQUIRE(directory);
    const auto result = engine.installTheme(*candidate, directory.get(),
        {core::deadlineAfter(std::chrono::seconds(5)), 256, {}});
    REQUIRE_FALSE(result);
    CHECK(result.error().code == ErrorCode::THEME_003);
    CHECK(result.error().systemError == EBADF);
    CHECK(result.error().outcome == ErrorOutcome::DurabilityUncertain);
    CHECK(engine.resolve("user:candidate").id == candidate->id);
}

TEST_CASE("Theme preview is transient, cancellable and commits the visible revision", "[unit][theme]") {
    test::TempDirectory state;
    test::TempDirectory staging;
    ThemeEngine engine({}, state.path);
    REQUIRE(engine.switchTheme("jgt-light"));
    const auto original = readBytes(state.path / activeState);
    const auto backup = readBytes(state.path / recoveryState);
    REQUIRE(engine.preview("nord"));
    CHECK(engine.active().id == "builtin:nord");
    CHECK(readBytes(state.path / activeState) == original);
    CHECK(readBytes(state.path / recoveryState) == backup);
    CHECK(ThemeEngine({}, state.path).active().id == "builtin:jgt-light");
    CHECK_FALSE(engine.preview("missing"));
    CHECK(engine.active().id == "builtin:nord");
    REQUIRE(engine.cancelPreview());
    CHECK(engine.active().id == "builtin:jgt-light");
    CHECK_FALSE(engine.commitPreview());

    writeTheme(staging.path, "preview", "builtin:nord");
    const auto imported = engine.importTheme(staging.path / "preview.json");
    REQUIRE(imported);
    REQUIRE(engine.preview(*imported));
    const auto visible = engine.snapshot();
    CHECK(readBytes(state.path / activeState) == original);
    const auto recovery = state.path / recoveryState;
    REQUIRE(std::filesystem::remove(recovery));
    REQUIRE(std::filesystem::create_directory(recovery));
    CHECK_FALSE(engine.commitPreview());
    CHECK(engine.snapshot() == visible);
    CHECK(readBytes(state.path / activeState) == original);
    REQUIRE(std::filesystem::remove(recovery));
    const auto committed = engine.commitPreview();
    REQUIRE(committed);
    CHECK_FALSE(committed->paint);
    CHECK(committed->snapshot == visible);
    CHECK(ThemeEngine({}, state.path).active().id == "user:preview");

    REQUIRE(engine.rollback());
    CHECK(engine.active().id == "builtin:jgt-light");
    CHECK_FALSE(engine.rollback());
}
