#pragma once

#include <array>
#include <algorithm>

#include <jgt/core/time.hpp>

namespace jgt::recovery {

class ProviderIsolation {
public:
    bool disabled() const noexcept { return disabled_; }

    // Success between failures does not end the rolling observation window.
    unsigned fail(core::MonoTime now) noexcept {
        if (disabled_) return static_cast<unsigned>(failures_.size());
        const auto first = std::find_if(failures_.begin(), failures_.begin() + count_, [now](auto at) {
            return now < core::deadlineAfter(std::chrono::seconds(60), at);
        });
        const auto last = failures_.begin() + count_;
        count_ = static_cast<unsigned>(last - first);
        if (first != failures_.begin()) std::move(first, last, failures_.begin());
        failures_[count_++] = now;
        disabled_ = count_ == failures_.size();
        return count_;
    }

private:
    std::array<core::MonoTime, 3> failures_{};
    unsigned count_ = 0;
    bool disabled_ = false;
};

} // namespace jgt::recovery
