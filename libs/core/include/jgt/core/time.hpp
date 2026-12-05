#pragma once

#include <chrono>
#include <functional>

namespace jgt::core {

using MonoClock = std::chrono::steady_clock;
using MonoTime = MonoClock::time_point;
using MonoDuration = MonoClock::duration;
using MonotonicNow = std::move_only_function<MonoTime() const noexcept>;

MonoTime monoNow() noexcept;
MonoTime deadlineAfter(MonoDuration delay, MonoTime now = monoNow()) noexcept;

} // namespace jgt::core
