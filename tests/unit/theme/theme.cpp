#include <algorithm>
#include <fstream>
#include <set>

#include <catch2/catch_test_macros.hpp>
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
