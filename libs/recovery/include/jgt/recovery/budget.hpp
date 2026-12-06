#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <jgt/core/time.hpp>

namespace jgt::recovery {

enum class RecoveryState { Idle, Waiting, Attempting, Succeeded, Exhausted };

struct BudgetLimits {
    std::uint32_t attempts;
    core::MonoDuration window;
    core::MonoDuration initialBackoff;
    core::MonoDuration maxBackoff;
    core::MonoDuration cooldown;
};

// One campaign at a time. Callers supply monotonic time and own timers and reporting.
class RecoveryBudget {
public:
    explicit RecoveryBudget(BudgetLimits limits) noexcept : limits_(limits) {}

    RecoveryState state() const noexcept { return state_; }
    std::uint32_t attempts() const noexcept { return attempts_; }

    std::optional<core::MonoTime> schedule(core::MonoTime now) noexcept {
        if (state_ == RecoveryState::Exhausted || state_ == RecoveryState::Attempting) return {};
        if (state_ == RecoveryState::Waiting) return due_;
        if (!end_) {
            end_ = core::deadlineAfter(limits_.window, now);
            backoff_ = std::min(limits_.initialBackoff, limits_.maxBackoff);
        }
        due_ = core::deadlineAfter(backoff_, now);
        if (attempts_ >= limits_.attempts || due_ >= *end_) {
            exhaust(now);
            return {};
        }
        state_ = RecoveryState::Waiting;
        return due_;
    }

    bool begin(core::MonoTime now) noexcept {
        if (state_ != RecoveryState::Waiting || now < due_) return false;
        if (now >= *end_) {
            exhaust(now);
            return false;
        }
        ++attempts_;
        backoff_ += std::min(backoff_, limits_.maxBackoff - backoff_);
        state_ = RecoveryState::Attempting;
        return true;
    }

    void finish(bool succeeded) noexcept {
        if (state_ != RecoveryState::Attempting) return;
        state_ = succeeded ? RecoveryState::Succeeded : RecoveryState::Idle;
        if (succeeded) {
            attempts_ = 0;
            end_.reset();
        }
    }

    void exhaust(core::MonoTime now) noexcept {
        if (state_ == RecoveryState::Exhausted) return;
        state_ = RecoveryState::Exhausted;
        cooldownUntil_ = core::deadlineAfter(limits_.cooldown, now);
    }

    bool coolingDown(core::MonoTime now) const noexcept {
        return state_ == RecoveryState::Exhausted && now < cooldownUntil_;
    }

    bool rearm(core::MonoTime now) noexcept {
        if (state_ != RecoveryState::Exhausted || coolingDown(now)) return false;
        *this = RecoveryBudget(limits_);
        return true;
    }

private:
    BudgetLimits limits_;
    RecoveryState state_ = RecoveryState::Idle;
    std::uint32_t attempts_ = 0;
    std::optional<core::MonoTime> end_;
    core::MonoTime due_{};
    core::MonoTime cooldownUntil_{};
    core::MonoDuration backoff_{};
};

} // namespace jgt::recovery
