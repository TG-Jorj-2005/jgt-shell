#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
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
    // Use this overload when surrounding operations already pin the directory.
    static Result<FileLock> acquireAt(int directory, bool wait);

private:
    explicit FileLock(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

Result<ContentHash> hashContent(std::string_view contents);
Result<std::string> readFileBounded(const std::filesystem::path& path, std::size_t maxBytes);
Result<std::string> readFileBoundedAt(int directory, std::string_view name, std::size_t maxBytes);

// Replaces path with a private file. DurabilityUncertain means rename succeeded.
Result<void> atomicWrite(const std::filesystem::path& path, std::string_view contents);

// Archive contents already read from path, or copy the regular file if no contents
// are supplied. An existing archive is preserved.
Result<void> archiveFile(const std::filesystem::path& path, std::string_view archiveName,
                         std::optional<std::string_view> contents = std::nullopt);

// A null base expects a missing file. Holds directory/.lock during compare and write.
Result<void> writeIfBaseHashMatches(const std::filesystem::path& path, std::string_view contents,
                                   std::optional<ContentHash> base, std::size_t maxBaseBytes);

// The existing directory owns backup-<sequence> files and a separate .lock.
// If supplied, publish runs after the backup is durable and before old backups are pruned.
Result<void> rotateBackups(const std::filesystem::path& directory, std::string_view previousContents,
                           const std::function<Result<void>()>& publish = {});

} // namespace jgt::os
