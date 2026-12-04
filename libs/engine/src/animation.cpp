#include <jgt/engine/animation.hpp>

#include <cmath>

namespace jgt::engine {

Timeline::Sample Timeline::sample(core::MonoTime now, bool reducedMotion) const noexcept {
    if (reducedMotion || duration <= core::MonoDuration::zero()) {
        return {1, true};
    }
    const auto elapsed = now - start;
    if (elapsed >= duration) {
        return {1, true};
    }
    if (elapsed <= core::MonoDuration::zero()) {
        return {0, false};
    }
    const auto t = std::chrono::duration<float>(elapsed) / std::chrono::duration<float>(duration);
    const auto remaining = 1 - t;
    switch (easing) {
    case Easing::Linear:
        return {t, false};
    case Easing::EaseOutCubic:
        return {1 - remaining * remaining * remaining, false};
    case Easing::EaseInOutCubic:
        return {t < 0.5F ? 4 * t * t * t : 1 - 4 * remaining * remaining * remaining, false};
    case Easing::SpringLite:
        return {1 - remaining * remaining * std::cos(6 * t), false};
    }
    return {t, false};
}

} // namespace jgt::engine
