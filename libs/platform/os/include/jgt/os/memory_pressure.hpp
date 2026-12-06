#pragma once

#include <optional>
#include <utility>

#include <jgt/core/event_loop.hpp>
#include <jgt/core/resource_policy.hpp>

namespace jgt::os {

struct MemoryInfo {
    std::uint64_t totalBytes;
    std::optional<std::uint64_t> availableBytes;
};

Result<double> parsePsiSomeAvg10(std::string_view contents) noexcept;
// Cumulative "some" stall in microseconds (the `total=` field).
Result<std::uint64_t> parsePsiSomeTotal(std::string_view contents) noexcept;

// Confirms PSI trigger wakeups against the kernel's cumulative stall. Some kernels wake
// unprivileged triggers every averaging period without the configured stall (measured on
// 7.3.6: a 150 ms / 2 s trigger fired every 2-3 s with under 50 us of stall). A wakeup counts
// only when the stall grew by the threshold since the previous reading; repeated unconfirmed
// wakeups mark the trigger unreliable so the monitor can use MemAvailable sampling instead.
class PsiTriggerFilter {
public:
    enum class Verdict { Confirmed, Ignored, Unreliable };
    static constexpr std::uint64_t thresholdMicros = 150'000;
    static constexpr unsigned unreliableAfter = 3;

    void baseline(std::optional<std::uint64_t> total) noexcept { last_ = total; }
    // An unreadable total cannot disprove the wakeup, so it is trusted.
    Verdict onWakeup(std::optional<std::uint64_t> total) noexcept {
        if (!total) {
            spurious_ = 0;
            return Verdict::Confirmed;
        }
        const auto previous = std::exchange(last_, total);
        if (!previous || *total < *previous || *total - *previous >= thresholdMicros) {
            spurious_ = 0;
            return Verdict::Confirmed;
        }
        return ++spurious_ >= unreliableAfter ? Verdict::Unreliable : Verdict::Ignored;
    }

private:
    std::optional<std::uint64_t> last_;
    unsigned spurious_ = 0;
};

Result<MemoryInfo> parseMemoryInfo(std::string_view contents) noexcept;
Result<MemoryInfo> readMemoryInfo() noexcept;

enum class PsiEvent { Triggered, Unavailable };

class MemoryPressureSource {
public:
    using Watch = std::move_only_function<void(PsiEvent)>;

    virtual ~MemoryPressureSource() = default;
    // Deliver events on the loop after registration returns.
    virtual Result<core::Subscription> watchPsi(Watch callback) = 0;
    virtual Result<double> readPsiAvg10() noexcept = 0;
    virtual Result<MemoryInfo> readMemInfo() noexcept = 0;
};

class MemoryPressureMonitor {
public:
    // The loop and policy must outlive the monitor. All operations run on the loop thread.
    static Result<std::unique_ptr<MemoryPressureMonitor>> start(
        core::EventLoop& loop, core::ResourcePolicy& policy);
    static Result<std::unique_ptr<MemoryPressureMonitor>> start(
        core::EventLoop& loop, core::ResourcePolicy& policy,
        std::unique_ptr<MemoryPressureSource> source, core::MonotonicNow now = core::monoNow);

    ~MemoryPressureMonitor();
    MemoryPressureMonitor(const MemoryPressureMonitor&) = delete;
    MemoryPressureMonitor& operator=(const MemoryPressureMonitor&) = delete;
    std::optional<Error> lastError() const noexcept;

private:
    struct State;
    explicit MemoryPressureMonitor(std::shared_ptr<State> state) : state_(std::move(state)) {}

    std::shared_ptr<State> state_;
};

} // namespace jgt::os
