#pragma once

#include <jgt/core/time.hpp>

namespace jgt::engine {

enum class Easing { Linear, EaseOutCubic, EaseInOutCubic, SpringLite };

struct Timeline {
    core::MonoTime start{};
    core::MonoDuration duration{};
    Easing easing = Easing::Linear;

    struct Sample {
        float progress;
        bool finished;
    };

    Sample sample(core::MonoTime now, bool reducedMotion = false) const noexcept;
};

} // namespace jgt::engine
