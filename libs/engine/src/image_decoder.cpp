#include "image_file.hpp"
#include "raster_codecs.h"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <unistd.h>
#include <webp/decode.h>

namespace jgt::engine {
namespace {

constexpr std::size_t mib = 1024 * 1024;
constexpr Error cancelled{ErrorCode::IMG_001, "Image decode cancelled"};
constexpr Error corrupt{ErrorCode::IMG_001, "Image data is invalid or unsupported"};
constexpr Error limit{ErrorCode::IMG_002, "Image exceeds decode limits"};
constexpr Error memoryRefused{ErrorCode::RES_002, "Image decode could not allocate memory"};

enum class Codec { Png, Jpeg, Webp };

struct ImageInfo {
    Codec codec;
    std::size_t scratch;
};

unsigned getBe32(const std::byte* data) {
    unsigned result = 0;
    for (unsigned i = 0; i < 4; ++i) {
        result = (result << 8) | std::to_integer<unsigned>(data[i]);
    }
    return result;
}

Result<ImageInfo> inspect(std::span<const std::byte> input) {
    if (input.size() > ImageDecoder::encodedLimit) {
        return std::unexpected(limit);
    }
    const auto* data = reinterpret_cast<const unsigned char*>(input.data());
    if (input.size() >= 24 && std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0) {
        const auto width = getBe32(input.data() + 16);
        const auto height = getBe32(input.data() + 20);
        if (width > ImageDecoder::sideLimit || height > ImageDecoder::sideLimit ||
            !ImageDecoder::pixelBytes({static_cast<int>(width), static_cast<int>(height)})) {
            return std::unexpected(limit);
        }
        return ImageInfo{Codec::Png, 3 * mib};
    }
    if (input.size() >= 2 && data[0] == 0xff && data[1] == 0xd8) {
        return ImageInfo{Codec::Jpeg, 3 * mib};
    }
    if (input.size() < 12 || std::memcmp(data, "RIFF", 4) != 0 ||
        std::memcmp(data + 8, "WEBP", 4) != 0 ||
        std::byteswap(getBe32(input.data() + 4)) != input.size() - 8) {
        return std::unexpected(corrupt);
    }
    WebPBitstreamFeatures features{};
    if (WebPGetFeatures(data, input.size(), &features) != VP8_STATUS_OK || features.has_animation) {
        return std::unexpected(corrupt);
    }
    auto bytes = ImageDecoder::pixelBytes({features.width, features.height});
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    // VP8L may keep several source-size intermediates. Lossy VP8 uses row
    // buffers, but a compressed alpha plane can also need VP8L scratch.
    const std::size_t planes = features.format == 2 ? 5 : features.has_alpha ? 2 : 1;
    return ImageInfo{Codec::Webp, 3 * mib + planes * *bytes};
}

Result<void> decodeWebp(std::span<const std::byte> input, DecodedImage& image, std::size_t bytes,
                         const os::CancellationToken* stop) {
    WebPDecoderConfig config{};
    if (!WebPInitDecoderConfig(&config)) {
        return std::unexpected(corrupt);
    }

    image.pixels.resize(bytes);
    config.options.use_scaling = 1;
    config.options.scaled_width = image.size.width;
    config.options.scaled_height = image.size.height;
    config.output.colorspace = MODE_rgbA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA = {reinterpret_cast<std::uint8_t*>(image.pixels.data()),
                            image.size.width * 4, bytes};
    const std::unique_ptr<WebPIDecoder, decltype(&WebPIDelete)> decoder{
        WebPIDecode(nullptr, 0, &config), WebPIDelete};
    if (!decoder) {
        return std::unexpected(corrupt);
    }
    // WebP exposes incremental input, with no row callback during scaled decode.
    auto status = VP8_STATUS_SUSPENDED;
    while (!input.empty() && status == VP8_STATUS_SUSPENDED) {
        if (stop && stop->stopRequested()) {
            return std::unexpected(cancelled);
        }
        const auto chunk = input.first(std::min(input.size(), std::size_t{16 * 1024}));
        status = WebPIAppend(decoder.get(), reinterpret_cast<const std::uint8_t*>(chunk.data()), chunk.size());
        input = input.subspan(chunk.size());
    }
    if (stop && stop->stopRequested()) {
        return std::unexpected(cancelled);
    }
    if (status != VP8_STATUS_OK) {
        return std::unexpected(corrupt);
    }
    return {};
}

Result<DecodedImage> decode(std::span<const std::byte> input, Codec codec, PhysicalSize target,
                            std::size_t bytes, const os::CancellationToken* stop) {
    if (stop && stop->stopRequested()) {
        return std::unexpected(cancelled);
    }
    DecodedImage image{target, {}};
    if (codec == Codec::Webp) {
        if (auto result = decodeWebp(input, image, bytes, stop); !result) {
            return std::unexpected(result.error());
        }
        return image;
    }
    struct Context {
        std::vector<std::byte>& pixels;
        std::size_t bytes;
        const os::CancellationToken* stop;
    } context{image.pixels, bytes, stop};
    const jgt_decode job{reinterpret_cast<const unsigned char*>(input.data()), input.size(),
        static_cast<unsigned>(target.width), static_cast<unsigned>(target.height),
        [](void* opaque) noexcept -> unsigned char* {
            auto& ctx = *static_cast<Context*>(opaque);
            try {
                ctx.pixels.resize(ctx.bytes);
                return reinterpret_cast<unsigned char*>(ctx.pixels.data());
            } catch (const std::bad_alloc&) {
                return nullptr;
            }
        }, [](void* opaque) -> int {
            const auto* token = static_cast<Context*>(opaque)->stop;
            return token && token->stopRequested();
        }, &context};
    const auto result = codec == Codec::Png ? jgt_decode_png(&job) : jgt_decode_jpeg(&job);
    if (result == JGT_DECODE_OK && !(stop && stop->stopRequested())) {
        return image;
    }
    if (result == JGT_DECODE_MEMORY) return std::unexpected(memoryRefused);
    return std::unexpected(result == JGT_DECODE_LIMIT ? limit :
        result == JGT_DECODE_CANCELLED || (stop && stop->stopRequested()) ? cancelled : corrupt);
}

Result<detail::ImageIdentity> identify(int fd, std::size_t limitBytes) {
    struct stat status {};
    if (::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0) {
        return fail(ErrorCode::IMG_001, "Image must be a nonempty regular file");
    }
    if (std::cmp_greater(status.st_size, limitBytes)) {
        return std::unexpected(limit);
    }
    return detail::ImageIdentity{status.st_dev, status.st_ino, status.st_mtim.tv_sec,
        status.st_mtim.tv_nsec, status.st_ctim.tv_sec, status.st_ctim.tv_nsec,
        static_cast<std::size_t>(status.st_size)};
}

} // namespace

Result<std::size_t> ImageDecoder::pixelBytes(PhysicalSize size) {
    if (size.width <= 0 || size.height <= 0 || size.width > sideLimit || size.height > sideLimit) {
        return std::unexpected(limit);
    }
    const auto width = static_cast<std::size_t>(size.width);
    const auto height = static_cast<std::size_t>(size.height);
    if (width > decodedLimit / 4 / height) {
        return std::unexpected(limit);
    }
    return width * height * 4;
}

Result<DecodedImage> ImageDecoder::decode(std::span<const std::byte> input, PhysicalSize target,
                                           const os::CancellationToken* stop) try {
    auto bytes = pixelBytes(target);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto info = inspect(input);
    if (!info) {
        return std::unexpected(info.error());
    }
    return engine::decode(input, info->codec, target, *bytes, stop);
} catch (const std::bad_alloc&) {
    return std::unexpected(memoryRefused);
}

Result<detail::ImageFile> detail::ImageFile::open(const std::filesystem::path& path, std::size_t limitBytes) {
    if (path.empty() || path.native().find('\0') != std::string::npos) {
        return std::unexpected(corrupt);
    }
    os::UniqueFd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (!fd) {
        return fail(ErrorCode::IMG_001, "Image file could not be opened", errno);
    }
    auto identity = identify(fd.get(), limitBytes);
    if (!identity) {
        return std::unexpected(identity.error());
    }
    return ImageFile{std::move(fd), *identity};
}

Result<std::vector<std::byte>> detail::ImageFile::read(const os::CancellationToken& stop) const try {
    if (stop.stopRequested()) {
        return std::unexpected(cancelled);
    }
    std::vector<std::byte> input(identity.bytes);
    std::size_t used = 0;
    while (used < input.size()) {
        if (stop.stopRequested()) {
            return std::unexpected(cancelled);
        }
        const auto count = ::read(fd.get(), input.data() + used, std::min(input.size() - used, std::size_t{65536}));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return fail(ErrorCode::IMG_001, "Image file changed or could not be read");
        }
        used += static_cast<std::size_t>(count);
    }
    auto after = identify(fd.get(), identity.bytes);
    if (!after || *after != identity) {
        return fail(ErrorCode::IMG_001, "Image file changed during read");
    }
    return input;
} catch (const std::bad_alloc&) {
    return std::unexpected(memoryRefused);
}

Result<ReservedImage> detail::ImageFile::decodeRaster(PhysicalSize target, const os::MemoryLedger& ledger,
    os::MemoryLedger::Reservation output, const os::CancellationToken& stop) const try {
    auto encoded = ledger.reserve(identity.bytes);
    if (!encoded) {
        return std::unexpected(encoded.error());
    }
    auto input = read(stop);
    if (!input) {
        return std::unexpected(input.error());
    }
    auto info = inspect(*input);
    if (!info) {
        return std::unexpected(info.error());
    }
    // WebPIAppend may copy the encoded stream as well as allocating decoder scratch.
    const auto scratchBytes = info->scratch + (info->codec == Codec::Webp ? 2 * identity.bytes : 0);
    auto scratch = ledger.reserve(scratchBytes);
    if (!scratch) {
        return std::unexpected(scratch.error());
    }
    auto image = engine::decode(*input, info->codec, target, output.bytes(), &stop);
    if (!image) {
        return std::unexpected(image.error());
    }
    return ReservedImage{std::move(output), std::move(*image)};
} catch (const std::bad_alloc&) {
    return std::unexpected(memoryRefused);
}

Result<ReservedImage> ImageDecoder::decodeReserved(std::span<const std::byte> input, PhysicalSize target,
    const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    auto bytes = pixelBytes(target);
    if (!bytes) return std::unexpected(bytes.error());
    auto info = inspect(input);
    if (!info) return std::unexpected(info.error());
    auto output = ledger.reserve(*bytes);
    if (!output) return std::unexpected(output.error());
    auto scratch = ledger.reserve(info->scratch + (info->codec == Codec::Webp ? 2 * input.size() : 0));
    if (!scratch) return std::unexpected(scratch.error());
    auto image = engine::decode(input, info->codec, target, *bytes, &stop);
    if (!image) return std::unexpected(image.error());
    return ReservedImage{std::move(*output), std::move(*image)};
}

Result<ReservedImage> ImageDecoder::load(os::UniqueFd fd, PhysicalSize target,
    const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    auto bytes = pixelBytes(target);
    if (!bytes) return std::unexpected(bytes.error());
    auto output = ledger.reserve(*bytes);
    if (!output) return std::unexpected(output.error());
    auto identity = identify(fd.get(), encodedLimit);
    if (!identity) return std::unexpected(identity.error());
    return detail::ImageFile{std::move(fd), *identity}.decodeRaster(target, ledger, std::move(*output), stop);
}

Result<ReservedImage> ImageDecoder::load(const std::filesystem::path& path, PhysicalSize target,
                                         const os::MemoryLedger& ledger, const os::CancellationToken& stop) {
    auto bytes = pixelBytes(target);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto output = ledger.reserve(*bytes);
    if (!output) {
        return std::unexpected(output.error());
    }
    auto file = detail::ImageFile::open(path, encodedLimit);
    if (!file) {
        return std::unexpected(file.error());
    }
    return file->decodeRaster(target, ledger, std::move(*output), stop);
}

static_assert(ImageDecoder::sideLimit == JGT_IMAGE_SIDE_LIMIT);
static_assert(ImageDecoder::decodedLimit == JGT_IMAGE_BYTES_LIMIT);

} // namespace jgt::engine
