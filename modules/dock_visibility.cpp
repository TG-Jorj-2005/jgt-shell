#include <jgt/desktop/dock_visibility.hpp>

namespace jgt::desktop {

void DockVisibility::configure(bool enabled, bool autoHide, core::MonoDuration delay) noexcept {
    enabled_ = enabled;
    autoHide_ = autoHide;
    delay_ = delay;
    visible_ = enabled && !autoHide;
    edge_ = dock_ = false;
    deadline_.reset();
}

void DockVisibility::suppress(bool fullscreen) noexcept {
    if (fullscreen_ == fullscreen) return;
    fullscreen_ = fullscreen;
    if (autoHide_) {
        visible_ = edge_ = dock_ = false;
        deadline_.reset();
    }
}

void DockVisibility::edge(bool inside, core::MonoTime now) noexcept {
    edge_ = inside;
    update(now);
}

void DockVisibility::dock(bool inside, core::MonoTime now) noexcept {
    dock_ = inside;
    update(now);
}

void DockVisibility::update(core::MonoTime now) noexcept {
    if (!trigger()) return;
    if (edge_ || dock_) {
        deadline_.reset();
        visible_ = true;
    } else if (visible_) {
        // Keep one dispatch turn for a leave followed by an enter on the other surface.
        deadline_ = core::deadlineAfter(delay_, now);
    }
}

void DockVisibility::expire(core::MonoTime now) noexcept {
    if (deadline_ && now >= *deadline_) {
        deadline_.reset();
        visible_ = false;
    }
}

} // namespace jgt::desktop
