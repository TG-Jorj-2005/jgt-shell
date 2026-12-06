#pragma once

#include <optional>

#include <jgt/core/time.hpp>

namespace jgt::desktop {

class DockVisibility {
public:
    void configure(bool enabled, bool autoHide, core::MonoDuration delay) noexcept;
    void suppress(bool fullscreen) noexcept;
    void edge(bool inside, core::MonoTime now) noexcept;
    void dock(bool inside, core::MonoTime now) noexcept;
    void expire(core::MonoTime now) noexcept;
    bool visible() const noexcept { return visible_; }
    bool trigger() const noexcept { return enabled_ && autoHide_ && !fullscreen_; }
    std::optional<core::MonoTime> deadline() const noexcept { return deadline_; }

private:
    void update(core::MonoTime now) noexcept;
    bool enabled_ = false, autoHide_ = false, fullscreen_ = false;
    bool edge_ = false, dock_ = false, visible_ = false;
    core::MonoDuration delay_{};
    std::optional<core::MonoTime> deadline_;
};

} // namespace jgt::desktop
