#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>
#include <vector>
#include <sys/stat.h>

#include <catch2/catch_test_macros.hpp>
#include <jgt/launcher/applications.hpp>

#include "../os/test_directory.hpp"

using namespace jgt;
using namespace jgt::extensions;
using namespace jgt::launcher;
namespace fs = std::filesystem;
using jgt::test::TempDirectory;

namespace {

void writeFile(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path);
    file << text;
    REQUIRE(file.good());
}

void writeApp(const fs::path& path, std::string_view title, std::string_view properties = {}) {
    writeFile(path, std::string("[Desktop Entry]\nType=Application\nExec=fixture\nName=") +
                    std::string(title) + "\n" + std::string(properties));
}

class RecordingLauncher final : public ApplicationLauncher {
public:
    Result<void> launch(ApplicationLaunch request, core::MonoTime deadline) noexcept override {
        last = std::move(request);
        receivedDeadline = deadline;
        ++calls;
        if (error) return std::unexpected(*error);
        return {};
    }

    std::optional<ApplicationLaunch> last;
    std::optional<Error> error;
    core::MonoTime receivedDeadline;
    int calls = 0;
};

LauncherResults queryApps(ApplicationsProvider& provider, std::string text,
                          std::size_t count = 20, std::size_t bytes = 4096) {
    std::optional<Result<LauncherResults>> received;
    const auto caller = std::this_thread::get_id();
    auto request = provider.query({17, std::move(text), count, bytes,
                                   core::MonoTime::max()}, {}, [&](auto result) {
        CHECK(std::this_thread::get_id() == caller);
        CHECK_FALSE(received);
        received = std::move(result);
    });
    REQUIRE(request);
    CHECK_FALSE(static_cast<bool>(*request));
    REQUIRE(received);
    REQUIRE(*received);
    CHECK((**received).query == 17);
    return std::move(**received);
}

std::vector<std::string> ids(const LauncherResults& results) {
    std::vector<std::string> found;
    for (const auto& entry : results.entries) {
        const auto separator = entry.id.find(':');
        REQUIRE(separator != std::string::npos);
        found.push_back(entry.id.substr(separator + 1));
    }
    return found;
}

} // namespace

TEST_CASE("Applications scan uses XDG precedence and subdirectory desktop-file IDs", "[unit][launcher]") {
    TempDirectory temp;
    const auto user = temp.path / "var/home/test/.local/share/applications";
    const auto local = temp.path / "var/usrlocal/share/applications";
    const auto system = temp.path / "usr/share/applications";
    writeApp(user / "suite/tools.desktop", "User tools");
    writeApp(local / "suite-tools.desktop", "Local tools");
    writeApp(system / "suite/tools.desktop", "System tools");
    writeFile(user / "hidden.desktop", "[Desktop Entry]\nHidden=true\n");
    writeApp(local / "hidden.desktop", "Masked local");
    writeFile(user / "broken.desktop", "Malformed");
    writeApp(local / "broken.desktop", "Masked malformed");
    writeApp(local / "common.desktop", "Local common");
    writeApp(system / "common.desktop", "System common");
    writeApp(system / "a/b/c/d/deep.desktop", "At depth");
    writeApp(system / "a/b/c/d/e/deeper.desktop", "Too deep");
    writeApp(system / "extension.txt", "Wrong extension");
    fs::create_directory_symlink("var/home", temp.path / "home");
    fs::create_directory_symlink("../var/usrlocal", temp.path / "usr/local");

    auto scan = scanApplications({.filesystemRoot = temp.path, .home = "/home/test"});
    REQUIRE(scan);
    REQUIRE(scan->entries().size() == 3);
    REQUIRE(scan->find("suite-tools.desktop"));
    CHECK(scan->find("suite-tools.desktop")->entry.name == "User tools");
    REQUIRE(scan->find("common.desktop"));
    CHECK(scan->find("common.desktop")->entry.name == "Local common");
    CHECK(scan->find("a-b-c-d-deep.desktop"));
    CHECK_FALSE(scan->find("hidden.desktop"));
    CHECK_FALSE(scan->find("a-b-c-d-e-deeper.desktop"));

    const auto custom = temp.path / "custom/applications";
    writeApp(custom / "suite-tools.desktop", "Custom tools");
    writeApp(custom / "only-custom.desktop", "Custom only");
    scan = scanApplications({.filesystemRoot = temp.path, .home = "/home/test",
                             .dataHome = "/custom", .dataDirs = "ignored:/usr/share:/usr/local/share"});
    REQUIRE(scan);
    REQUIRE(scan->find("suite-tools.desktop"));
    CHECK(scan->find("suite-tools.desktop")->entry.name == "Custom tools");
    REQUIRE(scan->find("common.desktop"));
    CHECK(scan->find("common.desktop")->entry.name == "System common");
}

TEST_CASE("Applications scan follows Flatpak exports and bounded directory links", "[unit][launcher]") {
    TempDirectory temp;
    const auto flatpak = temp.path / "var/lib/flatpak";
    const auto exports = flatpak / "exports/share/applications";
    const fs::path deployment = "app/org.example.App/current/active/export/share/applications/org.example.App.desktop";
    writeApp(flatpak / deployment, "Flatpak app");
    fs::create_directories(exports);
    fs::create_symlink("../../../" / deployment, exports / "org.example.App.desktop");

    const auto data = temp.path / "data/applications";
    writeApp(temp.path / "data/targets/linked.desktop", "Linked");
    writeApp(temp.path / "data/targets/nested/too-deep.desktop", "Too deep");
    fs::create_directories(data / "a/b/c");
    fs::create_directory_symlink("../../../../targets", data / "a/b/c/alias");
    fs::create_directory_symlink(".", data / "loop");
    REQUIRE(::mkfifo((temp.path / "data/fifo").c_str(), 0600) == 0);
    fs::create_symlink("../fifo", data / "fifo.desktop");
    writeApp(temp.path / "data/oversized", "Oversized", std::string(maxDesktopFileBytes, '\n'));
    fs::create_symlink("../oversized", data / "oversized.desktop");

    const auto scan = scanApplications({.filesystemRoot = temp.path,
                                        .dataDirs = "/data:/var/lib/flatpak/exports/share"});
    REQUIRE(scan);
    REQUIRE(scan->entries().size() == 2);
    REQUIRE(scan->find("org.example.App.desktop"));
    CHECK(scan->find("org.example.App.desktop")->entry.name == "Flatpak app");
    CHECK(scan->find("a-b-c-alias-linked.desktop"));
    CHECK_FALSE(scan->find("a-b-c-alias-nested-too-deep.desktop"));
    CHECK_FALSE(scan->find("loop-a-b-c-alias-linked.desktop"));
    CHECK_FALSE(scan->find("fifo.desktop"));
    CHECK_FALSE(scan->find("oversized.desktop"));
}

TEST_CASE("Applications scan confines data paths and links to the injected root", "[unit][launcher]") {
    TempDirectory temp;
    const auto root = temp.path / "root";
    const auto data = root / "data/applications";
    writeApp(data / "visible.desktop", "Visible");
    writeApp(temp.path / "outside/applications/escaped.desktop", "Outside");
    fs::create_directory_symlink("../outside", root / "alias");
    fs::create_directory_symlink("../../../outside/applications", data / "outside");
    fs::create_symlink("../../../outside/applications/escaped.desktop", data / "link.desktop");

    const auto scan = scanApplications({.filesystemRoot = root, .dataDirs = "/alias:/data"});
    REQUIRE(scan);
    REQUIRE(scan->entries().size() == 1);
    CHECK(scan->find("visible.desktop"));
}

TEST_CASE("Applications scan caps desktop file candidates", "[unit][launcher]") {
    TempDirectory temp;
    const auto data = temp.path / "data/applications";
    for (int n = 0; n < 4097; ++n) writeApp(data / (std::to_string(n) + ".desktop"), "Fixture");
    const auto scan = scanApplications({.filesystemRoot = temp.path, .dataDirs = "/data"});
    REQUIRE(scan);
    CHECK(scan->entries().size() == 4096);
}

TEST_CASE("Applications scan stops at its aggregate index byte budget", "[unit][launcher]") {
    TempDirectory temp;
    const auto data = temp.path / "data/applications";
    // Each entry retains 64 actions of 256 one-byte arguments from about 40 KiB of text.
    std::string actions = "Actions=";
    std::string groups;
    std::string arguments;
    for (std::size_t n = 1; n < maxDesktopArguments; ++n) arguments += " a";
    for (std::size_t n = 0; n < 64; ++n) {
        const auto id = "a" + std::to_string(n);
        actions += id + ";";
        groups += "[Desktop Action " + id + "]\nName=Action\nExec=fixture" + arguments + "\n";
    }
    const auto text = "[Desktop Entry]\nType=Application\nExec=fixture\nName=Fixture\n" + actions + "\n" + groups;
    REQUIRE(text.size() <= maxDesktopFileBytes);
    const auto single = parseDesktopEntry(text, {});
    REQUIRE(single);
    REQUIRE(*single);
    REQUIRE((*single)->actions.size() == 64);
    const auto footprint = desktopEntryFootprint(**single);
    constexpr std::size_t budget = 16 * 1024 * 1024;
    const auto fitting = budget / (footprint + 64);
    for (std::size_t n = 0; n < fitting + 8; ++n) writeFile(data / (std::to_string(n) + ".desktop"), text);
    const auto scan = scanApplications({.filesystemRoot = temp.path, .dataDirs = "/data"});
    REQUIRE(scan);
    CHECK(scan->entries().size() > 0);
    CHECK(scan->entries().size() <= budget / footprint);
    CHECK(scan->entries().size() < fitting + 8);
}

TEST_CASE("Application results rank all fields and break ties deterministically", "[unit][launcher]") {
    TempDirectory temp;
    const auto data = temp.path / "data/applications";
    writeApp(data / "exact.desktop", "Mesh");
    writeApp(data / "prefix.desktop", "MESH Manager");
    writeApp(data / "word.desktop", "Build Mesh");
    writeApp(data / "substring.desktop", "Premesh");
    writeApp(data / "subsequence.desktop", "Make each small helper");
    writeApp(data / "irrelevant.desktop", "Other");
    auto index = scanApplications({.filesystemRoot = temp.path, .dataDirs = "/data"});
    REQUIRE(index);
    RecordingLauncher port;
    ApplicationsProvider provider(port);
    provider.rescan(std::move(*index));

    CHECK(ids(queryApps(provider, "mEsH")) == std::vector<std::string>{
        "exact.desktop", "prefix.desktop", "word.desktop", "substring.desktop", "subsequence.desktop"});

    writeApp(data / "zz.desktop", "alpha", "Keywords=mesh;\n");
    writeApp(data / "a.desktop", "alpha", "GenericName=Mesh\n");
    writeApp(data / "mesh", "Ignored");
    writeApp(data / "mesh.desktop", "Zeta");
    writeApp(data / "upper.desktop", "Édit");
    writeApp(data / "lower.desktop", "édit");
    index = scanApplications({.filesystemRoot = temp.path, .dataDirs = "/data"});
    REQUIRE(index);
    provider.rescan(std::move(*index));
    const auto found = ids(queryApps(provider, "mesh"));
    REQUIRE(found.size() == 8);
    CHECK(std::vector<std::string>(found.begin(), found.begin() + 3) ==
          std::vector<std::string>{"a.desktop", "zz.desktop", "exact.desktop"});
    CHECK(ids(queryApps(provider, "mesh")) == found);
    CHECK(ids(queryApps(provider, "mesh.desktop")) == std::vector<std::string>{"mesh.desktop"});
    CHECK(ids(queryApps(provider, "éDiT")) == std::vector<std::string>{"lower.desktop"});
}

TEST_CASE("Applications honor byte and count budgets and stop during queries", "[unit][launcher]") {
    TempDirectory temp;
    const auto data = temp.path / "data/applications";
    writeApp(data / "large.desktop", "Room", "GenericName=A very large subtitle\nIcon=large-icon\n");
    writeApp(data / "s.desktop", "Röom", "Keywords=room;\n");
    auto snapshot = scanApplications({.filesystemRoot = temp.path, .dataDirs = "/data"});
    REQUIRE(snapshot);
    RecordingLauncher port;
    const auto deadline = core::MonoTime{} + std::chrono::seconds(1);
    std::stop_source stop;
    int calls = 0;
    bool expire = false;
    bool cancel = false;
    ApplicationsProvider provider(port, [&]() noexcept {
        ++calls;
        if (calls == 2 && cancel) stop.request_stop();
        return calls >= 2 && expire ? deadline : core::MonoTime{};
    });
    provider.rescan(std::move(*snapshot));

    CHECK(ids(queryApps(provider, "room", 1)) == std::vector<std::string>{"large.desktop"});
    CHECK(ids(queryApps(provider, "room", 0)).empty());
    CHECK(ids(queryApps(provider, "room", 5, 0)).empty());
    CHECK(ids(queryApps(provider, "room", 5, 15)).empty());
    CHECK(ids(queryApps(provider, "room", 5, 16)) == std::vector<std::string>{"s.desktop"});

    std::optional<Result<LauncherResults>> received;
    auto complete = [&](auto result) { received = std::move(result); };
    CHECK_FALSE(provider.query({1, "room", 5, 4096, core::MonoTime{}}, {}, complete));
    CHECK_FALSE(received);

    calls = 0;
    expire = true;
    REQUIRE(provider.query({1, "room", 5, 4096, deadline}, {}, complete));
    REQUIRE(received);
    REQUIRE_FALSE(*received);
    CHECK(received->error().code == ErrorCode::LAUNCHER_002);

    received.reset();
    calls = 0;
    expire = false;
    cancel = true;
    REQUIRE(provider.query({2, "room", 5, 4096, deadline}, stop.get_token(), complete));
    REQUIRE(received);
    REQUIRE_FALSE(*received);
    CHECK(received->error().code == ErrorCode::LAUNCHER_002);

    received.reset();
    CHECK_FALSE(provider.query({3, "room", 5, 4096, deadline}, stop.get_token(), complete));
    CHECK_FALSE(received);
}

TEST_CASE("Application activation rejects old results even when a rescan retains the desktop ID", "[unit][launcher]") {
    TempDirectory temp;
    const auto file = temp.path / "data/applications/app.desktop";
    writeApp(file, "Before");
    const ApplicationScanOptions options{.filesystemRoot = temp.path, .dataDirs = "/data"};
    auto snapshot = scanApplications(options);
    REQUIRE(snapshot);
    RecordingLauncher port;
    ApplicationsProvider provider(port);
    provider.rescan(std::move(*snapshot));
    const auto before = queryApps(provider, "Before");
    REQUIRE(ids(before) == std::vector<std::string>{"app.desktop"});

    writeFile(file, "[Desktop Entry]\nType=Application\nName=After\nExec=other \"two words\"\n"
                    "Terminal=true\nPath=/fixture path\n");
    snapshot = scanApplications(options);
    REQUIRE(snapshot);
    provider.rescan(std::move(*snapshot));

    std::optional<Result<ActionReceipt>> receipt;
    const auto deadline = core::MonoTime::max();
    auto complete = [&](auto result) { receipt = std::move(result); };
    REQUIRE(provider.activate(before.entries.front().id, {deadline}, complete));
    REQUIRE(receipt);
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::LAUNCHER_003);
    CHECK(port.calls == 0);

    const auto after = queryApps(provider, "After");
    REQUIRE(ids(after) == std::vector<std::string>{"app.desktop"});
    REQUIRE(provider.activate(after.entries.front().id, {deadline}, complete));
    REQUIRE(receipt);
    CHECK(*receipt == ActionReceipt::Accepted);
    REQUIRE(port.last);
    CHECK(port.last->argv == std::vector<std::string>{"other", "two words"});
    CHECK(port.last->workingDirectory == "/fixture path");
    CHECK(port.last->terminal);
    CHECK(port.receivedDeadline == deadline);

    port.error = Error{ErrorCode::EXT_001, "Fixture launch refused"};
    REQUIRE(provider.activate(after.entries.front().id, {deadline}, complete));
    REQUIRE(receipt);
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::EXT_001);
    CHECK(port.calls == 2);

    REQUIRE(fs::remove(file));
    snapshot = scanApplications(options);
    REQUIRE(snapshot);
    provider.rescan(std::move(*snapshot));
    REQUIRE(provider.activate(after.entries.front().id, {deadline}, complete));
    REQUIRE(receipt);
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::LAUNCHER_003);
    CHECK(port.calls == 2);
}
