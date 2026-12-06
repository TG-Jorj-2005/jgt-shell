#include "clipboard.hpp"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>

#include <jgt/os/xdg.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::wayland::detail {
namespace {

template<class T, class D>
std::uint32_t bindProxy(std::unique_ptr<T, D>& proxy, wl_registry* registry,
                   const wl_interface& interface, std::uint32_t name, std::uint32_t offered,
                   std::uint32_t cap, std::uint32_t minimum = 1) {
    const auto version = bindVersion(offered, cap, static_cast<std::uint32_t>(interface.version));
    if (proxy || version < minimum) {
        return 0;
    }
    proxy.reset(static_cast<T*>(wl_registry_bind(registry, name, &interface, version)));
    if (!proxy) {
        throw std::bad_alloc();
    }
    return version;
}

constexpr wl_registry_listener registryListener{
    listen<Connection, &Connection::global>, listen<Connection, &Connection::removed>};
constexpr wl_callback_listener syncListener{listen<Connection, &Connection::sync>};
constexpr wl_output_listener outputListener{
    listen<OutputBinding, &OutputBinding::geometry>, listen<OutputBinding, &OutputBinding::mode>,
    listen<OutputBinding, &OutputBinding::done>, listen<OutputBinding, &OutputBinding::scale>,
    listen<OutputBinding, &OutputBinding::name>, listen<OutputBinding, &OutputBinding::description>};
constexpr wl_shm_listener shmListener{[](void*, wl_shm*, std::uint32_t) {}};
constexpr xdg_wm_base_listener xdgListener{listen<Connection, &Connection::ping>};
constexpr wp_presentation_listener presentationListener{listen<Connection, &Connection::clock>};
using DmabufFeedback = zwp_linux_dmabuf_feedback_v1;
constexpr zwp_linux_dmabuf_v1_listener dmabufListener{
    [](void*, zwp_linux_dmabuf_v1*, std::uint32_t) {},
    [](void*, zwp_linux_dmabuf_v1*, std::uint32_t, std::uint32_t, std::uint32_t) {}};
constexpr zwp_linux_dmabuf_feedback_v1_listener dmabufFeedbackListener{
    .done = [](void* data, DmabufFeedback*) { static_cast<DmabufMainDevice*>(data)->done(); },
    .format_table = [](void*, DmabufFeedback*, int fd, std::uint32_t) { const os::UniqueFd table(fd); },
    .main_device = [](void* data, DmabufFeedback*, wl_array* device) {
        static_cast<DmabufMainDevice*>(data)->receive(device ? device->data : nullptr, device ? device->size : 0);
    },
    .tranche_done = [](void*, DmabufFeedback*) {},
    .tranche_target_device = [](void*, DmabufFeedback*, wl_array*) {},
    .tranche_formats = [](void*, DmabufFeedback*, wl_array*) {},
    .tranche_flags = [](void*, DmabufFeedback*, std::uint32_t) {}};

} // namespace

Connection::Connection(os::EventLoop& eventLoop, diagnostics::Logger& log)
    : loop(eventLoop), logger(log), clipboard(std::make_unique<Clipboard>(*this)) {}

Connection::~Connection() {
    if (prepared) {
        wl_display_cancel_read(native.get());
    }
    watch.cancel();
    startupTimer.cancel();
    startupSync.reset();
    busyBuffers.clear();
    clipboard.reset();
    seats.clear();
    outputs.clear();
    dmabufFeedback.reset();
    dmabuf.reset();
    singlePixel.reset();
    cursorShape.reset();
    presentation.reset();
    fractional.reset();
    viewporter.reset();
    xdgShell.reset();
    layerShell.reset();
    shm.reset();
    compositor.reset();
    registry.reset();
    if (native && wl_display_get_error(native.get()) == 0) {
        wl_display_flush(native.get());
    }
}

void Connection::report(ErrorCode code, diagnostics::Level level, std::optional<int> error) noexcept {
    diagnostics::LogRecord record;
    record.level = level;
    record.module = diagnostics::ModuleId::Wayland;
    record.code = code;
    record.operation = diagnostics::Operation::Dispatch;
    record.fields.systemError = error;
    logger.write(record);
}

void Connection::rejected(Error error) noexcept {
    if (!failure) {
        failure = error;
        report(error.code, diagnostics::Level::Error, error.systemError);
    }
}

Result<void> Connection::result() const {
    if (failure) {
        return std::unexpected(*failure);
    }
    return {};
}

Result<void> Connection::connectionError() {
    const auto error = wl_display_get_error(native.get());
    const bool protocol = error == EPROTO;
    rejected({protocol ? ErrorCode::WAYLAND_004 : ErrorCode::WAYLAND_001,
              protocol ? "Wayland compositor reported a protocol error" : "Wayland connection lost",
              error != 0 ? error : errno});
    clipboard->disconnected();
    return result();
}

Result<void> Connection::start() {
    registry.reset(wl_display_get_registry(native.get()));
    if (!registry || wl_registry_add_listener(registry.get(), &registryListener, this) < 0) {
        return invalid("Could not register the Wayland registry listener");
    }
    startupSync.reset(wl_display_sync(native.get()));
    if (!startupSync || wl_callback_add_listener(startupSync.get(), &syncListener, this) < 0) {
        return invalid("Could not request the Wayland registry sync");
    }
    auto registration = loop.watch(wl_display_get_fd(native.get()), core::ReadyMask::Read,
                                   [](core::ReadyMask) {});
    if (!registration) {
        return fail(ErrorCode::WAYLAND_001, "Could not watch the Wayland socket",
                    registration.error().systemError);
    }
    watch = std::move(*registration);
    auto timer = loop.after(std::chrono::seconds(5), [this] {
        rejected({ErrorCode::WAYLAND_001, "Timed out waiting for the Wayland registry"});
    });
    if (!timer) {
        return fail(ErrorCode::WAYLAND_001, "Could not arm the Wayland startup deadline",
                    timer.error().systemError);
    }
    startupTimer = std::move(*timer);
    return {};
}

Result<void> Connection::run() {
    if (running) {
        return invalid("Wayland dispatch is already running");
    }
    running = true;
    const auto runResult = loop.run({watch, [this] { return prepare(); },
                                    [this](core::ReadyMask mask) { return resolve(mask); }});
    running = false;
    return runResult;
}

Result<void> Connection::prepare() {
    do {
        if (auto drained = dispatch(); !drained) {
            return drained;
        }
    } while (wl_display_prepare_read(native.get()) != 0);
    prepared = true;
    if (auto flushed = flush(); !flushed) {
        wl_display_cancel_read(native.get());
        prepared = false;
        return flushed;
    }
    return {};
}

Result<void> Connection::resolve(core::ReadyMask mask) {
    using core::ReadyMask;
    using core::hasReady;
    prepared = false;
    if (hasReady(mask, ReadyMask::Read)) {
        if (wl_display_read_events(native.get()) < 0) {
            return connectionError();
        }
    } else {
        wl_display_cancel_read(native.get());
    }
    if (hasReady(mask, ReadyMask::Error) || hasReady(mask, ReadyMask::Hangup) ||
        hasReady(mask, ReadyMask::PeerClosed)) {
        if (hasReady(mask, ReadyMask::Read)) {
            if (wl_display_dispatch_pending(native.get()) < 0) {
                return connectionError();
            }
        }
        errno = EPIPE;
        return connectionError();
    }
    if (hasReady(mask, ReadyMask::Write)) {
        if (auto flushed = flush(); !flushed) {
            return flushed;
        }
    }
    if (hasReady(mask, ReadyMask::Read)) {
        return dispatch();
    }
    return result();
}

Result<void> Connection::flush() {
    int written;
    do {
        written = wl_display_flush(native.get());
    } while (written < 0 && errno == EINTR);
    const bool blocked = written < 0 && errno == EAGAIN;
    if (written < 0 && !blocked) {
        return connectionError();
    }
    if (blocked != writable) {
        using core::ReadyMask;
        auto modified = loop.modify(watch, blocked ? ReadyMask::Read | ReadyMask::Write : ReadyMask::Read);
        if (!modified) {
            rejected({ErrorCode::WAYLAND_001, "Could not update the Wayland socket watch",
                      modified.error().systemError});
            return result();
        }
        writable = blocked;
    }
    return {};
}

Result<void> Connection::dispatch() {
    if (failure) {
        return result();
    }
    const auto previousShmBytes = shmBytes;
    if (wl_display_dispatch_pending(native.get()) < 0) {
        return connectionError();
    }
    if (failure || !ready) {
        return result();
    }
    if (shmBytes < previousShmBytes) {
        if (auto callback = shmReclaimed) {
            (*callback)();
        }
    }
    if (std::exchange(outputsChanged, false)) {
        std::vector<Output> snapshot;
        for (const auto& [name, binding] : outputs) {
            if (binding->current) {
                snapshot.push_back(*binding->current);
            }
        }
        if (!outputPublication.publish(std::move(snapshot))) {
            return invalid("Could not publish Wayland outputs");
        }
    }
    if (std::exchange(capabilitiesChanged, false) && !capabilityPublication.publish(caps)) {
        return invalid("Could not publish Wayland capabilities");
    }
    std::vector<std::weak_ptr<Surface>> changed;
    for (const auto& [nativeSurface, weak] : surfaces) {
        if (auto surface = weak.lock(); surface && surface->changed) {
            changed.push_back(weak);
        }
    }
    for (const auto& weak : changed) {
        if (auto surface = weak.lock(); surface && std::exchange(surface->changed, false) &&
            !surface->publication.publish(surface->state)) {
            return invalid("Could not publish Wayland surface state");
        }
    }
    if (!events.empty()) {
        auto batch = std::exchange(events, {});
        if (auto callback = input) {
            (*callback)(batch);
        }
    }
    return result();
}

void Connection::sync(std::uint32_t) {
    startupSync.reset();
    if (!globalsReceived) {
        globalsReceived = true;
        if (!compositor || !shm || !layerShell) {
            rejected({ErrorCode::WAYLAND_002, "Wayland requires wl_compositor v4, wl_shm and layer-shell"});
            return;
        }
        startupSync.reset(wl_display_sync(native.get()));
        if (!startupSync || wl_callback_add_listener(startupSync.get(), &syncListener, this) < 0) {
            rejected({ErrorCode::WAYLAND_004, "Could not request Wayland capability sync"});
        }
        return;
    }
    startupTimer.cancel();
    ready = true;
    if (!caps.xdgShell || !caps.viewporter || !caps.fractionalScale || !caps.presentation ||
        !caps.cursorShape || !caps.singlePixelBuffer || caps.seats == 0) {
        report(ErrorCode::WAYLAND_003, diagnostics::Level::Warn);
    }
}

void Connection::global(std::uint32_t name, const char* interface, std::uint32_t version) {
    const std::string_view type(interface);
    auto add = [&](auto& handle, const wl_interface& descriptor, auto member,
                   std::uint32_t cap, std::uint32_t minimum = 1) {
        if (auto bound = bindProxy(handle, registry.get(), descriptor, name, version, cap, minimum)) {
            caps.*member = bound;
            globals.emplace(name, member);
            capabilitiesChanged = true;
            return true;
        }
        return false;
    };
    if (type == wl_compositor_interface.name) {
        add(compositor, wl_compositor_interface, &Capabilities::compositor, 6, 4);
    } else if (type == wl_shm_interface.name) {
        if (add(shm, wl_shm_interface, &Capabilities::shm, 1)) {
            wl_shm_add_listener(shm.get(), &shmListener, this);
        }
    } else if (type == zwlr_layer_shell_v1_interface.name) {
        add(layerShell, zwlr_layer_shell_v1_interface, &Capabilities::layerShell, 5);
    } else if (type == xdg_wm_base_interface.name) {
        if (add(xdgShell, xdg_wm_base_interface, &Capabilities::xdgShell, 7)) {
            xdg_wm_base_add_listener(xdgShell.get(), &xdgListener, this);
        }
    } else if (type == wp_viewporter_interface.name) {
        add(viewporter, wp_viewporter_interface, &Capabilities::viewporter, 1);
    } else if (type == wp_fractional_scale_manager_v1_interface.name) {
        add(fractional, wp_fractional_scale_manager_v1_interface, &Capabilities::fractionalScale, 1);
    } else if (type == wp_cursor_shape_manager_v1_interface.name) {
        add(cursorShape, wp_cursor_shape_manager_v1_interface, &Capabilities::cursorShape, 2);
    } else if (type == wp_presentation_interface.name) {
        if (add(presentation, wp_presentation_interface, &Capabilities::presentation, 2)) {
            wp_presentation_add_listener(presentation.get(), &presentationListener, this);
        }
    } else if (type == wp_single_pixel_buffer_manager_v1_interface.name) {
        add(singlePixel, wp_single_pixel_buffer_manager_v1_interface, &Capabilities::singlePixelBuffer, 1);
    } else if (type == ext_data_control_manager_v1_interface.name && version >= 1) {
        clipboard->bind(name);
    } else if (type == zwp_linux_dmabuf_v1_interface.name) {
        constexpr auto feedbackVersion = ZWP_LINUX_DMABUF_V1_GET_DEFAULT_FEEDBACK_SINCE_VERSION;
        if (bindProxy(dmabuf, registry.get(), zwp_linux_dmabuf_v1_interface, name, version,
                      feedbackVersion, feedbackVersion)) {
            zwp_linux_dmabuf_v1_add_listener(dmabuf.get(), &dmabufListener, this);
            dmabufGlobal = name;
            dmabufFeedback.reset(zwp_linux_dmabuf_v1_get_default_feedback(dmabuf.get()));
            if (dmabufFeedback) {
                zwp_linux_dmabuf_feedback_v1_add_listener(dmabufFeedback.get(), &dmabufFeedbackListener, &mainDevice);
            }
        }
    } else if (type == wl_output_interface.name) {
        auto output = std::make_unique<OutputBinding>(OutputBinding{.connection = *this,
            .proxy = {}, .pending = {}, .current = {}});
        if (bindProxy(output->proxy, registry.get(), wl_output_interface, name, version, 4)) {
            output->pending.id = {name, nextId++};
            wl_output_add_listener(output->proxy.get(), &outputListener, output.get());
            outputs.emplace(name, std::move(output));
        }
    } else if (type == wl_seat_interface.name) {
        Handle<wl_seat> seat;
        if (bindProxy(seat, registry.get(), wl_seat_interface, name, version, 9)) {
            auto binding = std::make_unique<Seat>(*this, seat.get(), nextId++);
            seat.release();
            seats.emplace(name, std::move(binding));
            clipboard->seatChanged();
            caps.seats = seats.size();
            capabilitiesChanged = true;
        }
    }
}

void Connection::removed(std::uint32_t name) {
    if (clipboard->remove(name)) {
        return;
    }
    if (dmabufGlobal == name) {
        dmabufFeedback.reset();
        dmabuf.reset();
        dmabufGlobal.reset();
        mainDevice = {};
    } else if (const auto found = outputs.find(name); found != outputs.end()) {
        const auto id = found->second->pending.id;
        for (const auto& [nativeSurface, weak] : surfaces) {
            if (auto surface = weak.lock(); surface && surface->output == id) {
                surface->close();
            }
        }
        outputs.erase(found);
        outputsChanged = true;
    } else if (const auto foundSeat = seats.find(name); foundSeat != seats.end()) {
        foundSeat->second->dropPointer();
        foundSeat->second->dropKeyboard();
        seats.erase(foundSeat);
        clipboard->seatChanged();
        caps.seats = seats.size();
        capabilitiesChanged = true;
    } else if (const auto global = globals.find(name); global != globals.end()) {
        const auto member = global->second;
        caps.*member = 0;
        capabilitiesChanged = true;
        globals.erase(global);
        if (member == &Capabilities::compositor || member == &Capabilities::shm ||
            member == &Capabilities::layerShell) {
            rejected({ErrorCode::WAYLAND_002, "Required Wayland global was removed"});
        }
        // Keep existing manager proxies alive for dependent objects. Gate new uses by capability.
    }
}

void Connection::ping(std::uint32_t serial) { xdg_wm_base_pong(xdgShell.get(), serial); }

void Connection::clock(std::uint32_t id) {
    caps.presentationClock = id;
    capabilitiesChanged = true;
}

OutputBinding* Connection::findOutput(OutputId id) const {
    const auto found = outputs.find(id.name);
    if (found != outputs.end() && found->second->current && found->second->current->id == id) {
        return found->second.get();
    }
    return nullptr;
}

std::uint64_t Connection::findSurface(wl_surface* surface) const {
    const auto found = surfaces.find(surface);
    if (found != surfaces.end()) {
        if (const auto owner = found->second.lock(); owner && !owner->state.closed) {
            return owner->id;
        }
    }
    return 0;
}

void Connection::record(InputEvent event) {
    constexpr std::size_t maxBatch = 4096;
    if (events.size() == maxBatch) {
        rejected({ErrorCode::WAYLAND_004, "Wayland input batch exceeded its limit"});
        return;
    }
    events.push_back(std::move(event));
}

void Connection::outputDone(OutputBinding& binding) {
    binding.current = binding.pending;
    outputsChanged = true;
    for (const auto& [nativeSurface, weak] : surfaces) {
        if (auto surface = weak.lock(); surface && surface->output == binding.pending.id) {
            surface->updateScale();
        }
    }
}

void OutputBinding::geometry(int x, int y, int width, int height, int subpixel, const char* make,
                             const char* model, int transform) {
    pending.x = x;
    pending.y = y;
    pending.physicalMm = {width, height};
    pending.subpixel = subpixel;
    pending.make = make ? make : "";
    pending.model = model ? model : "";
    pending.transform = transform;
    if (wl_output_get_version(proxy.get()) < WL_OUTPUT_DONE_SINCE_VERSION) {
        done();
    }
}

void OutputBinding::mode(std::uint32_t flags, int width, int height, int refresh) {
    if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
        pending.modePixels = {width, height};
        pending.refreshMilliHz = refresh;
        if (wl_output_get_version(proxy.get()) < WL_OUTPUT_DONE_SINCE_VERSION) {
            done();
        }
    }
}

void OutputBinding::done() { connection.outputDone(*this); }
void OutputBinding::scale(int factor) { pending.scale = std::max(factor, 1); }
void OutputBinding::name(const char* value) { pending.name = value ? value : ""; }
void OutputBinding::description(const char* value) { pending.description = value ? value : ""; }

} // namespace jgt::wayland::detail

namespace jgt::wayland {

Display::Display(std::shared_ptr<detail::Connection> impl) : impl_(std::move(impl)) {}
Display::~Display() = default;

std::optional<dev_t> Display::mainDevice() const noexcept { return impl_->mainDevice.current(); }

Result<std::unique_ptr<Display>> Display::connect(os::EventLoop& loop, diagnostics::Logger& logger,
                                                 const os::XdgPaths& paths) try {
    auto impl = std::make_shared<detail::Connection>(loop, logger);
    std::string socket;
    if (std::getenv("WAYLAND_SOCKET") == nullptr) {
        const char* name = std::getenv("WAYLAND_DISPLAY");
        std::filesystem::path location(name && *name ? name : "wayland-0");
        if (!location.is_absolute()) {
            const auto& runtime = paths.path(os::XdgDir::Runtime);
            if (runtime.empty() || location.has_parent_path() || location == "." || location == "..") {
                return fail(ErrorCode::WAYLAND_001, "Wayland display requires an absolute XDG runtime directory");
            }
            location = runtime.parent_path() / location;
        }
        socket = location.string();
    }
    // libwayland's default client log can contain text supplied by the compositor.
    static const bool safeLog = [] {
        wl_log_set_handler_client([](const char*, va_list) {});
        return true;
    }();
    (void)safeLog;
    impl->native.reset(wl_display_connect(socket.empty() ? nullptr : socket.c_str()));
    if (!impl->native) {
        const auto error = errno;
        impl->report(ErrorCode::WAYLAND_001, diagnostics::Level::Error, error);
        return fail(ErrorCode::WAYLAND_001, "Could not connect to Wayland", error);
    }
    if (auto started = impl->start(); !started) {
        impl->rejected(started.error());
        return std::unexpected(started.error());
    }
    return std::unique_ptr<Display>(new Display(std::move(impl)));
} catch (...) {
    return detail::invalid("Could not initialize the Wayland client");
}

Result<void> Display::run() {
    auto impl = impl_;
    auto result = impl->run();
    if (!result && !impl->failure) {
        impl->rejected(result.error());
    }
    return result;
}

std::vector<SeatFocus> Display::seatFocus(std::size_t limit) const {
    std::vector<SeatFocus> focus;
    for (const auto& [id, seat] : impl_->seats) {
        if (focus.size() == limit) break;
        focus.push_back({id, seat->pointerFocus, seat->keyFocus});
    }
    return focus;
}

const core::Observable<Capabilities>& Display::capabilities() const noexcept {
    return impl_->capabilityPublication.observable();
}

const core::Observable<std::vector<Output>>& Display::outputs() const noexcept {
    return impl_->outputPublication.observable();
}

platform::ClipboardPort& Display::clipboard() noexcept {
    return *impl_->clipboard;
}

void Display::onShmReclaimed(std::move_only_function<void()> callback) {
    impl_->shmReclaimed = callback ? std::make_shared<core::Task>(std::move(callback)) : nullptr;
}

void Display::onInput(std::move_only_function<void(std::span<const InputEvent>)> callback) {
    impl_->input = callback ? std::make_shared<detail::Connection::InputCallback>(std::move(callback)) : nullptr;
}

Result<void> Display::setCursor(std::uint64_t seat, Cursor cursor) {
    for (const auto& [name, binding] : impl_->seats) {
        if (binding->id == seat) {
            return binding->setCursor(cursor);
        }
    }
    return detail::invalid("Wayland seat is unavailable");
}

} // namespace jgt::wayland
