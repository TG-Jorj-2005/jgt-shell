#include <jgt/os/event_loop.hpp>

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>

#include <pthread.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <sys/wait.h>

#include <jgt/os/unique_fd.hpp>

namespace jgt::os {
namespace {

using core::ReadyMask;
constexpr std::uint64_t postId = 1;
constexpr std::uint64_t timerId = 2;
constexpr std::uint64_t signalId = 3;
constexpr std::size_t batchSize = 32;
constexpr std::size_t registrationLimit = 1024;
constexpr std::array managedSignals{SIGINT, SIGTERM, SIGHUP, SIGCHLD};
std::atomic_bool ownsSignals = false;

std::unexpected<Error> loopError(std::string_view message, std::optional<int> error = {}) noexcept {
    return fail(ErrorCode::CORE_003, message, error);
}

void wake(int fd) noexcept {
    const std::uint64_t value = 1;
    while (::write(fd, &value, sizeof(value)) == -1 && errno == EINTR) {
    }
    // A saturated nonblocking eventfd is already readable.
}

void consumeCounter(int fd) noexcept {
    std::uint64_t value = 0;
    while (::read(fd, &value, sizeof(value)) == -1 && errno == EINTR) {
    }
}

std::uint32_t epollInterest(ReadyMask mask) noexcept {
    std::uint32_t events = 0;
    if (core::hasReady(mask, ReadyMask::Read)) {
        events |= EPOLLIN;
    }
    if (core::hasReady(mask, ReadyMask::Write)) {
        events |= EPOLLOUT;
    }
    if (core::hasReady(mask, ReadyMask::PeerClosed)) {
        events |= EPOLLRDHUP;
    }
    if (core::hasReady(mask, ReadyMask::Priority)) {
        events |= EPOLLPRI;
    }
    return events;
}

ReadyMask readyFrom(std::uint32_t events) noexcept {
    auto mask = ReadyMask::None;
    if ((events & EPOLLIN) != 0) {
        mask = mask | ReadyMask::Read;
    }
    if ((events & EPOLLOUT) != 0) {
        mask = mask | ReadyMask::Write;
    }
    if ((events & EPOLLERR) != 0) {
        mask = mask | ReadyMask::Error;
    }
    if ((events & EPOLLHUP) != 0) {
        mask = mask | ReadyMask::Hangup;
    }
    if ((events & EPOLLRDHUP) != 0) {
        mask = mask | ReadyMask::PeerClosed;
    }
    if ((events & EPOLLPRI) != 0) {
        mask = mask | ReadyMask::Priority;
    }
    return mask;
}

class SignalMask {
public:
    ~SignalMask() {
        if (installed_) {
            ::pthread_sigmask(SIG_UNBLOCK, &restore_, nullptr);
        }
        if (owned_) {
            ownsSignals.store(false);
        }
    }

    Result<UniqueFd> open() {
        if (ownsSignals.exchange(true)) {
            return loopError("A signal-handling event loop already exists");
        }
        owned_ = true;
        sigset_t mask{};
        sigset_t original{};
        ::sigemptyset(&mask);
        ::sigemptyset(&restore_);
        for (auto signal : managedSignals) {
            ::sigaddset(&mask, signal);
        }
        if (const int error = ::pthread_sigmask(SIG_BLOCK, &mask, &original); error != 0) {
            return loopError("Could not block loop signals", error);
        }
        for (auto signal : managedSignals) {
            if (::sigismember(&original, signal) == 0) {
                ::sigaddset(&restore_, signal);
            }
        }
        installed_ = true;
        UniqueFd fd(::signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK));
        if (!fd) {
            return loopError("Could not open signalfd", errno);
        }
        return fd;
    }

private:
    sigset_t restore_{};
    bool owned_ = false;
    bool installed_ = false;
};

} // namespace

struct EventLoop::ControlSignal::Channel {
    explicit Channel(UniqueFd descriptor) : fd(std::move(descriptor)) {}
    UniqueFd fd;
};

struct EventLoop::State {
    struct Watch {
        int fd;
        WatchCallback callback;
    };
    using TimerKey = std::pair<core::MonoTime, std::uint64_t>;

    SignalMask mask;
    UniqueFd epoll;
    UniqueFd postsFd;
    UniqueFd timersFd;
    std::unique_ptr<TimerLatency> latency;
    UniqueFd signalsFd;
    std::unordered_map<std::uint64_t, std::shared_ptr<Watch>> watches;
    std::map<TimerKey, core::Task> timers;
    std::uint64_t nextId = signalId + 1;
    std::mutex postsMutex;
    std::deque<core::Task> posts;
    std::atomic_bool stopping = false;
    bool running = false;
    bool reapPending = false;
    std::optional<Error> failure;
    std::shared_ptr<std::move_only_function<void(int)>> signalCallback;
    std::shared_ptr<std::move_only_function<void(pid_t, int)>> childCallback;
    std::unordered_map<pid_t, std::optional<int>*> childStatuses;

    Result<void> registerFd(int operation, int fd, std::uint64_t id, std::uint32_t events) {
        epoll_event event{};
        event.events = events;
        event.data.u64 = id;
        if (::epoll_ctl(epoll.get(), operation, fd, &event) == -1) {
            return loopError("Could not update epoll registration", errno);
        }
        return {};
    }

    void remove(std::uint64_t id) noexcept {
        auto watch = watches.extract(id);
        if (!watch.empty()) {
            ::epoll_ctl(epoll.get(), EPOLL_CTL_DEL, watch.mapped()->fd, nullptr);
        }
    }

    void stop() noexcept {
        stopping.store(true);
        wake(postsFd.get());
    }

    Result<void> armTimer() {
        itimerspec timer{};
        if (!timers.empty()) {
            // Both supported Linux toolchains map steady_clock to CLOCK_MONOTONIC.
            const auto deadline = std::max(timers.begin()->first.first.time_since_epoch(),
                                           core::MonoDuration{1});
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(deadline);
            const auto fraction = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - seconds);
            timer.it_value.tv_sec = seconds.count();
            timer.it_value.tv_nsec = fraction.count();
        }
        if (::timerfd_settime(timersFd.get(), TFD_TIMER_ABSTIME, &timer, nullptr) == -1) {
            return loopError("Could not arm timerfd", errno);
        }
        return {};
    }

    void rearmOrStop() noexcept {
        if (const auto armed = armTimer(); !armed) {
            failure = armed.error();
            stop();
        }
    }

    void removeTimer(const TimerKey& key) noexcept {
        if (auto removed = timers.extract(key); !removed.empty()) {
            rearmOrStop();
        }
    }

    void dispatchTimers() {
        consumeCounter(timersFd.get());
        const auto now = core::monoNow();
        if (latency && !timers.empty() && timers.begin()->first.first <= now) {
            const auto late = std::chrono::duration_cast<std::chrono::microseconds>(now - timers.begin()->first.first);
            latency->add(static_cast<std::uint64_t>(late.count()));
        }
        for (std::size_t count = 0; count < batchSize && !stopping && !timers.empty(); ++count) {
            if (timers.begin()->first.first > now) {
                break;
            }
            auto timer = timers.extract(timers.begin());
            timer.mapped()();
        }
        rearmOrStop();
    }

    void dispatchPosts() {
        consumeCounter(postsFd.get());
        for (std::size_t count = 0; count < batchSize && !stopping; ++count) {
            core::Task task;
            {
                const std::scoped_lock lock(postsMutex);
                if (posts.empty()) {
                    break;
                }
                task = std::move(posts.front());
                posts.pop_front();
            }
            task();
        }
        {
            const std::scoped_lock lock(postsMutex);
            if (!posts.empty()) {
                wake(postsFd.get());
            }
        }
        if (reapPending && !stopping) {
            reapChildren();
        }
    }

    void reapChildren() {
        for (std::size_t count = 0; count < batchSize && !stopping; ++count) {
            int status = 0;
            const auto child = ::waitpid(-1, &status, WNOHANG);
            if (child < 0 && errno == EINTR) {
                continue;
            }
            if (child <= 0) {
                reapPending = false;
                return;
            }
            if (auto owned = childStatuses.extract(child); !owned.empty()) {
                *owned.mapped() = status;
            } else if (auto callback = childCallback) {
                (*callback)(child, status);
            }
        }
        reapPending = true;
        wake(postsFd.get());
    }

    void dispatchSignals() {
        bool childrenChanged = false;
        for (std::size_t count = 0; count < batchSize && !stopping; ++count) {
            signalfd_siginfo signal{};
            const auto bytes = ::read(signalsFd.get(), &signal, sizeof(signal));
            if (bytes != sizeof(signal)) {
                if (bytes == -1 && errno == EINTR) {
                    continue;
                }
                break;
            }
            const auto number = static_cast<int>(signal.ssi_signo);
            childrenChanged |= number == SIGCHLD;
            if (number == SIGINT || number == SIGTERM) {
                stop();
            }
            if (auto callback = signalCallback) {
                (*callback)(number);
            }
        }
        if (childrenChanged && !stopping) {
            reapChildren();
        }
    }

    void dispatch(std::uint64_t id, ReadyMask ready) {
        switch (id) {
        case postId: dispatchPosts(); break;
        case timerId: dispatchTimers(); break;
        case signalId: dispatchSignals(); break;
        default:
            if (const auto found = watches.find(id); found != watches.end()) {
                auto watch = found->second;
                watch->callback(ready);
            }
        }
    }
};

Result<std::unique_ptr<EventLoop>> EventLoop::create(bool inspect) {
    try {
        auto state = std::make_shared<State>();
        if (inspect) state->latency = std::make_unique<TimerLatency>();
        auto signals = state->mask.open();
        if (!signals) {
            return std::unexpected(signals.error());
        }
        state->signalsFd = std::move(*signals);
        state->epoll.reset(::epoll_create1(EPOLL_CLOEXEC));
        if (!state->epoll) {
            return loopError("Could not create epoll", errno);
        }
        state->postsFd.reset(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        if (!state->postsFd) {
            return loopError("Could not create post eventfd", errno);
        }
        state->timersFd.reset(::timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK));
        if (!state->timersFd) {
            return loopError("Could not create monotonic timerfd", errno);
        }
        for (const auto& [fd, id] : std::array{
                 std::pair{state->postsFd.get(), postId}, std::pair{state->timersFd.get(), timerId},
                 std::pair{state->signalsFd.get(), signalId}}) {
            if (auto result = state->registerFd(EPOLL_CTL_ADD, fd, id, EPOLLIN); !result) {
                return std::unexpected(result.error());
            }
        }
        return std::unique_ptr<EventLoop>(new EventLoop(std::move(state)));
    } catch (const std::bad_alloc&) {
        return loopError("Could not allocate event loop");
    }
}

EventLoop::~EventLoop() = default;

Result<core::WatchHandle> EventLoop::watch(core::BorrowedFd fd, ReadyMask interest,
                                          WatchCallback callback) {
    if (fd < 0 || !callback || state_->watches.size() >= registrationLimit ||
        state_->nextId == 0) {
        return loopError("Invalid watch or watch limit reached");
    }
    try {
        const auto id = state_->nextId++;
        core::Subscription cancellation([owner = std::weak_ptr(state_), id]() noexcept {
            if (auto state = owner.lock()) {
                state->remove(id);
            }
        });
        auto registered = state_->registerFd(EPOLL_CTL_ADD, fd, id, epollInterest(interest));
        if (!registered) {
            return std::unexpected(registered.error());
        }
        try {
            state_->watches.emplace(id, std::make_shared<State::Watch>(State::Watch{fd, std::move(callback)}));
        } catch (const std::bad_alloc&) {
            ::epoll_ctl(state_->epoll.get(), EPOLL_CTL_DEL, fd, nullptr);
            throw;
        }
        return core::WatchHandle(state_, id, std::move(cancellation));
    } catch (const std::bad_alloc&) {
        return loopError("Could not allocate watch");
    }
}

Result<void> EventLoop::modify(const core::WatchHandle& watch, ReadyMask interest) {
    if (!watch || watch.owner_.lock().get() != state_.get()) {
        return loopError("Watch is inactive or belongs to another event loop");
    }
    const auto registered = state_->watches.find(watch.id_);
    if (registered == state_->watches.end()) {
        return loopError("Watch registration is stale");
    }
    return state_->registerFd(EPOLL_CTL_MOD, registered->second->fd, watch.id_, epollInterest(interest));
}

Result<core::TimerHandle> EventLoop::at(core::MonoTime when, core::Task task) {
    if (!task || state_->timers.size() >= registrationLimit || state_->nextId == 0) {
        return loopError("Invalid timer or timer limit reached");
    }
    try {
        const auto key = State::TimerKey{when, state_->nextId++};
        core::TimerHandle cancellation([owner = std::weak_ptr(state_), key]() noexcept {
            if (auto state = owner.lock()) {
                state->removeTimer(key);
            }
        });
        state_->timers.emplace(key, std::move(task));
        if (auto armed = state_->armTimer(); !armed) {
            return std::unexpected(armed.error());
        }
        return cancellation;
    } catch (const std::bad_alloc&) {
        return loopError("Could not allocate timer");
    }
}

Result<void> EventLoop::post(core::Task task) {
    if (!task) {
        return loopError("Missing posted task");
    }
    try {
        const std::scoped_lock lock(state_->postsMutex);
        if (state_->stopping || state_->posts.size() >= postCapacity) {
            return loopError("Event loop post queue is full or stopping");
        }
        state_->posts.push_back(std::move(task));
        wake(state_->postsFd.get());
        return {};
    } catch (const std::bad_alloc&) {
        return loopError("Could not allocate posted task");
    }
}

void EventLoop::ControlSignal::signal() const noexcept {
    if (channel_) {
        wake(channel_->fd.get());
    }
}

Result<EventLoop::ControlRegistration> EventLoop::reserveControl(core::Task callback) {
    if (!callback) {
        return loopError("Missing control callback");
    }
    try {
        UniqueFd fd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        if (!fd) {
            return loopError("Could not reserve control eventfd", errno);
        }
        auto channel = std::make_shared<ControlSignal::Channel>(std::move(fd));
        auto registration = watch(channel->fd.get(), ReadyMask::Read,
                                  [channel, task = std::move(callback)](ReadyMask) mutable {
                                      consumeCounter(channel->fd.get());
                                      task();
                                  });
        if (!registration) {
            return std::unexpected(registration.error());
        }
        return ControlRegistration{ControlSignal(std::move(channel)), std::move(*registration)};
    } catch (const std::bad_alloc&) {
        return loopError("Could not allocate control channel");
    }
}

Result<void> EventLoop::run() {
    return runWithHooks(nullptr);
}

Result<void> EventLoop::run(WaitHooks hooks) {
    return runWithHooks(&hooks);
}

Result<void> EventLoop::runWithHooks(WaitHooks* hooks) {
    auto state = state_;
    if (state->running || (hooks && (!hooks->prepare || !hooks->resolve ||
                                   !hooks->source || hooks->source.owner_.lock().get() != state.get()))) {
        return loopError("Event loop is already running or wait hooks are invalid");
    }
    const auto hookId = hooks ? hooks->source.id_ : 0;
    struct Running {
        bool& active;
        ~Running() { active = false; }
    } running{state->running};
    state->running = true;
    try {
        std::array<epoll_event, batchSize> ready{};
        while (!state->stopping) {
            if (hooks) {
                if (!state->watches.contains(hookId)) {
                    return loopError("Wait hook source was unregistered");
                }
                if (auto prepared = hooks->prepare(); !prepared) {
                    return prepared;
                }
            }
            // A prepare handler may also request shutdown. Still resolve its prepared read.
            const int count = ::epoll_wait(state->epoll.get(), ready.data(),
                                          static_cast<int>(ready.size()), state->stopping ? 0 : -1);
            const int error = errno;
            if (hooks) {
                auto mask = ReadyMask::None;
                for (int index = 0; index < count; ++index) {
                    const auto& event = ready[static_cast<std::size_t>(index)];
                    if (event.data.u64 == hookId) {
                        mask = readyFrom(event.events);
                        break;
                    }
                }
                if (auto resolved = hooks->resolve(mask); !resolved) {
                    return resolved;
                }
            }
            if (count < 0 && error != EINTR) {
                return loopError("epoll wait failed", error);
            }
            for (int index = 0; index < count && !state->stopping; ++index) {
                const auto& event = ready[static_cast<std::size_t>(index)];
                state->dispatch(event.data.u64, readyFrom(event.events));
            }
        }
    } catch (...) {
        state->stop();
        return fail(ErrorCode::CORE_001, "Event loop callback failed");
    }
    if (state->failure) {
        return std::unexpected(*state->failure);
    }
    return {};
}

TimerLatency::Summary EventLoop::timerLatency() const noexcept {
    return state_->latency ? state_->latency->summary() : TimerLatency::Summary{};
}

void EventLoop::stop() noexcept {
    state_->stop();
}

void EventLoop::onSignal(std::move_only_function<void(int)> callback) {
    state_->signalCallback = callback ? std::make_shared<decltype(callback)>(std::move(callback)) : nullptr;
}

void EventLoop::onChildExit(std::move_only_function<void(pid_t, int)> callback) {
    state_->childCallback = callback ? std::make_shared<decltype(callback)>(std::move(callback)) : nullptr;
}

Result<core::Subscription> EventLoop::retainChildStatus(pid_t pid, std::optional<int>& status) {
    try {
        core::Subscription cancellation([owner = std::weak_ptr(state_), pid, slot = &status]() noexcept {
            if (auto state = owner.lock()) {
                const auto found = state->childStatuses.find(pid);
                if (found != state->childStatuses.end() && found->second == slot) {
                    state->childStatuses.erase(found);
                }
            }
        });
        if (!state_->childStatuses.emplace(pid, &status).second) {
            return loopError("Child status is already retained");
        }
        return cancellation;
    } catch (const std::bad_alloc&) {
        return loopError("Could not retain child status");
    }
}

} // namespace jgt::os
