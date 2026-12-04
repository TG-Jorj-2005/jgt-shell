#pragma once

// Native handles for the app and renderer only. Destroy the EGLSurface before this bridge.
#include <jgt/wayland/wayland.hpp>

struct wl_display;
struct wl_egl_window;

namespace jgt::wayland {

class EglWindowBridge {
public:
    static Result<std::unique_ptr<EglWindowBridge>> create(Surface& surface);
    ~EglWindowBridge();
    wl_display* display() const noexcept;
    wl_egl_window* window() const noexcept;
    Result<void> resize(std::uint64_t generation);

private:
    EglWindowBridge(std::shared_ptr<detail::Surface> surface, wl_egl_window* window);
    std::shared_ptr<detail::Surface> surface_;
    wl_egl_window* window_;
};

} // namespace jgt::wayland
