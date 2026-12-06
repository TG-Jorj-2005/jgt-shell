#include <jgt/recovery/recovery.hpp>

#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define JGT_OWN_FATAL_SIGNALS 0
#endif
#endif
#ifndef JGT_OWN_FATAL_SIGNALS
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define JGT_OWN_FATAL_SIGNALS 0
#else
#define JGT_OWN_FATAL_SIGNALS 1
#endif
#endif

namespace jgt::recovery {

#if JGT_OWN_FATAL_SIGNALS
namespace {

constexpr std::array fatalSignals{SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
volatile sig_atomic_t markerDirectory = -1;

void handleCrash(int signal) {
    const int directory = markerDirectory;
    if (directory >= 0) {
        // Exclusive creation also rejects preexisting hard links, FIFOs and device nodes.
        const int file = ::openat(directory, "crash-marker",
                                  O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_TRUNC | O_NOFOLLOW, 0600);
        if (file >= 0) {
            timespec now{};
            ::clock_gettime(CLOCK_MONOTONIC, &now);
            const CrashMarker marker{now.tv_sec, static_cast<std::int32_t>(now.tv_nsec), signal};
            const auto* data = reinterpret_cast<const char*>(&marker);
            std::size_t remaining = sizeof marker;
            while (remaining > 0) {
                const auto written = ::write(file, data, remaining);
                if (written < 0 && errno == EINTR) continue;
                if (written <= 0) break;
                data += written;
                remaining -= static_cast<std::size_t>(written);
            }
            ::close(file);
        }
    }
    struct sigaction action {};
    action.sa_handler = SIG_DFL;
    ::sigemptyset(&action.sa_mask);
    if (::sigaction(signal, &action, nullptr) == 0 && ::raise(signal) == 0) return;
    ::_exit(128 + signal);
}

} // namespace

struct CrashHandler::State {
    std::array<std::byte, 64 * 1024> stack{};
    stack_t previousStack{};
    std::array<struct sigaction, fatalSignals.size()> previous{};
    std::size_t installed = 0;
    bool stackInstalled = false;

    ~State() {
        while (installed > 0) {
            --installed;
            ::sigaction(fatalSignals[installed], &previous[installed], nullptr);
        }
        markerDirectory = -1;
        if (stackInstalled) ::sigaltstack(&previousStack, nullptr);
    }
};

CrashHandler::CrashHandler(int directory) {
    if (markerDirectory != -1) return;
    auto state = std::make_unique<State>();
    const stack_t stack{state->stack.data(), 0, state->stack.size()};
    if (::sigaltstack(&stack, &state->previousStack) != 0) return;
    state->stackInstalled = true;
    markerDirectory = directory;
    struct sigaction action {};
    action.sa_handler = handleCrash;
    action.sa_flags = SA_ONSTACK;
    ::sigemptyset(&action.sa_mask);
    for (const int signal : fatalSignals) ::sigaddset(&action.sa_mask, signal);
    for (const int signal : fatalSignals) {
        if (::sigaction(signal, &action, &state->previous[state->installed]) != 0) return;
        ++state->installed;
    }
    state_ = std::move(state);
}
#else
struct CrashHandler::State {};
CrashHandler::CrashHandler(int) {}
#endif

CrashHandler::~CrashHandler() = default;
bool CrashHandler::installed() const noexcept { return static_cast<bool>(state_); }

} // namespace jgt::recovery
