#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jgt/launcher/desktop_entry.hpp>

using namespace jgt;
using namespace jgt::launcher;

namespace {

constexpr std::string_view desktop = "[Desktop Entry]\nType=Application\nName=Example\nExec=fixture\n";

} // namespace

TEST_CASE("Desktop entry localizes properties and decodes escaped scalar and list values", "[unit][launcher]") {
    const auto parsed = parseDesktopEntry(
        R"desktop(# a fixture
[Desktop Entry]
Type = Application
Name=Example
Exec=fixture %U
Name[pt]=Aplicativo
Name[pt_BR]=Aplicação\sbrasileira
GenericName=Editor
GenericName[pt]=Edição
Terminal=true
Path=/work/with\sspace
Icon=org.example.App
Keywords=unused;
Keywords[pt]=one\;two;new\nline;tab\there;return\rhere;slash\\here;last
Actions=New;Missing;Broken;New;
[Desktop Action New]
Name=New Item
Name[pt]=Novo
Exec=fixture "new tab"
Icon=folder
[Desktop Action Broken]
Name=Broken
Exec=fixture %d
)desktop",
        {.locale = "pt_BR.UTF-8"});
    REQUIRE(parsed);
    REQUIRE(*parsed);
    const auto& entry = **parsed;
    CHECK(entry.name == "Aplicação brasileira");
    CHECK(entry.genericName == "Edição");
    CHECK(entry.terminal);
    CHECK(entry.workingDirectory == "/work/with space");
    CHECK(entry.icon == "org.example.App");
    CHECK(entry.keywords == std::vector<std::string>{
        "one;two", "new\nline", "tab\there", "return\rhere", "slash\\here", "last"});
    REQUIRE(entry.actions.size() == 1);
    CHECK(entry.actions.front().id == "New");
    CHECK(entry.actions.front().name == "Novo");
    CHECK(entry.actions.front().icon == "folder");
    CHECK(entry.actions.front().argv == std::vector<std::string>{"fixture", "new tab"});
}

TEST_CASE("Desktop entry locale matching uses country and modifier fallback order", "[unit][launcher]") {
    const std::string prefix = std::string(desktop) + "Name[sr]=language\nName[sr@latin]=modifier\n";
    for (const auto& [suffix, expected] : {
             std::pair{"Name[sr_RS]=country\nName[sr_RS@latin]=all\n", "all"},
             std::pair{"Name[sr_RS]=country\n", "country"},
             std::pair{"", "modifier"},
         }) {
        const auto parsed = parseDesktopEntry(prefix + suffix, {.locale = "sr_RS.UTF-8@latin"});
        REQUIRE(parsed);
        REQUIRE(*parsed);
        CHECK((**parsed).name == expected);
    }
    const auto language = parseDesktopEntry(prefix, {.locale = "sr_ME.UTF-8"});
    REQUIRE(language);
    REQUIRE(*language);
    CHECK((**language).name == "language");

    const auto unmatched = parseDesktopEntry(prefix, {.locale = "en_US.UTF-8"});
    REQUIRE(unmatched);
    REQUIRE(*unmatched);
    CHECK((**unmatched).name == "Example");
}

TEST_CASE("Desktop entry filters types visibility and missing TryExec without launching", "[unit][launcher]") {
    DesktopEntryEnvironment env{.currentDesktops = {"niri", "Generic"}};
    for (const auto* rule : {"Hidden=true\n", "NoDisplay=true\n", "OnlyShowIn=GNOME;\n",
                             "NotShowIn=niri;\n", "OnlyShowIn=Generic;\nNotShowIn=niri;\n",
                             "TryExec=missing\n"}) {
        const auto parsed = parseDesktopEntry(std::string(desktop) + rule, env);
        REQUIRE(parsed);
        CHECK_FALSE(*parsed);
    }

    const auto notAnApp = parseDesktopEntry("[Desktop Entry]\nType=Link\nName=Link\nURL=https://example.org\n", env);
    REQUIRE(notAnApp);
    CHECK_FALSE(*notAnApp);
    const auto tombstone = parseDesktopEntry("[Desktop Entry]\nHidden=true\n", env);
    REQUIRE(tombstone);
    CHECK_FALSE(*tombstone);

    std::vector<std::string> lookedUp;
    env.tryExec = [&](std::string_view executable) {
        lookedUp.emplace_back(executable);
        return executable == "in-path" || executable == "/fixture/bin/tool";
    };
    for (const auto* rule : {"OnlyShowIn=niri;\nNotShowIn=Generic;\nTryExec=in-path\n",
                             "TryExec=/fixture/bin/tool\n"}) {
        const auto parsed = parseDesktopEntry(std::string(desktop) + rule, env);
        REQUIRE(parsed);
        CHECK(*parsed);
    }
    const auto missing = parseDesktopEntry(std::string(desktop) + "TryExec=missing\n", env);
    REQUIRE(missing);
    CHECK_FALSE(*missing);
    CHECK(lookedUp == std::vector<std::string>{"in-path", "/fixture/bin/tool", "missing"});
}

TEST_CASE("Desktop entry Exec expands metadata into literal bounded argv", "[unit][launcher]") {
    const auto parsed = parseDesktopEntry(
        R"desktop([Desktop Entry]
Type=Application
Name=Example
Icon=/untrusted/icon.svg
Name[ro]=Nume %i local
Exec="/fixture/space bin" "he said \\"hi\\"" "C:\\\\Paths" "\\$HOME" "a;b" "" %F %i %c --desktop=%k 100%% "20%%"
)desktop", {.locale = "ro_RO.UTF-8"}, "/fixture desktop/application.desktop");
    REQUIRE(parsed);
    REQUIRE(*parsed);
    CHECK((**parsed).icon.empty());
    CHECK((**parsed).argv == std::vector<std::string>{
        "/fixture/space bin", "he said \"hi\"", "C:\\Paths", "$HOME", "a;b", "", "--icon",
        "/untrusted/icon.svg", "Nume %i local", "--desktop=/fixture desktop/application.desktop", "100%", "20%"});

    const auto absent = parseDesktopEntry("[Desktop Entry]\nType=Application\nName=Example\nExec=fixture %i %k\n", {});
    REQUIRE(absent);
    REQUIRE(*absent);
    CHECK((**absent).argv == std::vector<std::string>{"fixture", ""});

    const auto amplified = "[Desktop Entry]\nType=Application\nName=" + std::string(maxDesktopValueBytes, 'x') +
        "\nExec=fixture %c%c%c%c%c\n";
    REQUIRE_FALSE(parseDesktopEntry(amplified, {}));

    const auto withSingleFileCode = parseDesktopEntry(
        "[Desktop Entry]\r\nType=Application\r\nName=Example\r\nExec=fixture argument%f end\r\n", {});
    REQUIRE(withSingleFileCode);
    REQUIRE(*withSingleFileCode);
    CHECK((**withSingleFileCode).argv == std::vector<std::string>{"fixture", "argument", "end"});

    for (const auto* code : {"%u", "%U"}) {
        const auto url = parseDesktopEntry(
            std::string("[Desktop Entry]\nType=Application\nName=Example\nExec=fixture ") + code, {});
        REQUIRE(url);
        REQUIRE(*url);
        CHECK((**url).argv == std::vector<std::string>{"fixture"});
    }
}

TEST_CASE("Desktop entry rejects malformed Exec and invalid groups and values", "[unit][launcher]") {
    const auto prefix = "[Desktop Entry]\nType=Application\nName=Example\nExec=";
    for (const auto* command : {"fixture \"missing", "fixture \"argument\"suffix", "fixture 'single-quote'",
                                "fixture one;two", "fixture $HOME", "fixture \"$HOME\"", "fixture \\\\bad",
                                "fixture \"\\\\q\"", "fixture \"%u\"", "fixture %d", "fixture %x", "fixture %",
                                "fixture %f %U", "fixture --files=%F", "fixture a%i", "%f fixture",
                                "bad=name argument", "relative/path argument", "\"\"", ""}) {
        INFO(command);
        const auto parsed = parseDesktopEntry(std::string(prefix) + command, {});
        REQUIRE_FALSE(parsed);
        CHECK(parsed.error().code == ErrorCode::LAUNCHER_001);
    }
    for (const auto* suffix : {"Name=Duplicate\n", "Name[]=Empty locale\n", "[Desktop Entry]\n",
                               "Terminal=TRUE\n", "Keywords=bad\\x;\n", "Path=bad\\;\n"}) {
        INFO(suffix);
        REQUIRE_FALSE(parseDesktopEntry(std::string(desktop) + suffix, {}));
    }
    REQUIRE_FALSE(parseDesktopEntry("[Wrong Group]\n" + std::string(desktop), {}));
}

TEST_CASE("Desktop entry bounds and UTF-8 validation include unknown keys and comments", "[unit][launcher]") {
    const auto maxFile = std::string(desktop) + "#" +
        std::string(maxDesktopFileBytes - desktop.size() - 1, 'a');
    REQUIRE(parseDesktopEntry(maxFile, {}));
    REQUIRE_FALSE(parseDesktopEntry(maxFile + "a", {}));

    const auto maxValue = std::string(desktop) + "X-Anything=" + std::string(maxDesktopValueBytes, 'a');
    REQUIRE(parseDesktopEntry(maxValue, {}));
    REQUIRE_FALSE(parseDesktopEntry(maxValue + "a", {}));

    auto keys = std::string(desktop);
    for (std::size_t n = 3; n < maxDesktopKeys; ++n) keys += "X-Key-" + std::to_string(n) + "=a\n";
    REQUIRE(parseDesktopEntry(keys, {}));
    REQUIRE_FALSE(parseDesktopEntry(keys + "X-Too-Many=a\n", {}));

    for (const std::string_view invalid : {std::string_view("\xC0\xAF"), std::string_view("\xED\xA0\x80"),
                                           std::string_view("\xF4\x90\x80\x80"), std::string_view("\xE2\x82"),
                                           std::string_view("\0", 1)}) {
        REQUIRE_FALSE(parseDesktopEntry(std::string(desktop).append("#").append(invalid), {}));
    }
}

TEST_CASE("Desktop entry lists drop empty items and cap their count", "[unit][launcher]") {
    // A value of separators must not expand into thousands of empty strings.
    const auto separators = parseDesktopEntry(
        std::string(desktop) + "Keywords=" + std::string(maxDesktopValueBytes, ';') + "\n", {});
    REQUIRE(separators);
    REQUIRE(*separators);
    CHECK((*separators)->keywords.empty());

    std::string keywords = "Keywords=;;first;;";
    std::string desktops;
    for (std::size_t n = 0; n <= maxDesktopListItems; ++n) {
        keywords += "k" + std::to_string(n) + ";";
        desktops += "D" + std::to_string(n) + ";";
    }
    const auto truncated = parseDesktopEntry(std::string(desktop) + keywords + "\n", {});
    REQUIRE(truncated);
    REQUIRE(*truncated);
    REQUIRE((*truncated)->keywords.size() == maxDesktopListItems);
    CHECK((*truncated)->keywords.front() == "first");

    // Visibility lists are rejected rather than truncated, which could flip their meaning.
    for (const auto* key : {"OnlyShowIn=", "NotShowIn="}) {
        INFO(key);
        const auto parsed = parseDesktopEntry(std::string(desktop) + key + desktops + "\n",
                                              {.currentDesktops = {"D64"}});
        REQUIRE_FALSE(parsed);
        CHECK(parsed.error().code == ErrorCode::LAUNCHER_001);
    }
    // An escape error after the item limit is still reported.
    REQUIRE_FALSE(parseDesktopEntry(std::string(desktop) + keywords + "bad\\x;\n", {}));
}

TEST_CASE("Desktop entry Exec caps its argument count", "[unit][launcher]") {
    const auto prefix = std::string("[Desktop Entry]\nType=Application\nName=Example\nExec=fixture");
    std::string arguments;
    for (std::size_t n = 1; n < maxDesktopArguments; ++n) arguments += " a";
    const auto maximal = parseDesktopEntry(prefix + arguments + "\n", {});
    REQUIRE(maximal);
    REQUIRE(*maximal);
    CHECK((*maximal)->argv.size() == maxDesktopArguments);
    const auto excess = parseDesktopEntry(prefix + arguments + " a\n", {});
    REQUIRE_FALSE(excess);
    CHECK(excess.error().code == ErrorCode::LAUNCHER_001);
    // %i expands to two arguments and counts against the same limit.
    REQUIRE_FALSE(parseDesktopEntry(prefix + arguments.substr(2) + " %i\nIcon=example\n", {}));
}
