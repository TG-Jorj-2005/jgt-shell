#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <sys/types.h>
#include <vector>

#include <jgt/core/observable.hpp>
#include <jgt/wayland/input.hpp>

namespace jgt::diagnostics { class Logger; }
namespace jgt::os { class EventLoop; class MemoryLedger; class XdgPaths; }
namespace jgt::platform { class ClipboardPort; }

namespace jgt::wayland {
namespace detail { struct Connection; struct Surface; struct Buffer; }

struct Size {
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool operator==(const Size&) const = default;
};

struct OutputId {
    std::uint32_t name = 0;
    std::uint64_t generation = 0;
    bool operator==(const OutputId&) const = default;
};

struct Output {
    OutputId id;
    std::string name;
    std::string description;
    std::string make;
    std::string model;
    std::int32_t x = 0;
    std::int32_t y = 0;
    Size physicalMm;
    Size modePixels;
    std::int32_t refreshMilliHz = 0;
    std::int32_t subpixel = 0;
    std::int32_t transform = 0;
    std::int32_t scale = 1;
};

struct Capabilities {
    std::uint32_t compositor = 0;
    std::uint32_t shm = 0;
    std::uint32_t layerShell = 0;
    std::uint32_t xdgShell = 0;
    std::uint32_t viewporter = 0;
    std::uint32_t fractionalScale = 0;
    std::uint32_t presentation = 0;
    std::uint32_t cursorShape = 0;
    std::uint32_t singlePixelBuffer = 0;
    std::size_t seats = 0;
    std::optional<std::uint32_t> presentationClock;
};

enum class Layer : std::uint32_t { Background, Bottom, Top, Overlay };
enum class Edge : std::uint32_t { Top = 1, Bottom = 2, Left = 4, Right = 8 };
enum class KeyboardMode : std::uint32_t { None, Exclusive, OnDemand };

constexpr std::uint32_t operator|(Edge a, Edge b) {
    return static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b);
}
constexpr std::uint32_t operator|(std::uint32_t a, Edge b) {
    return a | static_cast<std::uint32_t>(b);
}

struct LayerSurfaceSpec {
    OutputId output;
    Layer layer = Layer::Top;
    std::uint32_t anchors = 0;
    Size requestedSize;
    std::array<std::int32_t, 4> margins{}; // Top, right, bottom, left.
    std::int32_t exclusiveZone = 0;
    std::optional<Edge> exclusiveEdge;
    KeyboardMode keyboard = KeyboardMode::None;
    std::string roleNamespace = "jgt-shell";
    bool acceptsPointerInput = true;
};

struct PopupSpec {
    std::int32_t anchorX = 0;
    std::int32_t anchorY = 0;
    Size anchorSize;
    Size size;
    std::uint64_t seat = 0;
    std::uint32_t serial = 0; // From a qualifying button or key press on the parent.
};

struct PresentationSample {
    std::uint32_t clockId = 0;
    std::uint64_t seconds = 0;
    std::uint32_t nanoseconds = 0;
    std::uint32_t refreshNanoseconds = 0;
    std::uint64_t sequence = 0;
    std::uint32_t flags = 0;
};

struct SurfaceState {
    std::uint64_t generation = 1;
    std::optional<std::uint32_t> configureSerial;
    bool configured = false;
    bool closed = false;
    Size logical;
    Size pixels;
    std::int32_t bufferScale = 1;
    std::uint32_t scale120 = 120;
    bool fractional = false;
    std::uint64_t frames = 0;
    std::uint32_t lastFrameTimeMs = 0;
    std::optional<std::uint64_t> firstFrameMonotonicNs;
    std::optional<PresentationSample> firstPresentation;
    std::optional<PresentationSample> lastPresentation;
    std::uint64_t presented = 0;
    std::uint64_t discarded = 0;
    std::int32_t x = 0; // Popup origin relative to its parent.
    std::int32_t y = 0;
};

class ShmBuffer {
public:
    ~ShmBuffer();
    Size size() const noexcept;
    std::span<std::byte> writablePixels() noexcept;
    bool busy() const noexcept;
    // Called on the loop thread on release, even if the client drops its handle.
    void onRelease(std::move_only_function<void() noexcept> callback);

private:
    friend class Display;
    friend class Surface;
    ShmBuffer(std::shared_ptr<detail::Connection> owner, std::shared_ptr<detail::Buffer> impl);
    std::shared_ptr<detail::Connection> owner_;
    std::shared_ptr<detail::Buffer> impl_;
};

class Surface {
public:
    virtual ~Surface();
    std::uint64_t id() const noexcept;
    const SurfaceState& current() const noexcept;
    const core::Observable<SurfaceState>& state() const noexcept;
    Result<void> acceptConfigure(std::uint32_t serial);
    void requestRedraw() noexcept;
    bool canSubmit() const noexcept;
    // EGL callers arm immediately before a swap. The swap commits the surface.
    Result<void> armPresentation(std::uint64_t generation);
    // Discard the frame tracking armed for an unsuccessful EGL presentation.
    void cancelPresentation() noexcept;
    Result<void> commitShm(ShmBuffer& buffer, std::uint64_t generation);
    // Acknowledge and commit with the existing shm attachment. The caller
    // must retain the buffer and verify that its surface geometry is unchanged.
    Result<void> commitRetainedShm(std::uint64_t generation);

protected:
    explicit Surface(std::shared_ptr<detail::Surface> impl);

private:
    friend class Display;
    friend class LayerSurface;
    friend class EglWindowBridge;
    std::shared_ptr<detail::Surface> impl_;
};

class XdgPopup final : public Surface {
    friend class LayerSurface;
    using Surface::Surface;
};

class LayerSurface final : public Surface {
public:
    // Stage keyboard interactivity for the next surface commit.
    Result<void> setKeyboardMode(KeyboardMode mode);
    // Commit staged state on a mapped layer without submitting a new buffer.
    Result<void> commitPendingState();
    Result<std::unique_ptr<XdgPopup>> createPopup(const PopupSpec& spec);

private:
    friend class Display;
    using Surface::Surface;
};

// All methods and object destruction belong to the loop thread. The loop and logger
// outlive the display and its children. Run using Display::run to service the socket.
struct SeatFocus {
    std::uint64_t seat;
    std::uint64_t pointerSurface;
    std::uint64_t keyboardSurface;
};

class Display {
public:
    static Result<std::unique_ptr<Display>> connect(os::EventLoop& loop,
        diagnostics::Logger& logger, const os::XdgPaths& paths);
    ~Display();
    Result<void> run();
    const core::Observable<Capabilities>& capabilities() const noexcept;
    const core::Observable<std::vector<Output>>& outputs() const noexcept;
    platform::ClipboardPort& clipboard() noexcept;
    std::optional<dev_t> mainDevice() const noexcept;
    // Startup is asynchronous. Create surfaces after capabilities become Available.
    Result<std::unique_ptr<LayerSurface>> createLayer(const LayerSurfaceSpec& spec);
    Result<std::unique_ptr<ShmBuffer>> createShm(Size size, const os::MemoryLedger* ledger = nullptr);
    std::size_t shmBytes() const noexcept;
    std::vector<SeatFocus> seatFocus(std::size_t limit) const;
    // Called when a compositor release frees SHM after the client dropped its buffer.
    void onShmReclaimed(std::move_only_function<void()> callback);
    void onInput(std::move_only_function<void(std::span<const InputEvent>)> callback);
    Result<void> setCursor(std::uint64_t seat, Cursor cursor);

private:
    explicit Display(std::shared_ptr<detail::Connection> impl);
    std::shared_ptr<detail::Connection> impl_;
};

} // namespace jgt::wayland
