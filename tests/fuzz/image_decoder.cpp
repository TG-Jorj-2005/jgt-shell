// Wallpapers, notification images and tray icons reach the PNG, JPEG and WebP decoders from
// files and D-Bus clients the shell does not control. The harness checks that the header
// inspection and size arithmetic accept only images that decode to exactly the requested
// size, as premultiplied RGBA with no colour channel above its alpha.

#include <jgt/engine/image_decoder.hpp>

#include "fuzz_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 2) {
        return 0;
    }
    // Small targets keep each run fast; the decoder's own limits are checked separately.
    const jgt::engine::PhysicalSize target{1 + data[0] % 64, 1 + data[1] % 64};
    const std::span bytes(reinterpret_cast<const std::byte*>(data + 2), size - 2);
    const auto image = jgt::engine::ImageDecoder::decode(bytes, target);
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
