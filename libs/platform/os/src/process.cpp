#include <jgt/os/process.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::os {
namespace {

auto processError(std::string_view message, std::optional<int> error = {}) noexcept {
    return fail(ErrorCode::CORE_003, message, error);
}

bool validString(const std::string& value) {
    return value.find('\0') == value.npos;
}

int launch(pid_t& pid, Process::Options& options, int output) {
    std::vector<char*> argv;
    for (auto& argument : options.argv) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    std::vector<char*> env;
    for (auto& entry : options.environment) {
        if (!entry.starts_with("__EGL_VENDOR_LIBRARY_FILENAMES=")) {
            env.push_back(entry.data());
        }
    }
    env.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    if (const int error = ::posix_spawn_file_actions_init(&actions)) {
        return error;
    }
    struct ActionsGuard {
        posix_spawn_file_actions_t& actions;
        ~ActionsGuard() { ::posix_spawn_file_actions_destroy(&actions); }
    } actionsGuard{actions};

    posix_spawnattr_t attrs;
    if (const int error = ::posix_spawnattr_init(&attrs)) {
        return error;
    }
    struct AttrsGuard {
        posix_spawnattr_t& attrs;
        ~AttrsGuard() { ::posix_spawnattr_destroy(&attrs); }
    } attrsGuard{attrs};

    sigset_t empty{};
    sigset_t defaults{};
    ::sigemptyset(&empty);
    ::sigfillset(&defaults);
    // glibc's closefrom action uses close_range, with a fallback on older kernels.
    for (const int error : {
             ::posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO),
             ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0),
             ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0),
             ::posix_spawn_file_actions_addclosefrom_np(&actions, STDERR_FILENO + 1),
             ::posix_spawnattr_setsigmask(&attrs, &empty),
             ::posix_spawnattr_setsigdefault(&attrs, &defaults),
             ::posix_spawnattr_setflags(&attrs, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF)}) {
        if (error != 0) {
            return error;
        }
    }
    return ::posix_spawn(&pid, argv.front(), &actions, &attrs, argv.data(), env.data());
}

pid_t waitChild(pid_t pid, int* status, int flags) noexcept {
    pid_t waited = -1;
    do {
        waited = ::waitpid(pid, status, flags);
    } while (waited < 0 && errno == EINTR);
    return waited;
}

} // namespace

struct Process::State {
    pid_t pid = -1;
    UniqueFd stdoutFd;
    UniqueFd pidFd;
    core::WatchHandle stdoutWatch;
    core::WatchHandle exitWatch;
    core::Subscription retainedStatus;
    std::optional<int> status;
    // Once the child has exited, only drain the output already in the pipe.
    std::optional<std::size_t> remaining;
    Output output;
    Exit exit;
    bool stopped = false;

    void closeOutput() noexcept {
        stdoutWatch.cancel();
        stdoutFd.reset();
    }

    void signalChild(int signal) const noexcept {
        if (pidFd) {
            ::syscall(SYS_pidfd_send_signal, pidFd.get(), signal, nullptr, 0U);
        } else {
            ::kill(pid, signal);
        }
    }

    void stop() noexcept {
        stopped = true;
        closeOutput();
        exitWatch.cancel();
        retainedStatus.cancel();
        if (pid > 0 && !status && waitChild(pid, nullptr, WNOHANG) == 0) {
            signalChild(SIGTERM);
            pollfd ready{pidFd.get(), POLLIN, 0};
            const auto deadline = core::deadlineAfter(std::chrono::milliseconds(30));
            while (pidFd && core::monoNow() < deadline) {
                const auto wait = std::chrono::ceil<std::chrono::milliseconds>(
                    deadline - core::monoNow()).count();
                if (wait <= 0 || ::poll(&ready, 1, static_cast<int>(wait)) >= 0 || errno != EINTR) {
                    break;
                }
            }
            if (waitChild(pid, nullptr, WNOHANG) == 0) {
                signalChild(SIGKILL);
                waitChild(pid, nullptr, 0);
            }
        }
        pid = -1;
        pidFd.reset();
    }

    void finish(Result<int> result) {
        stop();
        if (auto callback = std::exchange(exit, {})) {
            try {
                callback(std::move(result));
            } catch (...) {
                // User callbacks cannot unwind through the platform loop.
            }
        }
    }

    void readOutput() {
        std::array<std::byte, 16 * 1024> buffer;
        for (int reads = 0; reads < 4 && stdoutFd; ++reads) {
            const auto size = std::min(buffer.size(), remaining.value_or(buffer.size()));
            const auto count = ::read(stdoutFd.get(), buffer.data(), size);
            if (count > 0) {
                const auto bytes = static_cast<std::size_t>(count);
                if (remaining) {
                    *remaining -= bytes;
                }
                try {
                    if (output) {
                        output(std::span(buffer.data(), bytes));
                    }
                } catch (...) {
                    if (!stopped) {
                        finish(processError("Process stdout callback failed"));
                    }
                    return;
                }
            } else if (count == 0 || (errno == EAGAIN && remaining)) {
                closeOutput();
            } else if (errno != EAGAIN && errno != EINTR) {
                finish(processError("Could not read child stdout", errno));
                return;
            }
        }
        if (!stopped && remaining && (!stdoutFd || *remaining == 0)) {
            finish(*status);
        }
    }

    void childExited() {
        if (!status) {
            int value = 0;
            const auto result = waitChild(pid, &value, WNOHANG);
            if (result == 0) {
                return;
            }
            if (result < 0) {
                finish(processError("Could not reap child", errno));
                return;
            }
            status = value;
        }
        exitWatch.cancel();
        retainedStatus.cancel();
        pidFd.reset();
        if (!stdoutFd) {
            finish(*status);
            return;
        }
        int bytes = 0;
        if (::ioctl(stdoutFd.get(), FIONREAD, &bytes) < 0) {
            finish(processError("Could not determine remaining child stdout", errno));
            return;
        }
        remaining = static_cast<std::size_t>(bytes);
        readOutput();
    }
};

Result<std::unique_ptr<Process>> Process::spawn(core::EventLoop& loop, Options options,
                                                 Output output, Exit exit) {
    try {
        if (options.argv.empty() || !options.argv.front().starts_with('/') ||
            !std::ranges::all_of(options.argv, validString) ||
            !std::ranges::all_of(options.environment, [](const auto& entry) {
                const auto equal = entry.find('=');
                return validString(entry) && equal != 0 && equal != entry.npos;
            })) {
            return processError("Invalid process argv or environment");
        }

        auto process = std::unique_ptr<Process>(new Process(std::make_shared<State>()));
        auto& state = *process->state_;
        state.output = std::move(output);
        state.exit = std::move(exit);

        int pipe[2];
        if (::pipe2(pipe, O_CLOEXEC) < 0) {
            return processError("Could not create child stdout pipe", errno);
        }
        state.stdoutFd.reset(pipe[0]);
        UniqueFd writeFd(pipe[1]);
        if (writeFd.get() <= STDERR_FILENO) {
            writeFd.reset(::fcntl(writeFd.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1));
            if (!writeFd) {
                return processError("Could not relocate child stdout pipe", errno);
            }
        }
        if (::fcntl(state.stdoutFd.get(), F_SETFL, O_NONBLOCK) < 0) {
            return processError("Could not make child stdout nonblocking", errno);
        }
        if (const int error = launch(state.pid, options, writeFd.get())) {
            return processError("Could not spawn process", error);
        }
        writeFd.reset();
        state.pidFd.reset(static_cast<int>(::syscall(SYS_pidfd_open, state.pid, 0U)));
        if (!state.pidFd) {
            return processError("Could not open child pidfd", errno);
        }
        if (auto* linuxLoop = dynamic_cast<EventLoop*>(&loop)) {
            auto retained = linuxLoop->retainChildStatus(state.pid, state.status);
            if (!retained) {
                return std::unexpected(retained.error());
            }
            state.retainedStatus = std::move(*retained);
        }
        const auto weak = std::weak_ptr(process->state_);
        auto stdoutWatch = loop.watch(state.stdoutFd.get(), core::ReadyMask::Read,
            [weak](core::ReadyMask) {
                if (auto owner = weak.lock()) {
                    owner->readOutput();
                }
            });
        if (!stdoutWatch) {
            return std::unexpected(stdoutWatch.error());
        }
        state.stdoutWatch = std::move(*stdoutWatch);
        auto exitWatch = loop.watch(state.pidFd.get(), core::ReadyMask::Read,
            [weak](core::ReadyMask) {
                if (auto owner = weak.lock()) {
                    owner->childExited();
                }
            });
        if (!exitWatch) {
            return std::unexpected(exitWatch.error());
        }
        state.exitWatch = std::move(*exitWatch);
        return process;
    } catch (const std::bad_alloc&) {
        return processError("Could not allocate process state");
    }
}

Process::~Process() { state_->stop(); }
pid_t Process::pid() const noexcept { return state_->pid; }
unsigned Process::fdCount() const noexcept {
    return static_cast<unsigned>(static_cast<bool>(state_->stdoutFd)) +
           static_cast<unsigned>(static_cast<bool>(state_->pidFd));
}

} // namespace jgt::os
