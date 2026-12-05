#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include <jgt/diagnostics/logger.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/xdg.hpp>
#include <jgt/wayland/wayland.hpp>

using namespace jgt;
using namespace jgt::wayland;

int main() {
    const auto* isolated = std::getenv("JGT_HEADLESS_SWAY_RUNTIME");
    const auto* runtime = std::getenv("XDG_RUNTIME_DIR");
    const auto* socket = std::getenv("WAYLAND_DISPLAY");
    if (!isolated || !runtime || std::string_view(isolated) != runtime || !socket ||
        !std::string_view(socket).starts_with("wayland-") ||
        std::string_view(socket).contains('/') || std::getenv("WAYLAND_SOCKET")) {
        std::cerr << "The smoke test requires the private headless-sway runtime\n";
        return 1;
    }

    auto paths = os::XdgPaths::fromEnvironment();
    auto loop = os::EventLoop::create();
    if (!paths || !loop) {
        return 1;
    }
    diagnostics::Logger logger;
    auto display = Display::connect(**loop, logger, *paths);
    if (!display) {
        return display.error().systemError == EPERM || display.error().systemError == EACCES ? 77 : 1;
    }

    std::unique_ptr<LayerSurface> layer;
    std::unique_ptr<ShmBuffer> buffer;
    core::Subscription surfaceChanges;
    bool complete = false;
    unsigned releases = 0;
    auto stop = [&](const char* reason) {
        std::cerr << reason << '\n';
        (*loop)->stop();
    };
    auto start = (*display)->capabilities().subscribe([&](const auto& caps) {
        if (layer || !caps.value) {
            return;
        }
        const auto outputs = (*display)->outputs().snapshot().value;
        if (caps.value->compositor < 4 || !caps.value->layerShell || !caps.value->shm ||
            !outputs || outputs->size() != 1 || outputs->front().modePixels != Size{1280, 720}) {
            stop("Required globals or the expected headless output are missing");
            return;
        }
        LayerSurfaceSpec spec;
        spec.output = outputs->front().id;
        spec.requestedSize = {96, 48};
        spec.anchors = Edge::Top | Edge::Left;
        auto created = (*display)->createLayer(spec);
        auto pixels = (*display)->createShm({96, 48});
        if (!created || !pixels || (*created)->commitShm(**pixels, (*created)->current().generation)) {
            stop("Layer creation, buffer creation or pre-configure rejection failed");
            return;
        }
        layer = std::move(*created);
        const auto invalid = layer->setKeyboardMode(static_cast<KeyboardMode>(3));
        const auto onDemand = layer->setKeyboardMode(KeyboardMode::OnDemand);
        if (layer->commitPendingState() || invalid || invalid.error().code != ErrorCode::WAYLAND_004 ||
            (caps.value->layerShell >= 4 ? !onDemand :
                (onDemand || onDemand.error().code != ErrorCode::WAYLAND_003)) ||
            !layer->setKeyboardMode(KeyboardMode::Exclusive)) {
            stop("Layer keyboard mode validation failed");
            return;
        }
        auto sub = layer->state().subscribe([&](const auto& rev) {
            if (!rev.value || rev.value->closed) {
                stop("Layer closed before the first frame");
                return;
            }
            if (const auto serial = rev.value->configureSerial; serial && !buffer) {
                if (rev.value->logical != Size{96, 48} || !layer->acceptConfigure(*serial)) {
                    stop("Layer configure acknowledgement failed");
                    return;
                }
                auto shm = (*display)->createShm(layer->current().pixels);
                if (!shm) {
                    stop("Could not allocate the configured shm buffer");
                    return;
                }
                buffer = std::move(*shm);
                buffer->onRelease([&]() noexcept {
                    ++releases;
                    if (complete) {
                        (*loop)->stop();
                    }
                });
                std::ranges::fill(buffer->writablePixels(), std::byte{0xff});
                if (!layer->commitShm(*buffer, layer->current().generation) ||
                    !buffer->busy() || !buffer->writablePixels().empty()) {
                    stop("Could not submit the shm buffer or protect it while busy");
                    return;
                }
                if (!layer->setKeyboardMode(KeyboardMode::None) || !layer->commitPendingState()) {
                    stop("Could not release layer keyboard interactivity with the buffer retained");
                }
            }
            if (rev.value->frames == 1) {
                complete = !layer->canSubmit();
                surfaceChanges.cancel();
                layer.reset();
                buffer.reset();
                if (!complete || releases != 0) {
                    (*loop)->stop();
                }
            }
        });
        if (!sub) {
            stop("Could not observe the layer surface");
            return;
        }
        surfaceChanges = std::move(*sub);
    });
    auto deadline = (*loop)->after(std::chrono::seconds(5), [&] { stop("Wayland smoke test timed out"); });
    if (!start || !deadline) {
        return 1;
    }
    const auto ran = (*display)->run();
    const bool reclaimed = releases == 1 && (*display)->shmBytes() == 0;
    surfaceChanges.cancel();
    layer.reset();
    buffer.reset();
    display->reset();
    if (!ran) {
        std::cerr << ran.error().message << '\n';
    }
    return ran && complete && reclaimed ? 0 : 1;
}
