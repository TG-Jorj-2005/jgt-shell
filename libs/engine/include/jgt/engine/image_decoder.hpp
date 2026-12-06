#pragma once

#include <filesystem>
#include <span>
#include <vector>

#include <jgt/engine/geometry.hpp>
#include <jgt/os/worker_pool.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::engine {

struct DecodedImage {
    PhysicalSize size;
    std::vector<std::byte> pixels; // Tightly packed, top-down premultiplied RGBA8.
};

struct ReservedImage {
    // The reservation outlives the pixel storage.
    os::MemoryLedger::Reservation reservation;
    DecodedImage image;
};

class ImageDecoder {
public:
    static constexpr std::size_t encodedLimit = 16 * 1024 * 1024;
    static constexpr std::size_t decodedLimit = 64 * 1024 * 1024;
    static constexpr int sideLimit = 8192;

    static Result<std::size_t> pixelBytes(PhysicalSize);
    static Result<DecodedImage> decode(std::span<const std::byte>, PhysicalSize,
                                       const os::CancellationToken* = nullptr);
    static Result<ReservedImage> decodeReserved(std::span<const std::byte>, PhysicalSize,
        const os::MemoryLedger&, const os::CancellationToken&);
    // For worker callers. Holds output bytes against the ledger until the result is consumed.
    static Result<ReservedImage> load(const std::filesystem::path&, PhysicalSize,
                                      const os::MemoryLedger&, const os::CancellationToken&);
    static Result<ReservedImage> load(os::UniqueFd, PhysicalSize, const os::MemoryLedger&,
                                      const os::CancellationToken&);
};

} // namespace jgt::engine
