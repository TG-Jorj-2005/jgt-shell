#pragma once

#include <map>
#include <unordered_map>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-client-protocol.h"
#include "fractional-scale-client-protocol.h"
#include "linux-dmabuf-client-protocol.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#include "presentation-time-client-protocol.h"
#pragma GCC diagnostic pop
#include "single-pixel-buffer-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <jgt/diagnostics/logger.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/memory_ledger.hpp>

#include "checks.hpp"

namespace jgt::wayland::detail {

inline void releaseOutput(wl_output* proxy) {
    if (wl_output_get_version(proxy) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
        wl_output_release(proxy);
    } else {
        wl_output_destroy(proxy);
    }
}

inline void releaseLayerShell(zwlr_layer_shell_v1* proxy) {
    if (zwlr_layer_shell_v1_get_version(proxy) >= ZWLR_LAYER_SHELL_V1_DESTROY_SINCE_VERSION) {
        zwlr_layer_shell_v1_destroy(proxy);
    } else {
        wl_proxy_destroy(reinterpret_cast<wl_proxy*>(proxy));
    }
}

template<class T> struct Delete;
#define JGT_PROXY_DELETER(Type, Destroy) \
    template<> struct Delete<Type> { \
        void operator()(Type* proxy) const noexcept { Destroy(proxy); } \
    }
JGT_PROXY_DELETER(wl_output, releaseOutput);
JGT_PROXY_DELETER(wl_surface, wl_surface_destroy);
JGT_PROXY_DELETER(wl_region, wl_region_destroy);
JGT_PROXY_DELETER(zwlr_layer_surface_v1, zwlr_layer_surface_v1_destroy);
JGT_PROXY_DELETER(xdg_surface, xdg_surface_destroy);
JGT_PROXY_DELETER(xdg_popup, xdg_popup_destroy);
JGT_PROXY_DELETER(wp_viewport, wp_viewport_destroy);
JGT_PROXY_DELETER(wp_fractional_scale_v1, wp_fractional_scale_v1_destroy);
JGT_PROXY_DELETER(wl_callback, wl_callback_destroy);
JGT_PROXY_DELETER(struct wp_presentation_feedback, wp_presentation_feedback_destroy);
JGT_PROXY_DELETER(wl_buffer, wl_buffer_destroy);
JGT_PROXY_DELETER(wl_display, wl_display_disconnect);
JGT_PROXY_DELETER(wl_registry, wl_registry_destroy);
JGT_PROXY_DELETER(wl_compositor, wl_compositor_destroy);
JGT_PROXY_DELETER(wl_shm, wl_shm_destroy);
JGT_PROXY_DELETER(zwlr_layer_shell_v1, releaseLayerShell);
JGT_PROXY_DELETER(xdg_wm_base, xdg_wm_base_destroy);
JGT_PROXY_DELETER(wp_viewporter, wp_viewporter_destroy);
JGT_PROXY_DELETER(wp_fractional_scale_manager_v1, wp_fractional_scale_manager_v1_destroy);
JGT_PROXY_DELETER(wp_presentation, wp_presentation_destroy);
JGT_PROXY_DELETER(wp_cursor_shape_manager_v1, wp_cursor_shape_manager_v1_destroy);
JGT_PROXY_DELETER(wp_single_pixel_buffer_manager_v1, wp_single_pixel_buffer_manager_v1_destroy);
JGT_PROXY_DELETER(zwp_linux_dmabuf_v1, zwp_linux_dmabuf_v1_destroy);
JGT_PROXY_DELETER(zwp_linux_dmabuf_feedback_v1, zwp_linux_dmabuf_feedback_v1_destroy);
JGT_PROXY_DELETER(wp_cursor_shape_device_v1, wp_cursor_shape_device_v1_destroy);
JGT_PROXY_DELETER(xkb_context, xkb_context_unref);
JGT_PROXY_DELETER(xkb_state, xkb_state_unref);
JGT_PROXY_DELETER(wl_seat, wl_seat_destroy);
JGT_PROXY_DELETER(wl_shm_pool, wl_shm_pool_destroy);
JGT_PROXY_DELETER(xdg_positioner, xdg_positioner_destroy);
JGT_PROXY_DELETER(xkb_keymap, xkb_keymap_unref);
#undef JGT_PROXY_DELETER

template<class T>
using Handle = std::unique_ptr<T, Delete<T>>;

struct Connection;
struct Seat;
class Clipboard;

struct OutputBinding {
    Connection& connection;
    Handle<wl_output> proxy;
    Output pending;
    std::optional<Output> current;

    void geometry(int x, int y, int width, int height, int subpixel, const char* make,
                  const char* model, int transform);
    void mode(std::uint32_t flags, int width, int height, int refresh);
    void done();
    void scale(int factor);
    void name(const char* value);
    void description(const char* value);
};

struct Surface : std::enable_shared_from_this<Surface> {
    Surface(std::shared_ptr<Connection> owner, std::uint64_t id);
    ~Surface();
    Connection& connection;
    std::shared_ptr<Connection> owner;
    std::shared_ptr<Surface> parent;
    std::weak_ptr<Surface> child;
    std::uint64_t id;
    OutputId output;
    Size requested;
    Size pendingLogical;
    SurfaceState state;
    core::Publisher<SurfaceState> publication;
    std::int32_t preferredScale = 0;
    std::uint32_t fractionalScale = 0;
    bool changed = true;
    bool dirty = true;
    bool egl = false;
    bool useViewport = false;
    bool submitted = false;
    Handle<wl_surface> native;
    Handle<zwlr_layer_surface_v1> layer;
    Handle<xdg_surface> xdg;
    Handle<xdg_popup> popup;
    Handle<wp_viewport> viewport;
    Handle<wp_fractional_scale_v1> fractional;
    Handle<wl_callback> frame;
    std::map<struct wp_presentation_feedback*,
             Handle<struct wp_presentation_feedback>> feedback;

    bool initialize();
    void close();
    void updateScale();
    void entered(wl_output*);
    void left(wl_output*);
    void preferredInteger(std::int32_t scale);
    void preferredFractional(std::uint32_t scale);
    void transform(std::uint32_t);
    void layerConfigure(std::uint32_t serial, std::uint32_t width, std::uint32_t height);
    void popupConfigure(int x, int y, int width, int height);
    void configure(std::uint32_t serial);
    void frameDone(std::uint32_t time);
    void feedbackPresented(struct wp_presentation_feedback*, std::uint32_t secHi,
                           std::uint32_t secLo, std::uint32_t nsec, std::uint32_t refresh,
                           std::uint32_t seqHi, std::uint32_t seqLo, std::uint32_t flags);
    void feedbackDiscarded(struct wp_presentation_feedback*);
    // Request presentation feedback for the next commit (bounded to 8 pending).
    Result<void> requestFeedback();
    Result<void> arm(std::uint64_t generation, bool solid);
    bool canSubmit() const noexcept;
};

struct Buffer {
    explicit Buffer(Connection& owner) : connection(owner) {}
    ~Buffer();
    Connection& connection;
    os::MemoryLedger::Reservation reservation;
    void released();
    Handle<wl_buffer> proxy;
    Size size;
    std::size_t bytes = 0;
    std::byte* address = nullptr;
    bool busy = false;
    std::move_only_function<void() noexcept> onRelease;
};

struct Connection {
    Connection(os::EventLoop& loop, diagnostics::Logger& logger);
    ~Connection();

    os::EventLoop& loop;
    diagnostics::Logger& logger;
    Handle<wl_display> native;
    Handle<wl_registry> registry;
    Handle<wl_compositor> compositor;
    Handle<wl_shm> shm;
    Handle<zwlr_layer_shell_v1> layerShell;
    Handle<xdg_wm_base> xdgShell;
    Handle<wp_viewporter> viewporter;
    Handle<wp_fractional_scale_manager_v1> fractional;
    Handle<wp_presentation> presentation;
    Handle<wp_cursor_shape_manager_v1> cursorShape;
    Handle<wp_single_pixel_buffer_manager_v1> singlePixel;
    Handle<zwp_linux_dmabuf_v1> dmabuf;
    Handle<zwp_linux_dmabuf_feedback_v1> dmabufFeedback;
    std::optional<std::uint32_t> dmabufGlobal;
    DmabufMainDevice mainDevice;
    std::map<std::uint32_t, std::uint32_t Capabilities::*> globals;
    std::map<std::uint32_t, std::unique_ptr<OutputBinding>> outputs;
    std::map<std::uint32_t, std::unique_ptr<Seat>> seats;
    std::unique_ptr<Clipboard> clipboard;
    std::unordered_map<wl_surface*, std::weak_ptr<Surface>> surfaces;
    std::unordered_map<wl_buffer*, std::shared_ptr<Buffer>> busyBuffers;
    std::size_t shmBytes = 0;
    core::Publisher<Capabilities> capabilityPublication;
    core::Publisher<std::vector<Output>> outputPublication;
    Capabilities caps;
    std::uint64_t nextId = 1;
    bool ready = false;
    bool outputsChanged = true;
    bool capabilitiesChanged = true;
    bool prepared = false;
    bool running = false;
    bool writable = false;
    bool globalsReceived = false;
    std::optional<Error> failure;
    Handle<wl_callback> startupSync;
    core::TimerHandle startupTimer;
    core::WatchHandle watch;
    std::shared_ptr<core::Task> shmReclaimed;
    using InputCallback = std::move_only_function<void(std::span<const InputEvent>)>;
    std::shared_ptr<InputCallback> input;
    std::vector<InputEvent> events;

    void report(ErrorCode code, diagnostics::Level level, std::optional<int> error = {}) noexcept;
    void rejected(Error error) noexcept;
    Result<void> result() const;
    Result<void> connectionError();
    Result<void> start();
    Result<void> run();
    Result<void> prepare();
    Result<void> resolve(core::ReadyMask mask);
    Result<void> flush();
    Result<void> dispatch();
    void sync(std::uint32_t);
    void global(std::uint32_t name, const char* interface, std::uint32_t version);
    void removed(std::uint32_t name);
    void clock(std::uint32_t id);
    void ping(std::uint32_t serial);
    void outputDone(OutputBinding& binding);
    OutputBinding* findOutput(OutputId id) const;
    std::uint64_t findSurface(wl_surface* surface) const;
    void record(InputEvent event);
};

struct Seat {
    Seat(Connection& connection, wl_seat* native, std::uint64_t id);
    ~Seat();
    Connection& connection;
    std::uint64_t id;
    wl_seat* native;
    wl_pointer* pointer = nullptr;
    wl_keyboard* keyboard = nullptr;
    Handle<wp_cursor_shape_device_v1> cursor;
    Handle<xkb_context> context;
    Handle<xkb_state> keyState;
    core::TimerHandle repeatTimer;
    std::uint64_t pointerFocus = 0;
    std::uint64_t keyFocus = 0;
    std::optional<std::uint32_t> enterSerial;
    std::optional<std::uint32_t> pressSerial;
    std::uint64_t pressSurface = 0;
    std::optional<std::uint32_t> repeatingKey;
    std::uint32_t repeatTime = 0;
    std::uint32_t repeatSerial = 0;
    int rate = 0;
    int delay = 0;
    double x = 0;
    double y = 0;
    std::vector<InputEvent> pointerEvents;

    void capabilities(std::uint32_t flags);
    void name(const char*) {}
    void dropPointer();
    void dropKeyboard();
    void pointerEnter(std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y);
    void pointerLeave(std::uint32_t serial, wl_surface*);
    void motion(std::uint32_t time, wl_fixed_t x, wl_fixed_t y);
    void button(std::uint32_t serial, std::uint32_t time, std::uint32_t code, std::uint32_t state);
    void axis(std::uint32_t time, std::uint32_t axis, wl_fixed_t value);
    void axisSource(std::uint32_t source);
    void axisStop(std::uint32_t time, std::uint32_t axis);
    void axisDiscrete(std::uint32_t axis, std::int32_t value);
    void axisValue(std::uint32_t axis, std::int32_t value);
    void axisDirection(std::uint32_t axis, std::uint32_t direction);
    void pointerFrame();
    void addPointer(InputEvent event);
    void keymap(std::uint32_t format, int fd, std::uint32_t size);
    void keyboardEnter(std::uint32_t serial, wl_surface* surface, wl_array*);
    void keyboardLeave(std::uint32_t serial, wl_surface*);
    void key(std::uint32_t serial, std::uint32_t time, std::uint32_t key, std::uint32_t state);
    void modifiers(std::uint32_t serial, std::uint32_t depressed, std::uint32_t latched,
                   std::uint32_t locked, std::uint32_t group);
    void repeatInfo(int rate, int delay);
    void scheduleRepeat(core::MonoDuration duration);
    void stopRepeat();
    void emitKey(std::uint32_t serial, std::uint32_t time, std::uint32_t key,
                 bool pressed, bool repeat);
    Result<void> setCursor(Cursor shape);
    void invalidate(std::uint64_t surface);
};

inline Connection& connectionOf(Connection& connection) { return connection; }
template<class T> Connection& connectionOf(T& target) { return target.connection; }

// Keep allocation failures and application exceptions inside the C++ boundary.
template<class T, auto method>
constexpr auto listen = [](void* data, auto*, auto... args) noexcept {
    auto& target = *static_cast<T*>(data);
    try {
        (target.*method)(args...);
    } catch (...) {
        connectionOf(target).rejected({ErrorCode::WAYLAND_004, "Wayland event handling failed"});
    }
};

inline auto invalid(std::string_view message) {
    return fail(ErrorCode::WAYLAND_004, message);
}

} // namespace jgt::wayland::detail
