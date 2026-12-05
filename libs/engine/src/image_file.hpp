#pragma once

#include <sys/stat.h>

#include <jgt/engine/image_decoder.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::engine::detail {

struct ImageIdentity {
    dev_t device;
    ino_t inode;
    std::int64_t modifiedSeconds;
    long modifiedNanos;
    std::int64_t changedSeconds;
    long changedNanos;
    std::size_t bytes;

    bool operator==(const ImageIdentity&) const = default;
};

struct ImageFile {
    os::UniqueFd fd;
    ImageIdentity identity;
    static Result<ImageFile> open(const std::filesystem::path&, std::size_t limit);
    Result<ReservedImage> decodeRaster(PhysicalSize, const os::MemoryLedger&,
                                        os::MemoryLedger::Reservation,
                                        const os::CancellationToken&) const;
    Result<std::vector<std::byte>> read(const os::CancellationToken&) const;
};

} // namespace jgt::engine::detail
