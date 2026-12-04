#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <poll.h>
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
    const char* path = std::getenv("PATH");
    if (!path) {
        return {};
    }
    std::string_view entries(path);
    for (;;) {
        const auto separator = entries.find(':');
        auto entry = entries.substr(0, separator);
        auto candidate = fs::path(entry.empty() ? "." : entry) / executable;
        if (runnable(candidate)) {
            return candidate;
        }
        if (separator == entries.npos) {
            return {};
        }
        entries.remove_prefix(separator + 1);
    }
}

struct Child {
    pid_t pid = -1;
    ~Child() {
        if (pid > 0) {
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        }
    }
};

bool spawn(Child& child, fs::path path, int output) {
    posix_spawn_file_actions_t actions;
    if (::posix_spawn_file_actions_init(&actions) != 0) {
        return false;
    }
    struct DestroyActions {
        posix_spawn_file_actions_t* actions;
        ~DestroyActions() { ::posix_spawn_file_actions_destroy(actions); }
    } destroy{&actions};
    if (::posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO) != 0 ||
        ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) != 0 ||
        ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) != 0) {
        return false;
    }
    auto executablePath = path.native();
    char* argv[] = {executablePath.data(), nullptr};
    std::vector<char*> environment;
    for (auto item = environ; *item; ++item) {
        if (!std::string_view(*item).starts_with("__EGL_VENDOR_LIBRARY_FILENAMES=")) {
            environment.push_back(*item);
        }
    }
    environment.push_back(nullptr);
    return ::posix_spawn(&child.pid, path.c_str(), &actions, nullptr, argv, environment.data()) == 0;
}

} // namespace

Probe runGpuProbe() {
    auto path = findProbe();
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
    const auto deadline = core::deadlineAfter(seconds(5));
    if (!spawn(child, std::move(path), output.get())) {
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
            int status = 0;
            const auto pid = ::waitpid(child.pid, &status, WNOHANG);
            if (pid == child.pid) {
                child.pid = -1;
                exit = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            } else if (pid < 0 && errno != EINTR) {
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
    auto json = core::detail::BoundedJson::parse(bytes, 16);
    if (!json || !json->is_object() || !json->contains("schemaVersion") || (*json)["schemaVersion"] != 1 ||
        !json->contains("status") || (*json)["status"] != (*exit == 0 ? "ok" : "unavailable")) {
        return {State::InvalidOutput, exit};
    }
    if (*exit == 0 && (!json->contains("softwareRenderer") || !(*json)["softwareRenderer"].is_boolean())) {
        return {State::InvalidOutput, exit};
    }
    return {State::Complete, exit, *exit == 0 && (*json)["softwareRenderer"] == true};
}

} // namespace jgt::ctl
