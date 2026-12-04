#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>

#include <jgt/core/result.hpp>
#include <jgt/os/unique_fd.hpp>

namespace jgt::os {

using ContentHash = std::array<unsigned char, 32>;

class FileLock {
public:
    // Takes an exclusive advisory lock on directory/.lock until destruction.
    // In nonblocking mode a contended lock reports EWOULDBLOCK in systemError.
    static Result<FileLock> acquire(const std::filesystem::path& directory, bool wait = true);

private:
    friend Result<void> writeIfBaseHashMatches(const std::filesystem::path&, std::string_view,
                                               std::optional<ContentHash>,
                                               std::size_t);
    friend Result<void> rotateBackups(const std::filesystem::path&, std::string_view);
    static Result<FileLock> acquireAt(int directory, bool wait);
    explicit FileLock(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

Result<ContentHash> hashContent(std::string_view contents);
Result<std::string> readFileBounded(const std::filesystem::path& path, std::size_t maxBytes);

// Replaces path with a private file. DurabilityUncertain means rename succeeded.
Result<void> atomicWrite(const std::filesystem::path& path, std::string_view contents);

// A null base expects a missing file. Holds directory/.lock during compare and write.
Result<void> writeIfBaseHashMatches(const std::filesystem::path& path, std::string_view contents,
                                   std::optional<ContentHash> base, std::size_t maxBaseBytes);

// Call after commit with the preceding contents. The existing backup directory owns
// backup-<sequence> files and a separate .lock. Retains the five newest snapshots.
Result<void> rotateBackups(const std::filesystem::path& directory, std::string_view previousContents);

} // namespace jgt::os
