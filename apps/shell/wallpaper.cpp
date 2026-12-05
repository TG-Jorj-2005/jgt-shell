#include "wallpaper.hpp"
#include "wallpaper_decode.h"

#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/os/unique_fd.hpp>

namespace jgt::shell {

std::uint32_t argb(engine::Color color) {
    const auto channel = [](float value) { return static_cast<std::uint32_t>(std::lround(255 * value)); };
    return channel(color.a) << 24 | channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b);
}

std::optional<std::size_t> wallpaperBytes(wayland::Size size) {
    if (size.width <= 0 || size.height <= 0 || size.width > JGT_IMAGE_SIDE_LIMIT ||
        size.height > JGT_IMAGE_SIDE_LIMIT || size.width > JGT_IMAGE_BYTES_LIMIT / 4 / size.height) {
        return {};
    }
    return static_cast<std::size_t>(size.width) * static_cast<std::size_t>(size.height) * 4;
}

Result<Pixels> decodeWallpaper(const std::filesystem::path& path, wayland::Size size,
                               std::uint32_t background, os::MemoryLedger ledger,
                               os::CancellationToken stop) {
    const auto bytes = wallpaperBytes(size);
    if (!bytes) {
        return fail(ErrorCode::IMG_002, "Wallpaper output exceeds decode limits");
    }

    constexpr std::size_t encodedLimit = 16 * 1024 * 1024;
    os::UniqueFd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat status {};
    if (!file || ::fstat(file.get(), &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0) {
        return fail(ErrorCode::IMG_001, "Wallpaper is unreadable or is not a regular file");
    }
    if (std::cmp_greater(status.st_size, encodedLimit)) {
        return fail(ErrorCode::IMG_002, "Wallpaper file exceeds encoded size limit");
    }
    const auto encodedBytes = static_cast<std::size_t>(status.st_size);
    auto reservation = ledger.reserve(encodedBytes);
    if (!reservation) {
        return fail(ErrorCode::IMG_002, "Wallpaper input exceeds the remaining decode budget");
    }
    std::vector<unsigned char> input(encodedBytes);
    std::size_t used = 0;
    while (used < input.size() && !stop.stopRequested()) {
        auto count = ::read(file.get(), input.data() + used, input.size() - used);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return fail(ErrorCode::IMG_001, "Wallpaper read failed");
        }
        used += static_cast<std::size_t>(count);
    }
    if (stop.stopRequested()) {
        return fail(ErrorCode::IMG_001, "Wallpaper decode cancelled");
    }
    unsigned char trailing = 0;
    if (::read(file.get(), &trailing, 1) != 0) {
        return fail(ErrorCode::IMG_001, "Wallpaper file changed during read");
    }
    Pixels pixels(*bytes / 4);
    const jgt_decode job{input.data(), input.size(), pixels.data(), static_cast<unsigned>(size.width),
        static_cast<unsigned>(size.height), background,
        [](void* token) { return static_cast<int>(static_cast<os::CancellationToken*>(token)->stopRequested()); },
        &stop};
    switch (jgt_decode_wallpaper(&job)) {
    case JGT_DECODE_OK:
        return pixels;
    case JGT_DECODE_LIMIT:
        return fail(ErrorCode::IMG_002, "Wallpaper exceeds image limits");
    case JGT_DECODE_CANCELLED:
        return fail(ErrorCode::IMG_001, "Wallpaper decode cancelled");
    case JGT_DECODE_INVALID:
        return fail(ErrorCode::IMG_001, "Wallpaper decode failed");
    }
    return fail(ErrorCode::IMG_001, "Wallpaper decode failed");
}
} // namespace jgt::shell
