// Icon themes and tray clients supply SVG documents. Each one passes the libxml2 allowlist
// sanitizer before librsvg renders it. The harness checks that an accepted document renders to
// exactly the requested size as premultiplied RGBA, and that the time budget and limits hold.

#include <chrono>

#include <jgt/engine/svg_rasterizer.hpp>

#include "fuzz_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const auto rasterizer = jgt::engine::SvgRasterizer::createDefault();
    if (!rasterizer) {
        jgt::fuzz::unavailable("no SVG backend is available");
    }
    if (size < 1) {
        return 0;
    }
    const jgt::engine::PhysicalSize target{8 + data[0] % 32, 8 + data[0] / 8 % 32};
    // A generous budget lets sanitizer builds reach the renderer; libFuzzer's -timeout catches
    // documents that run far past it.
    const auto image = (*rasterizer)->rasterize(jgt::fuzz::text(data + 1, size - 1), target, nullptr,
                                                std::chrono::seconds(2));
    if (!image) {
        return 0;
    }
    JGT_FUZZ_CHECK(image->size == target);
    JGT_FUZZ_CHECK(image->pixels.size() ==
                   static_cast<std::size_t>(target.width) * static_cast<std::size_t>(target.height) * 4);
    for (std::size_t i = 0; i < image->pixels.size(); i += 4) {
        const auto alpha = image->pixels[i + 3];
        JGT_FUZZ_CHECK(image->pixels[i] <= alpha && image->pixels[i + 1] <= alpha && image->pixels[i + 2] <= alpha);
    }
    return 0;
}
