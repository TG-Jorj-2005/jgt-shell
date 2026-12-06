#pragma once

#include <memory>
#include <sys/types.h>

#include <jgt/core/event_loop.hpp>
#include <jgt/os/timer_latency.hpp>

namespace jgt::os {

class EventLoop final : public core::EventLoop {
public:
    static constexpr std::size_t postCapacity = 256;

    class ControlSignal {
    public:
        void signal() const noexcept;

    private:
        friend class EventLoop;
        struct Channel;
        explicit ControlSignal(std::shared_ptr<Channel> channel) : channel_(std::move(channel)) {}
        std::shared_ptr<Channel> channel_;
    };

    struct ControlRegistration {
        ControlSignal signal;
        core::WatchHandle watch;
    };

    struct WaitHooks {
        const core::WatchHandle& source;
        std::move_only_function<Result<void>()> prepare;
        std::move_only_function<Result<void>(core::ReadyMask)> resolve;
    };

    // Create on the main thread before other threads. Owns INT, TERM, HUP and CHLD handling.
    static Result<std::unique_ptr<EventLoop>> create(bool inspect = false);
    ~EventLoop() override;
    TimerLatency::Summary timerLatency() const noexcept;

    Result<core::WatchHandle> watch(core::BorrowedFd fd, core::ReadyMask interest,
                                    WatchCallback callback) override;
    Result<void> modify(const core::WatchHandle& watch, core::ReadyMask interest) override;
    Result<core::TimerHandle> at(core::MonoTime when, core::Task task) override;
    Result<void> post(core::Task task) override;
    Result<ControlRegistration> reserveControl(core::Task callback);
    Result<void> run() override;
    // Resolve prepared reads before dispatching any normal callback, including on EINTR.
    Result<void> run(WaitHooks hooks);
    void stop() noexcept override;

    // INT and TERM always stop the loop. Process-owned children report through Process.
    void onSignal(std::move_only_function<void(int)> callback);
    void onChildExit(std::move_only_function<void(pid_t, int)> callback);

private:
    friend class Process;
    Result<core::Subscription> retainChildStatus(pid_t pid, std::optional<int>& status);
    struct State;
    explicit EventLoop(std::shared_ptr<State> state) : state_(std::move(state)) {}
    Result<void> runWithHooks(WaitHooks* hooks);

    std::shared_ptr<State> state_;
};

} // namespace jgt::os
