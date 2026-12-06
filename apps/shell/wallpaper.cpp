#include "wallpaper.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace jgt::shell {

std::uint32_t argb(engine::Color color) {
    const auto channel = [](float value) { return static_cast<std::uint32_t>(std::lround(255 * value)); };
    return channel(color.a) << 24 | channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b);
}

namespace {
Result<engine::ReservedImage> composite(Result<engine::ReservedImage> loaded, wayland::Size size,
    std::uint32_t background, const os::CancellationToken& stop) {
    if (!loaded) {
        return std::unexpected(loaded.error());
    }
    auto& pixels = loaded->image.pixels;
    const auto bytes = engine::ImageDecoder::pixelBytes({size.width, size.height});
    if (!bytes || pixels.size() != *bytes) std::abort();
    const auto stride = static_cast<std::size_t>(size.width) * 4;
    for (std::size_t row = 0; row < pixels.size(); row += stride) {
        if (stop.stopRequested()) {
            return fail(ErrorCode::IMG_001, "Wallpaper composition cancelled");
        }
        for (auto index = row; index < row + stride; index += 4) {
            const auto inverse = 255u - std::to_integer<unsigned>(pixels[index + 3]);
            const auto channel = [&](std::size_t offset, unsigned shift) {
                return std::to_integer<std::uint32_t>(pixels[index + offset]) +
                    ((((background >> shift) & 255u) * inverse + 127u) / 255u);
            };
            const std::uint32_t pixel = 0xff000000u | (channel(0, 16) << 16) |
                (channel(1, 8) << 8) | channel(2, 0);
            std::memcpy(pixels.data() + index, &pixel, sizeof(pixel));
        }
    }
    return loaded;
}

} // namespace

Result<engine::ReservedImage> decodeWallpaper(const std::filesystem::path& path, wayland::Size size,
    std::uint32_t background, const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    return composite(engine::ImageDecoder::load(path, {size.width, size.height}, ledger, stop),
        size, background, stop);
}

Result<engine::ReservedImage> decodeWallpaper(os::UniqueFd fd, wayland::Size size,
    std::uint32_t background, const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    return composite(engine::ImageDecoder::load(std::move(fd), {size.width, size.height}, ledger, stop),
        size, background, stop);
}

} // namespace jgt::shell
