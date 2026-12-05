#pragma once

#include <cstdint>
#include <memory>

#include <jgt/core/result.hpp>
#include <jgt/core/subscription.hpp>
#include <jgt/core/time.hpp>

namespace jgt::os {
class EventLoop;
}

namespace jgt::core {

using BorrowedFd = int;

enum class ReadyMask : std::uint8_t {
    None = 0, Read = 1, Write = 2, Error = 4, Hangup = 8, PeerClosed = 16, Priority = 32
};

constexpr ReadyMask operator|(ReadyMask left, ReadyMask right) noexcept {
    return static_cast<ReadyMask>(static_cast<unsigned>(left) | static_cast<unsigned>(right));
}

constexpr bool hasReady(ReadyMask mask, ReadyMask flag) noexcept {
    return (static_cast<unsigned>(mask) & static_cast<unsigned>(flag)) != 0;
}

class WatchHandle {
public:
    WatchHandle() = default;
    WatchHandle(WatchHandle&&) noexcept = default;
    WatchHandle& operator=(WatchHandle&&) noexcept = default;

    void cancel() noexcept { subscription_.cancel(); }
    explicit operator bool() const noexcept { return static_cast<bool>(subscription_); }

private:
    friend class jgt::os::EventLoop;
    WatchHandle(std::weak_ptr<void> owner, std::uint64_t id, Subscription subscription)
        : owner_(std::move(owner)), id_(id), subscription_(std::move(subscription)) {}

    std::weak_ptr<void> owner_;
    std::uint64_t id_ = 0;
    Subscription subscription_;
};

using TimerHandle = Subscription;

class EventLoop {
public:
    using WatchCallback = std::move_only_function<void(ReadyMask)>;

    virtual ~EventLoop() = default;
    // The FD remains borrowed. Unregister it before closing it. Callbacks must bound their work.
    virtual Result<WatchHandle> watch(BorrowedFd fd, ReadyMask interest,
                                      WatchCallback callback) = 0;
    virtual Result<void> modify(const WatchHandle& watch, ReadyMask interest) = 0;
    virtual Result<TimerHandle> at(MonoTime when, Task task) = 0;
    Result<TimerHandle> after(MonoDuration delay, Task task) {
        return at(deadlineAfter(delay), std::move(task));
    }
    virtual Result<void> post(Task task) = 0;
    virtual Result<void> run() = 0;
    virtual void stop() noexcept = 0;
};

} // namespace jgt::core
