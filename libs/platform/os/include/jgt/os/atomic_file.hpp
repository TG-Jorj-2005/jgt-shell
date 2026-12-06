#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include <jgt/core/result.hpp>
#include <jgt/core/time.hpp>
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
    // At the deadline a contended lock reports EWOULDBLOCK. Starting or acquiring after the
    // deadline reports ETIMEDOUT and leaves no lock held.
    static Result<FileLock> acquireAt(int directory, core::MonoTime deadline);

private:
    explicit FileLock(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

Result<ContentHash> hashContent(std::string_view contents);
// Pins a directory without following a symlink at its final component.
Result<UniqueFd> openStorageDirectory(const std::filesystem::path& directory);
Result<UniqueFd> openFileForRead(const std::filesystem::path& path);
Result<UniqueFd> openFileForReadAt(int directory, std::string_view name);
// Reads from offset zero without changing the descriptor's position. A deadline
// is checked between system calls and does not interrupt an in-flight call.
Result<std::string> readFileBounded(int fd, std::size_t maxBytes, std::optional<core::MonoTime> deadline = {});
Result<std::string> readFileBounded(const std::filesystem::path& path, std::size_t maxBytes,
                                    std::optional<core::MonoTime> deadline = {});
Result<std::string> readFileBoundedAt(int directory, std::string_view name, std::size_t maxBytes,
                                      std::optional<core::MonoTime> deadline = {});

// Replaces path with a private file. DurabilityUncertain means rename succeeded.
Result<void> atomicWrite(const std::filesystem::path& path, std::string_view contents);
Result<void> atomicWriteAt(int directory, std::string_view name, std::string_view contents);
// Requires a vacant name. Runs beforePublish while holding directory/.lock through publication.
// Checks cancelled after syncing the temporary file, just before publication.
Result<void> writeNewAt(int directory, const std::string& name, std::string_view contents,
                        core::MonoTime lockDeadline,
                        const std::function<Result<void>()>& beforePublish,
                        const std::function<bool()>& cancelled = {});

// Archive contents already read from path, or copy the regular file if no contents
// are supplied. An existing archive is preserved.
Result<void> archiveFile(const std::filesystem::path& path, std::string_view archiveName,
                         std::optional<std::string_view> contents = std::nullopt);

struct ArchivePolicy {
    // A longer source is archived as its first maxCopyBytes bytes under a "-truncated" name.
    std::size_t maxCopyBytes;
    // The newest archives of this file that are kept. Older ones are removed. Must be at least 1.
    std::size_t keep;
};

enum class ArchiveOutcome { Archived, Duplicate };

// Archives path as <name>.invalid-<stamp>, from contents already read or from a pinned file descriptor,
// reading at most maxCopyBytes from the source and comparing only an archive of the same size as the copy.
// The copy is skipped (Duplicate) when the newest archive already holds the same bytes with the
// same truncation. Afterwards the oldest of this file's own archives beyond policy.keep are
// removed; only regular files owned by the caller are considered or removed.
Result<ArchiveOutcome> archiveInvalid(const std::filesystem::path& path, std::string_view stamp,
                                      std::variant<std::string_view, int> source, ArchivePolicy policy);
Result<ArchiveOutcome> archiveInvalidAt(int directory, std::string_view name, std::string_view stamp,
                                       std::variant<std::string_view, int> source, ArchivePolicy policy);

// A null base expects a missing file. Holds directory/.lock during compare and write.
Result<void> writeIfBaseHashMatches(const std::filesystem::path& path, std::string_view contents,
                                   std::optional<ContentHash> base, std::size_t maxBaseBytes);

// The existing directory owns backup-<sequence> files and a separate .lock.
// If supplied, publish runs after the backup is durable and before old backups are pruned.
Result<void> rotateBackups(const std::filesystem::path& directory, std::string_view previousContents,
                           const std::function<Result<void>()>& publish = {});
Result<void> rotateBackupsAt(int directory, std::string_view previousContents,
                             const std::function<Result<void>()>& publish = {},
                             std::optional<core::MonoTime> lockDeadline = {});

} // namespace jgt::os
