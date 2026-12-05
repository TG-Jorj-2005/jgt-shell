#pragma once

#include <algorithm>

#include <jgt/core/time.hpp>

namespace jgt::core {

class TokenBucket {
public:
    // Clamp capacity to [1, 1024] tokens and the refill interval to [1 ms, 1 h].
    TokenBucket(int capacity, MonoDuration refillInterval, MonoTime now) noexcept
        : interval_(std::clamp(refillInterval, MonoDuration(std::chrono::milliseconds(1)),
                               MonoDuration(std::chrono::hours(1)))),
          capacity_(std::clamp(capacity, 1, 1024) * interval_),
          credit_(capacity_), lastUse_(now) {}

    bool tryConsume(MonoTime now) noexcept {
        now = std::max(now, lastUse_);
        const auto missing = capacity_ - credit_;
        // Check for a full refill before subtracting timestamps that may span the clock's range.
        const auto refill = lastUse_ <= MonoTime::max() - missing && now >= lastUse_ + missing
            ? missing : now - lastUse_;
        const auto available = credit_ + refill;
        if (available < interval_) {
            return false;
        }
        credit_ = available - interval_;
        lastUse_ = now;
        return true;
    }

private:
    // Measure credit in time so a partial refill survives a successful consume.
    MonoDuration interval_;
    MonoDuration capacity_;
    MonoDuration credit_;
    MonoTime lastUse_;
};

} // namespace jgt::core
