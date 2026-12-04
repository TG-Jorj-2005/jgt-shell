#pragma once

#include <chrono>

namespace jgt::core {

using MonoClock = std::chrono::steady_clock;
using MonoTime = MonoClock::time_point;
using MonoDuration = MonoClock::duration;

MonoTime monoNow() noexcept;
MonoTime deadlineAfter(MonoDuration delay, MonoTime now = monoNow()) noexcept;

} // namespace jgt::core
