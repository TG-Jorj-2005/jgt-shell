#include <algorithm>
#include <fstream>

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
