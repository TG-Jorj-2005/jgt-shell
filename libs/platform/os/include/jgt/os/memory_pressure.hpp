#pragma once

#include <jgt/core/event_loop.hpp>
#include <jgt/core/resource_policy.hpp>

namespace jgt::os {

struct MemoryInfo {
    std::uint64_t totalBytes;
    std::optional<std::uint64_t> availableBytes;
};

Result<double> parsePsiSomeAvg10(std::string_view contents) noexcept;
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
