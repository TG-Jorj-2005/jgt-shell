#include "app_launcher.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <signal.h>
#include <spawn.h>
#include <unistd.h>

namespace jgt::shell {
namespace {

std::string_view env(const char* name) noexcept {
    const auto* value = std::getenv(name);
    return value ? value : "";
}

template<class Visit>
void colonList(std::string_view value, Visit visit) {
    for (;;) {
        const auto split = value.find(':');
        visit(value.substr(0, split));
        if (split == value.npos) return;
        value.remove_prefix(split + 1);
    }
}

std::string searchPath() {
    std::string path;
    colonList(env("PATH").substr(0, 16384), [&](auto directory) {
        if (!directory.starts_with('/')) return;
        if (!path.empty()) path += ':';
        path += directory;
    });
    if (path.empty()) return "/usr/local/bin:/usr/bin:/bin";
    return path;
}

std::string executable(std::string_view name, std::string_view path) {
    if (name.empty()) return {};
    if (name.find('/') != name.npos) {
        if (!name.starts_with('/')) return {};
        return std::string(name);
    }
    std::string found;
    colonList(path, [&](auto directory) {
        if (!found.empty()) return;
        auto candidate = std::string(directory) + '/' + std::string(name);
        if (::access(candidate.c_str(), X_OK) == 0) found = std::move(candidate);
    });
    return found;
}

std::vector<std::string> childEnvironment(std::string_view path) {
    // Compositor/bus discovery, locale and XDG directories are sufficient for normal desktop apps.
    std::vector<std::string> result{"PATH=" + std::string(path)};
    for (const auto* key : {"HOME", "USER", "LOGNAME", "LANG", "LANGUAGE", "LC_ALL", "LC_CTYPE",
                           "LC_MESSAGES", "LC_COLLATE", "LC_TIME", "LC_NUMERIC", "LC_MONETARY",
                           "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS", "XDG_CACHE_HOME",
                           "XDG_DATA_HOME", "XDG_DATA_DIRS", "XDG_STATE_HOME", "XDG_CURRENT_DESKTOP",
                           "XDG_SESSION_TYPE", "WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY",
                           "DBUS_SESSION_BUS_ADDRESS"}) {
        const auto value = env(key);
        if (!value.empty() && value.size() <= 16384) {
            result.push_back(std::string(key) + '=' + std::string(value));
        }
    }
    return result;
}

std::vector<char*> pointers(std::vector<std::string>& values) {
    std::vector<char*> result;
    result.reserve(values.size() + 1);
    for (auto& value : values) result.push_back(value.data());
    result.push_back(nullptr);
    return result;
}

struct SpawnActions {
    posix_spawn_file_actions_t value;
    const int error = ::posix_spawn_file_actions_init(&value);
    ~SpawnActions() { if (error == 0) ::posix_spawn_file_actions_destroy(&value); }
};

struct SpawnAttributes {
    posix_spawnattr_t value;
    const int error = ::posix_spawnattr_init(&value);
    ~SpawnAttributes() { if (error == 0) ::posix_spawnattr_destroy(&value); }
};

} // namespace

AppLauncher::AppLauncher(std::vector<std::string> terminal) : terminal_(std::move(terminal)) {}

launcher::ApplicationScanOptions AppLauncher::scanOptions() {
    launcher::ApplicationScanOptions options;
    options.home = env("HOME");
    options.dataHome = env("XDG_DATA_HOME");
    options.dataDirs = env("XDG_DATA_DIRS");
    colonList(env("XDG_CURRENT_DESKTOP").substr(0, 4096), [&](auto desktop) {
        if (!desktop.empty()) options.desktop.currentDesktops.emplace_back(desktop);
    });
    for (const auto* key : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        if (const auto value = env(key); !value.empty()) {
            options.desktop.locale = value.substr(0, 128);
            break;
        }
    }
    options.desktop.tryExec = [path = searchPath()](std::string_view name) {
        const auto resolved = executable(name, path);
        return !resolved.empty() && ::access(resolved.c_str(), X_OK) == 0;
    };
    return options;
}

Result<void> AppLauncher::launch(launcher::ApplicationLaunch request, core::MonoTime deadline) noexcept try {
    constexpr auto code = ErrorCode::LAUNCHUI_001;
    if (request.argv.empty() || request.argv.front().empty() || core::monoNow() >= deadline)
        return fail(code, "Invalid or expired application launch");
    if (request.terminal) {
        if (terminal_.empty()) return fail(ErrorCode::LAUNCHUI_002, "Terminal argv is unset");
        request.argv.insert(request.argv.begin(), terminal_.begin(), terminal_.end());
    }

    const auto path = searchPath();
    const auto program = executable(request.argv.front(), path);
    if (program.empty()) return fail(code, "Application executable is unavailable");
    auto environment = childEnvironment(path);
    auto argv = pointers(request.argv);
    auto envp = pointers(environment);
    SpawnActions actions;
    SpawnAttributes attributes;
    if (actions.error || attributes.error)
        return fail(code, "Could not initialize application spawn", actions.error ? actions.error : attributes.error);
    if (!request.workingDirectory.empty()) {
        const auto error = ::posix_spawn_file_actions_addchdir_np(&actions.value, request.workingDirectory.c_str());
        if (error) return fail(code, "Could not set application working directory", error);
    }
    if (const auto error = ::posix_spawn_file_actions_addclosefrom_np(&actions.value, 3))
        return fail(code, "Could not close application descriptors", error);

    // The child starts a new session with an empty mask and default dispositions, so a signal
    // the shell ignores or blocks (SIGPIPE, SIGCHLD) does not leak into the application.
    sigset_t empty;
    sigset_t all;
    ::sigemptyset(&empty);
    ::sigfillset(&all);
    if (const auto error = ::posix_spawnattr_setsigmask(&attributes.value, &empty))
        return fail(code, "Could not set application signal mask", error);
    if (const auto error = ::posix_spawnattr_setsigdefault(&attributes.value, &all))
        return fail(code, "Could not reset application signal handlers", error);
    if (const auto error = ::posix_spawnattr_setflags(&attributes.value,
            POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF))
        return fail(code, "Could not set application spawn attributes", error);

    if (core::monoNow() >= deadline) return fail(code, "Application launch expired");
    // EventLoop reaps SIGCHLD with WNOHANG. The shell does not own the application's lifetime.
    pid_t pid;
    if (const auto error = ::posix_spawn(&pid, program.c_str(), &actions.value, &attributes.value, argv.data(), envp.data()))
        return fail(code, "Could not start application", error);
    return {};
} catch (...) {
    return fail(ErrorCode::LAUNCHUI_001, "Could not prepare application launch");
}

} // namespace jgt::shell
