#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace jgt::os {

class TimerLatency {
public:
    static constexpr std::size_t capacity = 1024;

    struct Summary {
        std::size_t samples;
        std::uint64_t p50, p95, p99, max;
    };

    // Values are timer dispatch lateness in microseconds.
    void add(std::uint64_t microseconds) noexcept {
        values_[next_] = microseconds;
        next_ = (next_ + 1) % capacity;
        count_ = std::min(count_ + 1, capacity);
    }

    Summary summary() const noexcept {
        if (count_ == 0) return {};
        auto sorted = values_;
        std::sort(sorted.data(), sorted.data() + count_);
        const auto percentile = [&](std::size_t percent) {
            return sorted[(count_ * percent + 99) / 100 - 1];
        };
        return {count_, percentile(50), percentile(95), percentile(99), sorted[count_ - 1]};
    }

private:
    std::array<std::uint64_t, capacity> values_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
};

} // namespace jgt::os
