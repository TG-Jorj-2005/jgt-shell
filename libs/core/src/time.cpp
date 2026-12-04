#include <jgt/core/time.hpp>

namespace jgt::core {

MonoTime monoNow() noexcept {
    return MonoClock::now();
}

MonoTime deadlineAfter(MonoDuration delay, MonoTime now) noexcept {
    if (delay <= MonoDuration::zero()) {
        return now;
    }
    return now >= MonoTime::max() - delay ? MonoTime::max() : now + delay;
}

} // namespace jgt::core
