#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/core/time.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::ctl {
namespace {

using namespace std::chrono;
using os::UniqueFd;
using State = Probe::State;
namespace fs = std::filesystem;
constexpr std::size_t maxOutput = 64 * 1024;
constexpr std::string_view executable = "jgt-gpu-probe";

bool runnable(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error) && ::access(path.c_str(), X_OK) == 0;
}

fs::path findProbe() {
    std::error_code error;
    const auto self = fs::read_symlink("/proc/self/exe", error);
    if (!error) {
        const auto nextToSelf = self.parent_path() / executable;
        if (runnable(nextToSelf)) {
            return nextToSelf;
        }
    }
    return findTool(executable);
}

} // namespace

fs::path findTool(std::string_view name) {
    const char* path = std::getenv("PATH");
    if (!path) {
        return {};
    }
    std::string_view entries(path);
    for (;;) {
        const auto separator = entries.find(':');
        const fs::path entry(entries.substr(0, separator));
        // An empty or relative entry would resolve against the working directory.
        if (entry.is_absolute()) {
            if (auto candidate = entry / name; runnable(candidate)) {
                return candidate;
            }
        }
        if (separator == entries.npos) {
            return {};
        }
        entries.remove_prefix(separator + 1);
    }
}

namespace {

// The probe must see the same GPU selection as the shell would, and nothing
// else: no service, compositor or session sockets and no inherited secrets.
// __EGL_VENDOR_LIBRARY_FILENAMES is never forwarded (ADR-0016).
bool forwarded(std::string_view item) {
    // The probe selects its EGL platform explicitly, so no EGL platform variable is needed.
    constexpr std::array<std::string_view, 16> names{"PATH", "HOME", "LANG", "LANGUAGE", "TZ",
        "XDG_RUNTIME_DIR", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "WAYLAND_DISPLAY", "DRI_PRIME",
        "GBM_BACKEND", "LD_LIBRARY_PATH", "ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS",
        "TSAN_OPTIONS"};
    constexpr std::array<std::string_view, 9> prefixes{"LC_", "MESA_", "LIBGL_", "GALLIUM_", "LP_",
        "__GLX_", "__GL_", "__NV_", "__EGL_"};
    const auto equals = item.find('=');
    if (equals == item.npos || equals == 0) {
        return false;
    }
    const auto name = item.substr(0, equals);
    if (name == "__EGL_VENDOR_LIBRARY_FILENAMES") {
        return false;
    }
    return std::ranges::find(names, name) != names.end() ||
        std::ranges::any_of(prefixes, [name](std::string_view prefix) { return name.starts_with(prefix); });
}

bool forwardedToAudio(std::string_view item) {
    const auto equals = item.find('=');
    if (equals == item.npos || equals == 0) return false;
    const auto name = item.substr(0, equals);
    constexpr std::array<std::string_view, 8> common{"PATH", "HOME", "LANG", "LANGUAGE", "TZ",
        "XDG_RUNTIME_DIR", "XDG_CACHE_HOME", "XDG_CONFIG_HOME"};
    constexpr std::array<std::string_view, 4> instrumentation{"ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS", "TSAN_OPTIONS"};
    return std::ranges::find(common, name) != common.end() || name.starts_with("LC_") ||
        std::ranges::find(instrumentation, name) != instrumentation.end() ||
        name == "PIPEWIRE_RUNTIME_DIR";
}

// The probe leads its own process group so that a timeout also stops any
// descendant that still holds the output pipe. The leader is observed with
// WNOWAIT and reaped only after the group is killed, so its PID, and with it
// the group ID, cannot be reused while the group is signalled.
struct Child {
    pid_t pid = -1;
    ~Child() {
        if (pid > 0) {
            ::kill(-pid, SIGKILL);
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        }
    }
};

enum class Diagnostic { Graphics, Audio, Isolated };

bool spawn(Child& child, const fs::path& path, std::span<std::string> arguments, int output, Diagnostic kind) {
    posix_spawn_file_actions_t actions;
    if (::posix_spawn_file_actions_init(&actions) != 0) {
        return false;
    }
    struct DestroyActions {
        posix_spawn_file_actions_t* actions;
        ~DestroyActions() { ::posix_spawn_file_actions_destroy(actions); }
    } destroyActions{&actions};
    posix_spawnattr_t attributes;
    if (::posix_spawnattr_init(&attributes) != 0) {
        return false;
    }
    struct DestroyAttributes {
        posix_spawnattr_t* attributes;
        ~DestroyAttributes() { ::posix_spawnattr_destroy(attributes); }
    } destroyAttributes{&attributes};
    sigset_t none;
    sigset_t all;
    ::sigemptyset(&none);
    ::sigfillset(&all);
    const int stdoutAction = kind == Diagnostic::Audio
        ? ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0)
        : ::posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    if (stdoutAction != 0 ||
        ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) != 0 ||
        ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) != 0 ||
        ::posix_spawn_file_actions_addclosefrom_np(&actions, STDERR_FILENO + 1) != 0 ||
        ::posix_spawnattr_setflags(&attributes,
            POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF) != 0 ||
        ::posix_spawnattr_setpgroup(&attributes, 0) != 0 ||
        ::posix_spawnattr_setsigmask(&attributes, &none) != 0 ||
        ::posix_spawnattr_setsigdefault(&attributes, &all) != 0) {
        return false;
    }
    auto executablePath = path.native();
    std::vector<char*> argv{executablePath.data()};
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    std::vector<char*> environment;
    if (kind != Diagnostic::Isolated) {
        for (auto item = environ; *item; ++item) {
            if (kind == Diagnostic::Audio ? forwardedToAudio(*item) : forwarded(*item)) {
                environment.push_back(*item);
            }
        }
    }
    environment.push_back(nullptr);
    return ::posix_spawn(&child.pid, path.c_str(), &actions, &attributes, argv.data(), environment.data()) == 0;
}

CommandOutput capture(const fs::path& path, std::span<std::string> arguments, seconds timeout, Diagnostic kind) {
    if (path.empty()) {
        return {};
    }
    int pipeFds[2]{};
    if (::pipe2(pipeFds, O_CLOEXEC) != 0) {
        return {State::SpawnFailed};
    }
    UniqueFd input(pipeFds[0]);
    UniqueFd pipeOutput(pipeFds[1]);
    UniqueFd output(::fcntl(pipeOutput.get(), F_DUPFD_CLOEXEC, 3));
    pipeOutput.reset();
    if (!output || ::fcntl(input.get(), F_SETFL, O_NONBLOCK) != 0) {
        return {State::SpawnFailed};
    }
    Child child;
    const auto deadline = core::deadlineAfter(timeout);
    if (!spawn(child, path, arguments, output.get(), kind)) {
        return {State::SpawnFailed};
    }
    output.reset();

    bool eof = false;
    std::optional<int> exit;
    std::string bytes;
    while (!exit || !eof) {
        const auto left = ceil<milliseconds>(deadline - core::MonoClock::now());
        if (left <= milliseconds::zero()) {
            return {State::TimedOut, exit};
        }
        if (!exit) {
            siginfo_t info{};
            if (::waitid(P_PID, static_cast<id_t>(child.pid), &info, WEXITED | WNOHANG | WNOWAIT) == 0) {
                if (info.si_pid == child.pid) {
                    exit = info.si_code == CLD_EXITED ? info.si_status : 128 + info.si_status;
                }
            } else if (errno != EINTR) {
                child.pid = -1;
                return {State::SpawnFailed};
            }
        }
        pollfd waiter{eof ? -1 : input.get(), POLLIN, 0};
        const auto polled = ::poll(&waiter, 1, static_cast<int>(std::min(left, milliseconds(20)).count()));
        if (polled < 0 && errno != EINTR) {
            return {State::InvalidOutput, exit};
        }
        if (polled > 0 && !eof) {
            std::array<char, 4096> chunk{};
            const auto read = ::read(input.get(), chunk.data(), chunk.size());
            if (read < 0 && errno != EINTR && errno != EAGAIN) {
                return {State::InvalidOutput, exit};
            }
            if (read == 0) {
                eof = true;
            } else if (read > 0) {
                if (static_cast<std::size_t>(read) > maxOutput - bytes.size()) {
                    return {State::OutputLimit, exit};
                }
                bytes.append(chunk.data(), static_cast<std::size_t>(read));
            }
        }
    }
    return {State::Complete, exit, std::move(bytes)};
}

} // namespace

Probe runGpuProbe() {
    const auto output = capture(findProbe(), {}, seconds(5), Diagnostic::Graphics);
    const auto exit = output.exitStatus;
    if (output.state != State::Complete) return {output.state, exit};
    auto json = core::detail::BoundedJson::parse(output.bytes, 16);
    if (!json || !json->is_object() || !json->contains("schemaVersion") || (*json)["schemaVersion"] != 1 ||
        !json->contains("status") || (*json)["status"] != (*exit == 0 ? "ok" : "unavailable")) {
        return {State::InvalidOutput, exit};
    }
    if (*exit == 0 && (!json->contains("softwareRenderer") || !(*json)["softwareRenderer"].is_boolean())) {
        return {State::InvalidOutput, exit};
    }
    const auto version = [&](const char* api) -> std::string {
        const auto info = json->find(api);
        if (info == json->end() || !info->is_object()) return {};
        const auto value = info->find("version");
        if (value == info->end() || !value->is_string()) return {};
        const auto& text = value->get_ref<const std::string&>();
        if (text.empty() || text.size() > 128 ||
            text.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz ._+-()") != text.npos) return {};
        return text;
    };
    return {State::Complete, exit, *exit == 0 && (*json)["softwareRenderer"] == true,
            version("egl"), version("gl")};
}

Probe runAudioStatus() {
    std::array<std::string, 1> arguments{"status"};
    const auto output = capture(findTool("wpctl"), arguments, seconds(2), Diagnostic::Audio);
    return {output.state, output.exitStatus};
}

CommandOutput captureDiagnostic(const fs::path& path, std::span<std::string> arguments, seconds timeout) {
    return capture(path, arguments, timeout, Diagnostic::Isolated);
}

} // namespace jgt::ctl
