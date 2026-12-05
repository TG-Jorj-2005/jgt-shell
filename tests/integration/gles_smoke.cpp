#include "gles_golden.hpp"

#include <GLES3/gl3.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

#include <jgt/diagnostics/logger.hpp>
#include <jgt/engine/widgets.hpp>
#include <jgt/gles/renderer.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/xdg.hpp>
#include <jgt/wayland/wayland.hpp>

using namespace jgt;
using namespace jgt::engine;

namespace {

template <typename T>
bool checked(const Result<T>& result) {
    if (!result) {
        std::cerr << result.error().message;
        if (result.error().systemError) {
            std::cerr << " (native error " << *result.error().systemError << ')';
        }
        std::cerr << '\n';
    }
    return result.has_value();
}

bool pixel(PhysicalSize size, int x, int y, const std::array<int, 4>& expected) {
    std::array<GLubyte, 4> rgba{};
    glReadPixels(x, size.height - y - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    bool matches = glGetError() == GL_NO_ERROR;
    for (std::size_t channel = 0; channel < rgba.size(); ++channel) {
        matches = matches && std::abs(rgba[channel] - expected[channel]) <= 3;
    }
    if (!matches) {
        std::cerr << "Incorrect pixel (" << x << ", " << y << ") RGBA "
                  << +rgba[0] << ' ' << +rgba[1] << ' ' << +rgba[2] << ' ' << +rgba[3] << '\n';
    }
    return matches;
}

class ClipFill : public Node {
    Result<void> onPaint(DrawList& list, const PaintContext&) const override {
        // Paint past both clip bounds so the fill itself cannot hide a missing mask.
        list.emplace_back(FillRect{{-96, -96, 192, 192}, {1, 1, 1, 1}});
        return {};
    }
};

bool nestedClips(gles::Renderer& renderer, const FramePlan& frame, PhysicalSize size, bool transformed) {
    auto root = std::make_unique<Stack>();
    auto parent = std::make_unique<Stack>();
    parent->setFixedSize(LogicalSize{36, 32});
    parent->setOffset({10, 8});
    parent->setClipToBounds(true, transformed ? 0 : 12);
    auto child = std::make_unique<ClipFill>();
    child->setFixedSize(LogicalSize{46, 34});
    child->setOffset(transformed ? LogicalPoint{-7, 6} : LogicalPoint{2, 1});
    child->setClipToBounds(true, transformed ? 0 : 5);
    if (transformed) {
        parent->setTransform({1, 0.5F, 0, 1});
        child->setTransform({1, 0, 0.25F, 1});
    }
    const auto& target = parent->append(std::move(child));
    root->append(std::move(parent));
    SceneRoot scene(std::move(root));
    const auto width = static_cast<float>(size.width);
    const auto height = static_cast<float>(size.height);
    scene.layout({width, height});
    DrawList commands{FillRect{{0, 0, width, height}, {0, 0, 0, 1}}};
    if (!checked(scene.emit(commands)) || !checked(renderer.draw(frame, commands))) {
        return false;
    }
    const auto stride = static_cast<std::size_t>(size.width);
    std::vector<std::array<GLubyte, 4>> pixels(stride * static_cast<std::size_t>(size.height));
    glReadPixels(0, 0, size.width, size.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        std::cerr << "Could not read nested clip pixels\n";
        return false;
    }
    std::size_t hits = 0;
    for (int y = 0; y < size.height; ++y) {
        const auto row = static_cast<std::size_t>(size.height - 1 - y) * stride;
        for (std::size_t x = 0; x < stride; ++x) {
            const auto index = row + x;
            const bool painted = pixels[index][0] != 0;
            const bool hit = scene.hitTest({static_cast<float>(x) + 0.5F,
                                            static_cast<float>(y) + 0.5F}) == target.id();
            if (painted != hit) {
                std::cerr << (transformed ? "Transformed" : "Rounded") << " nested clips at ("
                          << x << ", " << y << ") painted=" << painted << " hit=" << hit << '\n';
                return false;
            }
            hits += hit;
        }
    }
    return hits > 0 && hits < pixels.size();
}

bool paint(gles::Renderer& renderer, wayland::LayerSurface& layer) {
    const auto info = renderer.info();
    if (!info.software || !info.renderer.contains("llvmpipe")) {
        std::cerr << "Expected llvmpipe, got " << info.renderer << '\n';
        return false;
    }

    const auto target = renderer.attach(layer);
    const auto texture = renderer.createTexture(TextureFormat::R8, {2, 2});
    if (!checked(target) || !checked(texture)) {
        return false;
    }
    const auto overBudget = renderer.createTexture(TextureFormat::R8, {1, 1});
    if (overBudget || overBudget.error().code != ErrorCode::RES_002 || renderer.stats().textureBytes != 4) {
        std::cerr << "GLES texture budget was not enforced\n";
        return false;
    }
    const std::array<std::byte, 5> rows{std::byte{128}, std::byte{128}, std::byte{0},
                                         std::byte{255}, std::byte{255}};
    if (!checked(renderer.updateTexture(*texture, {0, 0, 2, 2}, rows, 3))) {
        return false;
    }

    constexpr Color red{1, 0, 0, 1};
    constexpr Color blue{0, 0, 1, 1};
    constexpr Color green{0, 1, 0, 1};
    constexpr Color white{1, 1, 1, 1};
    const LinearGradient gradient{{0, 0}, {24, 0}, {{{0, red}, {1, blue}}}, 2};
    const DrawList list{
        RoundedRect{{4, 4, 24, 24}, {8, 7, 6, 5}, green, 2, red},
        RoundedRect{{32, 4, 24, 24}, {3, 3, 3, 3}, gradient, 0, {}},
        GlyphRun{*texture, {{{64, 8, 16, 16}, {0, 0, 1, 1}, white}}, GlyphCoverage::R8}
    };
    const DrawList second{FillRect{{83, 8, 4, 4}, Color::fromStraight(1, 0, 0, 0.5F)}};
    const std::array<LogicalRect, 1> damage{{{4, 4, 83, 24}}};
    const auto& state = layer.current();
    const PhysicalSize size{state.pixels.width, state.pixels.height};
    if (size != PhysicalSize{96, 48}) {
        std::cerr << "Unexpected headless framebuffer size\n";
        return false;
    }
    auto frame = renderer.beginFrame(*target, {size, Scale{1}, damage, {0, 0, 0, 1}, state.generation});
    if (!checked(frame) || !checked(renderer.draw(*frame, list)) || !checked(renderer.draw(*frame, second))) {
        return false;
    }
    if (!pixel(size, 4, 4, {0, 0, 0, 255}) || !pixel(size, 16, 5, {255, 0, 0, 255}) ||
        !pixel(size, 16, 16, {0, 255, 0, 255}) || !pixel(size, 35, 16, {218, 0, 37, 255}) ||
        !pixel(size, 52, 16, {37, 0, 218, 255}) || !pixel(size, 66, 9, {128, 128, 128, 255}) ||
        !pixel(size, 66, 22, {255, 255, 255, 255}) || !pixel(size, 84, 9, {128, 0, 0, 255})) {
        return false;
    }
    const auto stats = renderer.stats();
    if (stats.batches != 4 || stats.drawCalls != 4) {
        std::cerr << "Unexpected GLES draw or batch counts\n";
        return false;
    }
    if (!nestedClips(renderer, *frame, size, false) || !nestedClips(renderer, *frame, size, true)) {
        return false;
    }
    const auto receipt = renderer.present(std::move(*frame), damage);
    return checked(receipt) && receipt->target == *target && !layer.canSubmit() &&
           checked(renderer.destroyTexture(*texture)) && renderer.stats().textureBytes == 0;
}

} // namespace

int main(int argc, char** argv) {
    const bool expectFailure = argc == 3 && std::string_view(argv[2]) == "--expect-init-failure";
    std::optional<test::GoldenCase> golden;
    if (argc == 7 && std::string_view(argv[2]) == "--golden") {
        const std::string_view kind = argv[3];
        const std::string_view scale = argv[4];
        if ((kind == "geometry" || kind == "text") && (scale == "100" || scale == "150")) {
            golden.emplace(kind == "text", scale == "100" ? 100 : 150, argv[5], argv[6]);
        }
    }
    if ((argc != 2 && !expectFailure && !golden) || std::string_view(argv[1]).empty() ||
        std::getenv("__EGL_VENDOR_LIBRARY_FILENAMES")) {
        return 64;
    }
    const auto* isolated = std::getenv("JGT_HEADLESS_SWAY_RUNTIME");
    const auto* runtime = std::getenv("XDG_RUNTIME_DIR");
    const auto* socket = std::getenv("WAYLAND_DISPLAY");
    if (!isolated || !runtime || std::string_view(isolated) != runtime || !socket ||
        !std::string_view(socket).starts_with("wayland-") || std::string_view(socket).contains('/') ||
        std::getenv("WAYLAND_SOCKET")) {
        std::cerr << "The GPU smoke test requires the private headless-sway runtime\n";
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

    std::unique_ptr<wayland::LayerSurface> layer;
    std::unique_ptr<gles::Renderer> renderer;
    core::Subscription surfaceChanges;
    bool complete = false;
    int goldenResult = 1;
    bool submitted = false;
    auto stop = [&](const char* reason) {
        std::cerr << reason << '\n';
        (*loop)->stop();
    };
    auto start = (*display)->capabilities().subscribe([&](const auto& caps) {
        if (layer || !caps.value) {
            return;
        }
        const auto outputs = (*display)->outputs().snapshot().value;
        if (!caps.value->layerShell || !outputs || outputs->size() != 1) {
            stop("Required layer-shell globals or headless output are missing");
            return;
        }
        wayland::LayerSurfaceSpec spec;
        spec.output = outputs->front().id;
        spec.requestedSize = golden ? golden->size() : wayland::Size{96, 48};
        spec.anchors = wayland::Edge::Top | wayland::Edge::Left;
        auto created = (*display)->createLayer(spec);
        if (!checked(created)) {
            stop("Could not create the GPU layer surface");
            return;
        }
        layer = std::move(*created);
        auto sub = layer->state().subscribe([&](const auto& revision) {
            if (!revision.value || revision.value->closed) {
                stop("Layer closed before the first GPU frame");
                return;
            }
            if (submitted && revision.value->frames > 0) {
                complete = !layer->canSubmit();
                (*loop)->stop();
                return;
            }
            if (!revision.value->configureSerial || submitted) {
                return;
            }
            if (!checked(layer->acceptConfigure(*revision.value->configureSerial))) {
                stop("Could not acknowledge the GPU layer configure");
                return;
            }
            gles::RendererOptions options;
            if (!golden) {
                options.textureBudgetBytes = 4;
            }
            options.vendorLibraryFile = argv[1];
            options.shaderDiagnostic = [](const Error& error, std::string_view log) {
                std::cerr << error.message << '\n' << log;
            };
            gles::VendorPinResult pinResult;
            auto createdRenderer = gles::Renderer::create(*layer, std::move(options), &pinResult);
            if (pinResult != gles::VendorPinResult::Applied || std::getenv("__EGL_VENDOR_LIBRARY_FILENAMES")) {
                stop("GLES initialization did not apply and clear the vendor pin");
                return;
            }
            if (expectFailure) {
                complete = !createdRenderer && createdRenderer.error().code == ErrorCode::GPU_001;
                if (!complete) {
                    std::cerr << "Expected typed JGT-GPU-001 initialization failure\n";
                    checked(createdRenderer);
                }
                (*loop)->stop();
            } else if (checked(createdRenderer)) {
                renderer = std::move(*createdRenderer);
                if (golden) {
                    goldenResult = test::runGolden(*golden, *renderer, *layer);
                    (*loop)->stop();
                    return;
                }
                submitted = paint(*renderer, *layer);
                if (!submitted) {
                    stop("GLES drawing or presentation failed");
                }
            } else {
                stop("Could not initialize the GLES renderer");
            }
        });
        if (!checked(sub)) {
            stop("Could not observe the GPU layer");
            return;
        }
        surfaceChanges = std::move(*sub);
    });

    auto deadline = (*loop)->after(std::chrono::seconds(8), [&] { stop("GPU smoke test timed out"); });
    if (!checked(start) || !checked(deadline)) {
        return 1;
    }
    auto ran = (*display)->run();
    surfaceChanges.cancel();
    renderer.reset();
    layer.reset();
    display->reset();
    if (!checked(ran)) {
        return 1;
    }
    return golden ? goldenResult : (complete ? 0 : 1);
}
