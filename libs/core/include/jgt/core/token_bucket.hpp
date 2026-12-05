#pragma once

#include <algorithm>

#include <jgt/core/time.hpp>

namespace jgt::core {

class TokenBucket {
public:
    // Both limits are positive, and consumers supply nondecreasing monotonic timestamps.
    TokenBucket(int capacity, MonoDuration refillInterval, MonoTime now) noexcept
        : interval_(refillInterval), capacity_(capacity * refillInterval),
          credit_(capacity_), lastUse_(now) {}

    bool tryConsume(MonoTime now) noexcept {
        const auto available = credit_ + std::min(now - lastUse_, capacity_ - credit_);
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
