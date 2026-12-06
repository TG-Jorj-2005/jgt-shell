// Desktop entries come from any directory on XDG_DATA_DIRS, including user-writable ones.
// An accepted entry becomes an argv for posix_spawn, so the harness checks that every argument
// is valid UTF-8 without NUL, that the executable is a bare name or an absolute path without
// '=', and that the expanded command stays inside the file byte limit.

#include <jgt/launcher/desktop_entry.hpp>

#include "fuzz_support.hpp"

namespace {

void checkArgv(const std::vector<std::string>& argv) {
    JGT_FUZZ_CHECK(!argv.empty() && !argv.front().empty());
    JGT_FUZZ_CHECK(argv.size() <= jgt::launcher::maxDesktopArguments);
    JGT_FUZZ_CHECK(!argv.front().contains('='));
    JGT_FUZZ_CHECK(!argv.front().contains('/') || argv.front().front() == '/');
    std::size_t bytes = 0;
    for (const auto& argument : argv) {
        JGT_FUZZ_CHECK(!argument.contains('\0'));
        JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(argument));
        bytes += argument.size() + 1;
    }
    JGT_FUZZ_CHECK(bytes <= jgt::launcher::maxDesktopFileBytes);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, input] = jgt::fuzz::select(data, size);
    jgt::launcher::DesktopEntryEnvironment environment;
    environment.locale = (selector & 1) ? "ro_RO.UTF-8@latin" : "C";
    environment.currentDesktops = {"niri", "GNOME"};
    // Never touch the file system: TryExec succeeds or fails by the selector.
    environment.tryExec = [accept = (selector & 2) != 0](std::string_view) { return accept; };
    const auto parsed = jgt::launcher::parseDesktopEntry(
        input, environment, (selector & 4) ? "/usr/share/applications/fuzz.desktop" : "");
    if (!parsed || !*parsed) {
        return 0;
    }
    const auto& entry = **parsed;
    JGT_FUZZ_CHECK(!entry.name.empty() && jgt::fuzz::validUtf8(entry.name));
    JGT_FUZZ_CHECK(entry.name.size() <= jgt::launcher::maxDesktopValueBytes);
    checkArgv(entry.argv);
    // List values cannot expand: no empty items and a fixed item limit.
    JGT_FUZZ_CHECK(entry.keywords.size() <= jgt::launcher::maxDesktopListItems);
    for (const auto& keyword : entry.keywords) {
        JGT_FUZZ_CHECK(!keyword.empty());
    }
    JGT_FUZZ_CHECK(entry.actions.size() <= jgt::launcher::maxDesktopListItems);
    for (const auto& action : entry.actions) {
        checkArgv(action.argv);
        JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(action.name));
    }
    return 0;
}
