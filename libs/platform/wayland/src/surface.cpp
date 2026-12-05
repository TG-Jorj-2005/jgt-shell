#include "internal.hpp"

#include <cerrno>
#include <ctime>
#include <fcntl.h>
#include <limits>
#include <sys/mman.h>
#include <wayland-egl.h>

#include <jgt/os/unique_fd.hpp>
#include <jgt/wayland/egl_window_bridge.hpp>

namespace jgt::wayland::detail {
namespace {

constexpr wl_surface_listener surfaceListener{
    listen<Surface, &Surface::entered>, listen<Surface, &Surface::left>,
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
    listen<Surface, &Surface::preferredInteger>, listen<Surface, &Surface::transform>,
#endif
};
constexpr zwlr_layer_surface_v1_listener layerListener{
    listen<Surface, &Surface::layerConfigure>, listen<Surface, &Surface::close>};
constexpr wp_fractional_scale_v1_listener fractionalListener{
    listen<Surface, &Surface::preferredFractional>};
constexpr xdg_surface_listener xdgListener{listen<Surface, &Surface::configure>};
constexpr xdg_popup_listener popupListener{
    listen<Surface, &Surface::popupConfigure>, listen<Surface, &Surface::close>,
    [](void*, xdg_popup*, std::uint32_t) {}};
constexpr wl_callback_listener frameListener{listen<Surface, &Surface::frameDone>};

constexpr wp_presentation_feedback_listener feedbackListener{
    [](void*, struct wp_presentation_feedback*, wl_output*) {},
    [](void* data, struct wp_presentation_feedback* feedback, auto... args) noexcept {
        static_cast<Surface*>(data)->feedbackPresented(feedback, args...);
    },
    [](void* data, struct wp_presentation_feedback* feedback) noexcept {
        static_cast<Surface*>(data)->feedbackDiscarded(feedback);
    }};
constexpr wl_buffer_listener bufferListener{listen<Buffer, &Buffer::released>};

constexpr auto bits(Edge edge) { return static_cast<std::uint32_t>(edge); }
constexpr bool validLayer(const LayerSurfaceSpec& spec) {
    constexpr auto horizontal = Edge::Left | Edge::Right;
    constexpr auto vertical = Edge::Top | Edge::Bottom;
    const auto edge = spec.exclusiveEdge ? bits(*spec.exclusiveEdge) : 0;
    return (spec.anchors & ~(horizontal | vertical)) == 0 &&
           spec.requestedSize.width >= 0 && spec.requestedSize.height >= 0 &&
           (spec.requestedSize.width != 0 || (spec.anchors & horizontal) == horizontal) &&
           (spec.requestedSize.height != 0 || (spec.anchors & vertical) == vertical) &&
           (!spec.exclusiveEdge || ((edge == 1 || edge == 2 || edge == 4 || edge == 8) &&
                                    (spec.anchors & edge) == edge)) &&
           spec.layer <= Layer::Overlay && spec.keyboard <= KeyboardMode::OnDemand &&
           spec.exclusiveZone >= -1 && !spec.roleNamespace.empty() &&
           spec.roleNamespace.size() <= 255 && spec.roleNamespace.find('\0') == std::string::npos;
}

std::uint64_t combine(std::uint32_t hi, std::uint32_t lo) {
    return (static_cast<std::uint64_t>(hi) << 32) | lo;
}

} // namespace

Surface::Surface(std::shared_ptr<Connection> display, std::uint64_t surfaceId)
    : connection(*display), owner(std::move(display)), id(surfaceId) {}

Surface::~Surface() {
    if (native) {
        for (const auto& [name, seat] : connection.seats) {
            seat->invalidate(id);
        }
        connection.surfaces.erase(native.get());
    }
}

bool Surface::initialize() {
    native.reset(wl_compositor_create_surface(connection.compositor.get()));
    if (!native || wl_surface_add_listener(native.get(), &surfaceListener, this) < 0) {
        return false;
    }
    connection.surfaces.emplace(native.get(), weak_from_this());
    if (connection.caps.viewporter) {
        viewport.reset(wp_viewporter_get_viewport(connection.viewporter.get(), native.get()));
        if (!viewport) {
            return false;
        }
    }
    if (viewport && connection.caps.fractionalScale) {
        fractional.reset(wp_fractional_scale_manager_v1_get_fractional_scale(
            connection.fractional.get(), native.get()));
        if (!fractional ||
            wp_fractional_scale_v1_add_listener(fractional.get(), &fractionalListener, this) < 0) {
            return false;
        }
    }
    return true;
}

void Surface::close() {
    if (state.closed) {
        return;
    }
    if (auto popupChild = child.lock()) {
        popupChild->close();
    }
    state.closed = true;
    state.configured = false;
    state.configureSerial.reset();
    ++state.generation;
    frame.reset();
    feedback.clear();
    for (const auto& [name, seat] : connection.seats) {
        seat->invalidate(id);
    }
    changed = true;
}

void Surface::updateScale() {
    if (state.closed) {
        return;
    }
    const auto* binding = connection.findOutput(output);
    const auto integer = preferredScale > 0 ? preferredScale : binding ? binding->current->scale : 1;
    const bool useFractional = fractional && fractionalScale != 0;
    const auto scale = useFractional ? fractionalScale :
        static_cast<std::uint32_t>(std::min(integer, std::numeric_limits<std::int32_t>::max() / 120)) * 120;
    const auto pixels = scaledSize(state.logical, scale).value_or(Size{});
    if (state.scale120 != scale || state.fractional != useFractional || state.pixels != pixels) {
        state.scale120 = scale;
        state.fractional = useFractional;
        state.bufferScale = useFractional ? 1 : integer;
        state.pixels = pixels;
        ++state.generation;
        changed = true;
        dirty = true;
    }
}

void Surface::entered(wl_output*) { updateScale(); }
void Surface::left(wl_output*) { updateScale(); }
void Surface::preferredInteger(std::int32_t scale) {
    preferredScale = std::max(scale, 1);
    updateScale();
}
void Surface::preferredFractional(std::uint32_t scale) {
    if (scale == 0) {
        connection.rejected({ErrorCode::WAYLAND_004, "Invalid fractional scale preference"});
        return;
    }
    fractionalScale = scale;
    updateScale();
}
void Surface::transform(std::uint32_t) {
    // Render upright buffers. Invalidate jobs and damage history on a hint change.
    ++state.generation;
    dirty = true;
    changed = true;
}

void Surface::layerConfigure(std::uint32_t serial, std::uint32_t width, std::uint32_t height) {
    if (width > std::numeric_limits<std::int32_t>::max() ||
        height > std::numeric_limits<std::int32_t>::max()) {
        connection.rejected({ErrorCode::WAYLAND_004, "Layer configure size is out of range"});
        return;
    }
    // A zero dimension lets the client choose. Prefer the request, then the
    // prior configure, then the selected output's logical mode.
    Size fallback{1, 1};
    if (const auto* binding = connection.findOutput(output)) {
        const auto& info = *binding->current;
        auto mode = info.modePixels;
        if ((info.transform & 1) != 0) {
            std::swap(mode.width, mode.height);
        }
        fallback = {std::max(1, mode.width / info.scale), std::max(1, mode.height / info.scale)};
    }
    const auto choose = [](std::uint32_t offered, int fallbackRequest, int prior, int mode) {
        if (offered != 0) {
            return static_cast<int>(offered);
        }
        return fallbackRequest > 0 ? fallbackRequest : prior > 0 ? prior : mode;
    };
    pendingLogical = {choose(width, requested.width, state.logical.width, fallback.width),
                      choose(height, requested.height, state.logical.height, fallback.height)};
    configure(serial);
}

void Surface::popupConfigure(int x, int y, int width, int height) {
    if (width <= 0 || height <= 0) {
        connection.rejected({ErrorCode::WAYLAND_004, "Invalid popup configure size"});
        return;
    }
    state.x = x;
    state.y = y;
    pendingLogical = {width, height};
}

void Surface::configure(std::uint32_t serial) {
    if (state.closed) {
        return;
    }
    state.configureSerial = serial;
    state.configured = false;
    state.logical = pendingLogical;
    ++state.generation;
    dirty = true;
    changed = true;
    updateScale();
}

void Surface::frameDone(std::uint32_t time) {
    frame.reset();
    ++state.frames;
    state.lastFrameTimeMs = time;
    if (state.frames == 1) {
        timespec stamp{};
        if (clock_gettime(CLOCK_MONOTONIC, &stamp) == 0) {
            state.firstFrameMonotonicNs = static_cast<std::uint64_t>(stamp.tv_sec) * 1'000'000'000 +
                static_cast<std::uint64_t>(stamp.tv_nsec);
        }
    }
    changed = true;
}

void Surface::feedbackPresented(struct wp_presentation_feedback* object, std::uint32_t secHi,
                                std::uint32_t secLo, std::uint32_t nsec, std::uint32_t refresh,
                                std::uint32_t seqHi, std::uint32_t seqLo, std::uint32_t flags) {
    feedback.erase(object);
    if (nsec >= 1'000'000'000 || !connection.caps.presentationClock) {
        connection.rejected({ErrorCode::WAYLAND_004, "Invalid Wayland presentation timestamp"});
        return;
    }
    state.lastPresentation = PresentationSample{*connection.caps.presentationClock, combine(secHi, secLo),
        nsec, refresh, combine(seqHi, seqLo), flags};
    if (!state.firstPresentation) {
        state.firstPresentation = state.lastPresentation;
    }
    ++state.presented;
    changed = true;
}

void Surface::feedbackDiscarded(struct wp_presentation_feedback* object) {
    feedback.erase(object);
    ++state.discarded;
    changed = true;
}

bool Surface::canSubmit() const noexcept {
    return !connection.failure && !state.closed && state.configured && dirty && !frame &&
           state.pixels.width > 0 && state.pixels.height > 0;
}

Result<void> Surface::requestFeedback() {
    if (connection.caps.presentation && connection.caps.presentationClock && feedback.size() < 8) {
        Handle<struct wp_presentation_feedback> sample(
            wp_presentation_feedback(connection.presentation.get(), native.get()));
        if (!sample || wp_presentation_feedback_add_listener(sample.get(), &feedbackListener, this) < 0) {
            return invalid("Could not request Wayland presentation feedback");
        }
        auto* key = sample.get();
        feedback.emplace(key, std::move(sample));
    }
    return {};
}

Result<void> Surface::arm(std::uint64_t generation, bool solid) try {
    if (generation != state.generation || !canSubmit()) {
        return invalid("Wayland surface is stale or not ready to submit");
    }
    if (auto feedbackRequest = requestFeedback(); !feedbackRequest) {
        return feedbackRequest;
    }
    frame.reset(wl_surface_frame(native.get()));
    if (!frame || wl_callback_add_listener(frame.get(), &frameListener, this) < 0) {
        frame.reset();
        return invalid("Could not request a Wayland frame callback");
    }
    const bool needsViewport = state.fractional || solid;
    wl_surface_set_buffer_scale(native.get(), needsViewport ? 1 : state.bufferScale);
    if (viewport && needsViewport) {
        wp_viewport_set_destination(viewport.get(), state.logical.width, state.logical.height);
    } else if (viewport && useViewport) {
        wp_viewport_set_destination(viewport.get(), -1, -1);
    }
    useViewport = needsViewport;
    dirty = false;
    submitted = true;
    return {};
} catch (...) {
    return invalid("Could not track Wayland presentation feedback");
}

Buffer::~Buffer() {
    proxy.reset();
    if (address) {
        ::munmap(address, bytes);
        connection.shmBytes -= bytes;
    }
}

void Buffer::released() {
    busy = false;
    auto storage = connection.busyBuffers.extract(proxy.get());
    if (storage && onRelease) {
        onRelease();
    }
}

} // namespace jgt::wayland::detail

namespace jgt::wayland {

ShmBuffer::ShmBuffer(std::shared_ptr<detail::Connection> owner, std::shared_ptr<detail::Buffer> impl)
    : owner_(std::move(owner)), impl_(std::move(impl)) {}
ShmBuffer::~ShmBuffer() = default;
Size ShmBuffer::size() const noexcept { return impl_->size; }
bool ShmBuffer::busy() const noexcept { return impl_->busy; }
void ShmBuffer::onRelease(std::move_only_function<void() noexcept> callback) {
    impl_->onRelease = std::move(callback);
}

std::span<std::byte> ShmBuffer::writablePixels() noexcept {
    if (impl_->busy) {
        return {};
    }
    return {impl_->address, impl_->bytes};
}

Surface::Surface(std::shared_ptr<detail::Surface> impl) : impl_(std::move(impl)) {}
Surface::~Surface() = default;
std::uint64_t Surface::id() const noexcept { return impl_->id; }
const SurfaceState& Surface::current() const noexcept { return impl_->state; }
const core::Observable<SurfaceState>& Surface::state() const noexcept { return impl_->publication.observable(); }
void Surface::requestRedraw() noexcept { impl_->dirty = true; }
bool Surface::canSubmit() const noexcept { return impl_->canSubmit(); }

Result<void> Surface::acceptConfigure(std::uint32_t serial) {
    auto& surface = *impl_;
    if (surface.connection.failure || surface.state.closed || surface.state.configureSerial != serial ||
        surface.state.pixels.width <= 0 || surface.state.pixels.height <= 0) {
        return detail::invalid("Wayland configure is stale or has an invalid size");
    }
    if (surface.layer) {
        zwlr_layer_surface_v1_ack_configure(surface.layer.get(), serial);
    } else {
        xdg_surface_ack_configure(surface.xdg.get(), serial);
    }
    surface.state.configureSerial.reset();
    surface.state.configured = true;
    surface.changed = true;
    return {};
}

Result<void> Surface::commitRetainedShm(std::uint64_t generation) {
    auto& surface = *impl_;
    const auto& state = surface.state;
    if (surface.connection.failure || surface.egl || !surface.submitted ||
        state.closed || state.generation != generation) {
        return detail::invalid("Wayland surface is stale or has no committed shm buffer");
    }
    if (state.configureSerial) {
        if (auto accepted = acceptConfigure(*state.configureSerial); !accepted) {
            return accepted;
        }
    }
    surface.dirty = false;
    // This commit supersedes the previous one, whose feedback the compositor then discards.
    // Request feedback for it too, so a static buffer still reports its first presentation.
    if (auto feedbackRequest = surface.requestFeedback(); !feedbackRequest) {
        return feedbackRequest;
    }
    wl_surface_commit(surface.native.get());
    return {};
}

Result<void> Surface::armPresentation(std::uint64_t generation) {
    if (!impl_->egl) {
        return detail::invalid("EGL window is unavailable for this surface");
    }
    return impl_->arm(generation, false);
}

void Surface::cancelPresentation() noexcept {
    if (impl_->frame) {
        impl_->frame.reset();
        impl_->feedback.clear();
    }
    requestRedraw();
}

Result<void> Surface::commitShm(ShmBuffer& buffer, std::uint64_t generation) try {
    auto& surface = *impl_;
    auto& storage = *buffer.impl_;
    const bool solid = storage.size == Size{1, 1} && surface.viewport;
    if (surface.egl || &storage.connection != &surface.connection || storage.busy ||
        (!solid && storage.size != surface.state.pixels)) {
        return detail::invalid("Wayland shm buffer does not match the surface");
    }
    auto& busy = surface.connection.busyBuffers;
    if (busy.size() >= 64) {
        return detail::invalid("Too many outstanding Wayland shm buffers");
    }
    auto* proxy = storage.proxy.get();
    busy.emplace(proxy, buffer.impl_);
    if (auto armed = surface.arm(generation, solid); !armed) {
        busy.erase(proxy);
        return armed;
    }
    storage.busy = true;
    wl_surface_attach(surface.native.get(), proxy, 0, 0);
    wl_surface_damage_buffer(surface.native.get(), 0, 0, storage.size.width, storage.size.height);
    wl_surface_commit(surface.native.get());
    return {};
} catch (...) {
    return detail::invalid("Could not retain the Wayland shm buffer");
}

std::size_t Display::shmBytes() const noexcept { return impl_->shmBytes; }

Result<std::unique_ptr<ShmBuffer>> Display::createShm(Size size, const os::MemoryLedger* ledger) try {
    if (!impl_->ready || impl_->failure) {
        return detail::invalid("Wayland shm is unavailable");
    }
    constexpr std::int64_t maxBytes = 256 * 1024 * 1024;
    if (size.width <= 0 || size.height <= 0 || size.width > maxBytes / 4 / size.height) {
        return detail::invalid("Wayland shm buffer size is out of range");
    }
    const auto stride = size.width * 4;
    const auto bytes = stride * size.height;
    auto buffer = std::make_shared<detail::Buffer>(*impl_);
    if (ledger) {
        auto reserved = ledger->reserve(static_cast<std::size_t>(bytes));
        if (!reserved) {
            return std::unexpected(reserved.error());
        }
        buffer->reservation = std::move(*reserved);
    }
    os::UniqueFd fd(::memfd_create("jgt-wayland-shm", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (!fd || ::ftruncate(fd.get(), bytes) < 0 ||
        ::fcntl(fd.get(), F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0) {
        return fail(ErrorCode::WAYLAND_004, "Could not allocate Wayland shm backing storage", errno);
    }
    void* mapping = ::mmap(nullptr, static_cast<std::size_t>(bytes), PROT_READ | PROT_WRITE,
                           MAP_SHARED, fd.get(), 0);
    if (mapping == MAP_FAILED) {
        return fail(ErrorCode::WAYLAND_004, "Could not map Wayland shm backing storage", errno);
    }
    buffer->address = static_cast<std::byte*>(mapping);
    buffer->bytes = static_cast<std::size_t>(bytes);
    impl_->shmBytes += buffer->bytes;
    buffer->size = size;
    detail::Handle<wl_shm_pool> pool(wl_shm_create_pool(impl_->shm.get(), fd.get(), bytes));
    if (!pool) {
        return detail::invalid("Could not create the Wayland shm pool");
    }
    buffer->proxy.reset(wl_shm_pool_create_buffer(pool.get(), 0, size.width, size.height, stride,
                                                 WL_SHM_FORMAT_ARGB8888));
    if (!buffer->proxy || wl_buffer_add_listener(buffer->proxy.get(), &detail::bufferListener, buffer.get()) < 0) {
        return detail::invalid("Could not create the Wayland shm buffer");
    }
    return std::unique_ptr<ShmBuffer>(new ShmBuffer(impl_, std::move(buffer)));
} catch (...) {
    return detail::invalid("Could not allocate the Wayland shm buffer");
}

Result<std::unique_ptr<LayerSurface>> Display::createLayer(const LayerSurfaceSpec& spec) try {
    if (!impl_->ready || impl_->failure || !detail::validLayer(spec)) {
        return detail::invalid("Invalid layer surface configuration or display unavailable");
    }
    const auto* output = impl_->findOutput(spec.output);
    if (!output) {
        return detail::invalid("Layer surface output is stale or unavailable");
    }
    if ((spec.keyboard == KeyboardMode::OnDemand && impl_->caps.layerShell < 4) ||
        (spec.exclusiveEdge && impl_->caps.layerShell < 5)) {
        return fail(ErrorCode::WAYLAND_003, "Requested layer surface setting is unsupported");
    }
    auto surface = std::make_shared<detail::Surface>(impl_, impl_->nextId++);
    surface->output = spec.output;
    surface->requested = spec.requestedSize;
    if (!surface->initialize()) {
        return detail::invalid("Could not create the Wayland layer surface");
    }
    surface->layer.reset(zwlr_layer_shell_v1_get_layer_surface(impl_->layerShell.get(),
        surface->native.get(), output->proxy.get(), static_cast<std::uint32_t>(spec.layer),
        spec.roleNamespace.c_str()));
    auto* role = surface->layer.get();
    if (!role || zwlr_layer_surface_v1_add_listener(role, &detail::layerListener, surface.get()) < 0) {
        return detail::invalid("Could not assign the Wayland layer role");
    }
    zwlr_layer_surface_v1_set_size(role, static_cast<std::uint32_t>(spec.requestedSize.width),
                                   static_cast<std::uint32_t>(spec.requestedSize.height));
    zwlr_layer_surface_v1_set_anchor(role, spec.anchors);
    zwlr_layer_surface_v1_set_margin(role, spec.margins[0], spec.margins[1],
                                    spec.margins[2], spec.margins[3]);
    zwlr_layer_surface_v1_set_exclusive_zone(role, spec.exclusiveZone);
    zwlr_layer_surface_v1_set_keyboard_interactivity(role, static_cast<std::uint32_t>(spec.keyboard));
    if (spec.exclusiveEdge) {
        zwlr_layer_surface_v1_set_exclusive_edge(role, detail::bits(*spec.exclusiveEdge));
    }
    if (!spec.acceptsPointerInput) {
        detail::Handle<wl_region> region(wl_compositor_create_region(impl_->compositor.get()));
        if (!region) {
            return detail::invalid("Could not create an empty Wayland input region");
        }
        wl_surface_set_input_region(surface->native.get(), region.get());
    }
    surface->updateScale();
    wl_surface_commit(surface->native.get());
    return std::unique_ptr<LayerSurface>(new LayerSurface(std::move(surface)));
} catch (...) {
    return detail::invalid("Could not allocate the Wayland layer surface");
}

Result<void> LayerSurface::setKeyboardMode(KeyboardMode mode) {
    auto& surface = *impl_;
    auto* role = surface.layer.get();
    if (surface.connection.failure || surface.state.closed || !role || mode > KeyboardMode::OnDemand) {
        return detail::invalid("Invalid keyboard mode or unavailable layer surface");
    }
    if (mode == KeyboardMode::OnDemand &&
        zwlr_layer_surface_v1_get_version(role) < ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND_SINCE_VERSION) {
        return fail(ErrorCode::WAYLAND_003, "On-demand keyboard mode requires layer-shell v4");
    }
    zwlr_layer_surface_v1_set_keyboard_interactivity(role, static_cast<std::uint32_t>(mode));
    return {};
}

Result<void> LayerSurface::commitPendingState() {
    auto& surface = *impl_;
    if (surface.connection.failure || surface.state.closed || !surface.submitted) {
        return detail::invalid("Cannot commit state without a mapped layer surface");
    }
    wl_surface_commit(surface.native.get());
    return {};
}

Result<std::unique_ptr<XdgPopup>> LayerSurface::createPopup(const PopupSpec& spec) try {
    auto& parent = *impl_;
    auto& connection = parent.connection;
    if (!connection.caps.xdgShell) {
        return fail(ErrorCode::WAYLAND_003, "Wayland xdg-shell popup capability is unavailable");
    }
    if (connection.failure || parent.state.closed || !parent.submitted || !parent.child.expired() ||
        spec.size.width <= 0 || spec.size.height <= 0 || spec.anchorSize.width <= 0 ||
        spec.anchorSize.height <= 0 || spec.anchorX < 0 || spec.anchorY < 0 ||
        static_cast<std::int64_t>(spec.anchorX) + spec.anchorSize.width > parent.state.logical.width ||
        static_cast<std::int64_t>(spec.anchorY) + spec.anchorSize.height > parent.state.logical.height) {
        return detail::invalid("Invalid popup geometry or layer parent");
    }
    detail::Seat* seat = nullptr;
    for (const auto& [name, candidate] : connection.seats) {
        if (candidate->id == spec.seat && candidate->pressSurface == parent.id &&
            candidate->pressSerial == spec.serial) {
            seat = candidate.get();
            break;
        }
    }
    if (!seat) {
        return detail::invalid("Wayland popup grab requires a press serial from the layer parent");
    }
    auto popup = std::make_shared<detail::Surface>(parent.owner, connection.nextId++);
    popup->parent = impl_;
    popup->output = parent.output;
    if (!popup->initialize()) {
        return detail::invalid("Could not create the Wayland popup surface");
    }
    detail::Handle<xdg_positioner> positioner(
        xdg_wm_base_create_positioner(connection.xdgShell.get()));
    popup->xdg.reset(xdg_wm_base_get_xdg_surface(connection.xdgShell.get(), popup->native.get()));
    if (!positioner || !popup->xdg ||
        xdg_surface_add_listener(popup->xdg.get(), &detail::xdgListener, popup.get()) < 0) {
        return detail::invalid("Could not initialize Wayland popup positioning");
    }
    xdg_positioner_set_size(positioner.get(), spec.size.width, spec.size.height);
    xdg_positioner_set_anchor_rect(positioner.get(), spec.anchorX, spec.anchorY,
                                  spec.anchorSize.width, spec.anchorSize.height);
    xdg_positioner_set_anchor(positioner.get(), XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
    xdg_positioner_set_gravity(positioner.get(), XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(positioner.get(),
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X);
    popup->popup.reset(xdg_surface_get_popup(popup->xdg.get(), nullptr, positioner.get()));
    if (!popup->popup || xdg_popup_add_listener(popup->popup.get(), &detail::popupListener, popup.get()) < 0) {
        return detail::invalid("Could not assign the Wayland popup role");
    }
    zwlr_layer_surface_v1_get_popup(parent.layer.get(), popup->popup.get());
    xdg_popup_grab(popup->popup.get(), seat->native, spec.serial);
    seat->pressSerial.reset();
    parent.child = popup;
    popup->updateScale();
    wl_surface_commit(popup->native.get());
    return std::unique_ptr<XdgPopup>(new XdgPopup(std::move(popup)));
} catch (...) {
    return detail::invalid("Could not allocate the Wayland popup surface");
}

EglWindowBridge::EglWindowBridge(std::shared_ptr<detail::Surface> surface, wl_egl_window* window)
    : surface_(std::move(surface)), window_(window) {}

EglWindowBridge::~EglWindowBridge() {
    wl_egl_window_destroy(window_);
    surface_->egl = false;
}

Result<std::unique_ptr<EglWindowBridge>> EglWindowBridge::create(Surface& surface) try {
    auto impl = surface.impl_;
    if (impl->connection.failure || impl->state.closed || !impl->state.configured || impl->egl) {
        return detail::invalid("Wayland surface cannot create an EGL window");
    }
    std::unique_ptr<wl_egl_window, decltype(&wl_egl_window_destroy)> window(wl_egl_window_create(
        impl->native.get(), impl->state.pixels.width, impl->state.pixels.height), wl_egl_window_destroy);
    if (!window) {
        return detail::invalid("Could not create the Wayland EGL window");
    }
    auto bridge = std::unique_ptr<EglWindowBridge>(new EglWindowBridge(impl, window.get()));
    window.release();
    impl->egl = true;
    return bridge;
} catch (...) {
    return detail::invalid("Could not allocate the Wayland EGL bridge");
}

wl_display* EglWindowBridge::display() const noexcept { return surface_->owner->native.get(); }
wl_egl_window* EglWindowBridge::window() const noexcept { return window_; }

Result<void> EglWindowBridge::resize(std::uint64_t generation) {
    const auto& state = surface_->state;
    if (surface_->connection.failure || state.closed || !state.configured || state.generation != generation ||
        state.pixels.width <= 0 || state.pixels.height <= 0) {
        return detail::invalid("Wayland EGL window resize is stale or invalid");
    }
    wl_egl_window_resize(window_, state.pixels.width, state.pixels.height, 0, 0);
    return {};
}

} // namespace jgt::wayland
