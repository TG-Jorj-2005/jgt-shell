// ADR-0004 Phase 3 gate: buffer-age partial redraw must produce the same pixels as a full
// repaint. Two layer surfaces draw the same frame sequence, one with render.partialRedraw and
// one without. Before each swap both back buffers are read and compared byte for byte, so any
// stale pixel left outside the repaired region fails the test.
#include <GLES3/gl3.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

#include <jgt/diagnostics/logger.hpp>
#include <jgt/gles/renderer.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/xdg.hpp>
#include <jgt/wayland/wayland.hpp>

using namespace jgt;
using namespace jgt::engine;

namespace {

constexpr int frameCount = 24;
constexpr PhysicalSize surfaceSize{96, 48};

template <typename T>
bool checked(const Result<T>& result) {
    if (!result) {
        std::cerr << result.error().message << '\n';
    }
    return result.has_value();
}

constexpr std::array<Color, 3> palette{{{0.9F, 0.2F, 0.1F, 1}, {0.1F, 0.6F, 0.9F, 1}, {0.8F, 0.8F, 0.1F, 1}}};

Color swatch(int frame) { return palette[static_cast<std::size_t>(frame / 2 % 3)]; }
Color clipped(int frame) { return palette[static_cast<std::size_t>((frame / 4 + 1) % 3)]; }
float squareX(int frame) { return 4.0F + static_cast<float>(frame * 7 % 76); }

constexpr LogicalRect swatchRect{32, 4, 16, 16};
constexpr LogicalRect clipBounds{50, 20, 40, 26};

DrawList scene(int frame) {
    const Color background{0.1F, 0.1F, 0.12F, 1};
    return {
        FillRect{{0, 0, 96, 48}, background},
        RoundedRect{{4, 4, 24, 24}, {6, 6, 6, 6}, Color{0, 0.8F, 0.2F, 1}, 2, Color{1, 0, 0, 1}},
        FillRect{swatchRect, swatch(frame)},
        PushOpacity{0.7F},
        RoundedRect{{squareX(frame), 30, 10, 10}, {3, 3, 3, 3}, Color{1, 1, 1, 1}, 0, {}},
        PopOpacity{},
        PushClip{clipBounds, 8},
        PushClip{{56, 24, 40, 30}, 5},
        FillRect{{40, 10, 60, 40}, clipped(frame)},
        PopClip{},
        PopClip{},
    };
}

// The logical regions that differ from the previous frame.
std::vector<LogicalRect> damage(int frame) {
    if (frame == 0) {
        return {};
    }
    std::vector<LogicalRect> rects{{squareX(frame - 1), 30, 10, 10}, {squareX(frame), 30, 10, 10}};
    if (swatch(frame) != swatch(frame - 1)) {
        rects.push_back(swatchRect);
    }
    if (clipped(frame) != clipped(frame - 1)) {
        rects.push_back(clipBounds);
    }
    return rects;
}

struct Side {
    std::unique_ptr<wayland::LayerSurface> layer;
    std::unique_ptr<gles::Renderer> renderer;
    std::optional<TargetId> target;
    core::Subscription changes;
    std::vector<std::array<GLubyte, 4>> pixels;
};

bool render(Side& side, int frame) {
    const auto& state = side.layer->current();
    const PhysicalSize size{state.pixels.width, state.pixels.height};
    if (size != surfaceSize) {
        std::cerr << "Unexpected headless framebuffer size\n";
        return false;
    }
    const auto rects = damage(frame);
    auto plan = side.renderer->beginFrame(*side.target, {size, Scale{1}, rects, {0, 0, 0, 1}, state.generation});
    if (!checked(plan) || !checked(side.renderer->draw(*plan, scene(frame)))) {
        return false;
    }
    side.pixels.resize(static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height));
    glReadPixels(0, 0, size.width, size.height, GL_RGBA, GL_UNSIGNED_BYTE, side.pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        std::cerr << "Could not read the back buffer\n";
        return false;
    }
    return checked(side.renderer->present(std::move(*plan)));
}

bool same(const Side& partial, const Side& full, int frame) {
    for (std::size_t i = 0; i < partial.pixels.size(); ++i) {
        if (partial.pixels[i] != full.pixels[i]) {
            const auto width = static_cast<std::size_t>(surfaceSize.width);
            std::cerr << "Frame " << frame << ": partial redraw differs at (" << i % width << ", "
                      << surfaceSize.height - 1 - static_cast<int>(i / width) << ")\n";
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string_view(argv[1]).empty() || std::getenv("__EGL_VENDOR_LIBRARY_FILENAMES")) {
        return 64;
    }
    const auto* isolated = std::getenv("JGT_HEADLESS_SWAY_RUNTIME");
    const auto* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (!isolated || !runtime || std::string_view(isolated) != runtime || std::getenv("WAYLAND_SOCKET")) {
        std::cerr << "The partial-redraw test requires the private headless-sway runtime\n";
        return 1;
    }
    auto paths = os::XdgPaths::fromEnvironment();
    auto loop = os::EventLoop::create();
    if (!checked(paths) || !checked(loop)) {
        return 1;
    }
    diagnostics::Logger logger;
    auto display = wayland::Display::connect(**loop, logger, *paths);
    if (!checked(display)) {
        return display.error().systemError == EPERM || display.error().systemError == EACCES ? 77 : 1;
    }

    std::array<Side, 2> sides; // [0] partial redraw, [1] full repaint
    int frame = 0;
    bool failed = false;
    bool done = false;
    auto stop = [&](const char* reason) {
        std::cerr << reason << '\n';
        failed = true;
        (*loop)->stop();
    };
    bool stepping = false;
    auto step = [&] {
        if (done || failed || stepping) {
            return;
        }
        stepping = true;
        struct Reset {
            bool& flag;
            ~Reset() { flag = false; }
        } reset{stepping};
        for (const auto& side : sides) {
            const auto& state = side.layer->current();
            if (!state.configured && !state.configureSerial) {
                return;
            }
        }
        // Sway re-sends same-size configures on arrange; acknowledge every one.
        for (auto& side : sides) {
            if (const auto serial = side.layer->current().configureSerial) {
                if (!checked(side.layer->acceptConfigure(*serial))) {
                    return stop("Could not acknowledge a layer configure");
                }
            }
        }
        if (!sides[0].renderer) {
            for (std::size_t i = 0; i < sides.size(); ++i) {
                auto& side = sides[i];
                gles::RendererOptions options;
                options.partialRedraw = i == 0;
                if (i == 0) {
                    options.vendorLibraryFile = argv[1];
                }
                auto created = gles::Renderer::create(*side.layer, std::move(options));
                if (!checked(created)) {
                    return stop("Could not initialize a GLES renderer");
                }
                side.renderer = std::move(*created);
                auto target = side.renderer->attach(*side.layer);
                if (!checked(target)) {
                    return stop("Could not attach a layer surface");
                }
                side.target = *target;
            }
        }
        for (auto& side : sides) {
            side.layer->requestRedraw(); // A surface submits only when dirty.
        }
        if (!sides[0].layer->canSubmit() || !sides[1].layer->canSubmit()) {
            return;
        }
        if (frame == frameCount) {
            done = true;
            (*loop)->stop();
            return;
        }
        if (!render(sides[0], frame) || !render(sides[1], frame)) {
            return stop("Drawing or presentation failed");
        }
        if (!same(sides[0], sides[1], frame)) {
            return stop("Partial redraw left stale pixels");
        }
        ++frame;
    };

    auto start = (*display)->capabilities().subscribe([&](const auto& caps) {
        if (sides[0].layer || !caps.value) {
            return;
        }
        const auto outputs = (*display)->outputs().snapshot().value;
        if (!caps.value->layerShell || !outputs || outputs->empty()) {
            return stop("Required layer-shell globals or a headless output are missing");
        }
        for (std::size_t i = 0; i < sides.size(); ++i) {
            wayland::LayerSurfaceSpec spec;
            spec.output = outputs->front().id;
            spec.requestedSize = {surfaceSize.width, surfaceSize.height};
            spec.anchors = wayland::Edge::Left | (i == 0 ? wayland::Edge::Top : wayland::Edge::Bottom);
            auto created = (*display)->createLayer(spec);
            if (!checked(created)) {
                return stop("Could not create a layer surface");
            }
            sides[i].layer = std::move(*created);
            auto sub = sides[i].layer->state().subscribe([&](const auto& revision) {
                if (!revision.value || revision.value->closed) {
                    return stop("A layer closed during the test");
                }
                step();
            });
            if (!checked(sub)) {
                return stop("Could not observe a layer");
            }
            sides[i].changes = std::move(*sub);
        }
    });
    auto deadline = (*loop)->after(std::chrono::seconds(15), [&] { stop("Partial-redraw test timed out"); });
    if (!checked(start) || !checked(deadline)) {
        return 1;
    }
    auto ran = (*display)->run();
    const auto stats = sides[0].renderer ? sides[0].renderer->stats() : RenderStats{};
    if (sides[0].renderer) {
        std::cout << "renderer " << sides[0].renderer->info().renderer << '\n';
    }
    for (auto& side : sides) {
        side.changes.cancel();
        side.renderer.reset();
        side.layer.reset();
    }
    display->reset();
    if (!checked(ran) || failed || !done) {
        return 1;
    }
    std::cout << "frames " << frameCount << ", partial " << stats.partialFrames << ", full " << stats.fullFrames
              << ", last repaired fraction " << stats.lastRepairedAreaFraction << '\n';
    if (stats.partialFrames == 0) {
        // Equality holds trivially without buffer age; report that the path was not exercised.
        std::cout << "SKIP: the EGL platform never offered a reusable back buffer (EGL_EXT_buffer_age)\n";
        return 77;
    }
    return 0;
}
