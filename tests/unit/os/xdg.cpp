#include <sys/stat.h>

#include <jgt/os/xdg.hpp>

#include "test_directory.hpp"

using namespace jgt::os;
using namespace jgt::test;
namespace fs = std::filesystem;

TEST_CASE("XDG paths use absolute roots and standard HOME fallbacks", "[unit]") {
    TempDirectory temp;
    EnvironmentVariable home("HOME");
    EnvironmentVariable config("XDG_CONFIG_HOME");
    EnvironmentVariable state("XDG_STATE_HOME");
    EnvironmentVariable cache("XDG_CACHE_HOME");
    EnvironmentVariable data("XDG_DATA_HOME");
    EnvironmentVariable runtime("XDG_RUNTIME_DIR");
    home.set(temp.path / "home");
    config.set(temp.path / "config");
    state.set("relative/state");
    cache.set("");
    data.unset();
    runtime.unset();

    const auto paths = XdgPaths::fromEnvironment();
    REQUIRE(paths);
    CHECK(paths->path(XdgDir::Config) == temp.path / "config/jgt-shell");
    CHECK(paths->path(XdgDir::State) == temp.path / "home/.local/state/jgt-shell");
    CHECK(paths->path(XdgDir::Cache) == temp.path / "home/.cache/jgt-shell");
    CHECK(paths->path(XdgDir::Data) == temp.path / "home/.local/share/jgt-shell");
    CHECK(paths->path(XdgDir::Runtime).empty());
    CHECK_FALSE(paths->ensureDir(XdgDir::Runtime));
    CHECK_FALSE(fs::exists(paths->path(XdgDir::Config)));
    for (auto kind : {XdgDir::Config, XdgDir::State, XdgDir::Cache, XdgDir::Data}) {
        REQUIRE(paths->ensureDir(kind));
        CHECK(fs::is_directory(paths->path(kind)));
    }
}

TEST_CASE("XDG runtime requires private owned directories", "[unit]") {
    TempDirectory temp;
    EnvironmentVariable runtime("XDG_RUNTIME_DIR");
    runtime.set(temp.path / "runtime");
    const auto paths = XdgPaths::fromEnvironment();
    REQUIRE(paths);
    const auto& child = paths->path(XdgDir::Runtime);
    const auto root = child.parent_path();
    CHECK(child == temp.path / "runtime/jgt-shell");
    CHECK_FALSE(paths->ensureDir(XdgDir::Runtime));
    CHECK_FALSE(fs::exists(root));
    REQUIRE(::mkdir(root.c_str(), 0700) == 0);
    REQUIRE(::chmod(root.c_str(), 0755) == 0);
    CHECK_FALSE(paths->ensureDir(XdgDir::Runtime));
    CHECK_FALSE(fs::exists(child));
    REQUIRE(::chmod(root.c_str(), 0700) == 0);

    SECTION("creates a 0700 subdirectory and is idempotent") {
        REQUIRE(paths->ensureDir(XdgDir::Runtime));
        CHECK(paths->ensureDir(XdgDir::Runtime));
        struct stat status {};
        REQUIRE(::stat(child.c_str(), &status) == 0);
        CHECK((status.st_mode & 0777) == 0700);
        REQUIRE(::chmod(child.c_str(), 0755) == 0);
        CHECK_FALSE(paths->ensureDir(XdgDir::Runtime));
    }
    SECTION("rejects a symlink in place of its subdirectory") {
        fs::create_directory_symlink(temp.path, child);
        CHECK_FALSE(paths->ensureDir(XdgDir::Runtime));
    }
}
