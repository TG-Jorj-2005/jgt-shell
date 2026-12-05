#include <jgt/os/atomic_file.hpp>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <sys/file.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace jgt::os {
namespace {

namespace fs = std::filesystem;
using enum ErrorOutcome;

std::unexpected<Error> storageError(std::string_view message, std::optional<int> error = {},
                                    ErrorOutcome outcome = NotApplied) noexcept {
    return fail(ErrorCode::CONFIG_002, message, error, outcome);
}

Result<UniqueFd> openDirectory(const fs::path& directory) {
    if (directory.native().find('\0') != std::string::npos) {
        return storageError("Invalid storage directory");
    }
    UniqueFd fd(::open(directory.empty() ? "." : directory.c_str(),
                       O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd) {
        return storageError("Could not open storage directory", errno);
    }
    return fd;
}

Result<void> checkWritableDirectory(int fd) {
    struct stat status {};
    if (::fstat(fd, &status) != 0) {
        return storageError("Could not inspect storage directory", errno);
    }
    if (!S_ISDIR(status.st_mode) || status.st_uid != ::geteuid() || (status.st_mode & 0022) != 0) {
        return storageError("Storage directory ownership or permissions are unsafe");
    }
    return {};
}

struct FileLocation {
    UniqueFd directory;
    std::string name;
};

bool validStorageName(std::string_view name) {
    return !name.empty() && name != "." && name != ".." && name != ".lock" &&
        !name.starts_with(".jgt-tmp-") && name.find_first_of(std::string_view("/\0", 2)) == name.npos;
}

Result<FileLocation> locate(const fs::path& path) {
    auto name = path.filename().native();
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    auto directory = openDirectory(path.parent_path());
    if (!directory) {
        return std::unexpected(directory.error());
    }
    return FileLocation{std::move(*directory), std::move(name)};
}

Result<void> sync(int fd, std::string_view message, ErrorOutcome outcome) {
    while (::fsync(fd) < 0) {
        if (errno != EINTR) {
            return storageError(message, errno, outcome);
        }
    }
    return {};
}

Result<UniqueFd> openAt(int dir, const char* name) {
    UniqueFd fd(::openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!fd) {
        return storageError("Could not open storage file", errno);
    }
    return fd;
}

Result<std::string> readBounded(int fd, std::size_t limit) {
    struct stat status {};
    if (::fstat(fd, &status) < 0) {
        return storageError("Could not inspect storage file", errno);
    }
    if (!S_ISREG(status.st_mode)) {
        return storageError("Storage file is not regular");
    }
    if (std::cmp_greater(status.st_size, limit)) {
        return storageError("Storage file exceeds size limit", EFBIG);
    }
    std::string contents;
    std::array<char, 8192> buffer;
    for (;;) {
        const auto remaining = limit - contents.size();
        const auto count = ::pread(fd, buffer.data(),
                                   remaining < buffer.size() ? remaining + 1 : buffer.size(),
                                   static_cast<off_t>(contents.size()));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return storageError("Could not read storage file", errno);
        }
        if (count == 0) {
            return contents;
        }
        if (std::cmp_greater(count, remaining)) {
            return storageError("Storage file exceeds size limit", EFBIG);
        }
        contents.append(buffer.data(), static_cast<std::size_t>(count));
    }
}

Result<std::string> readAt(int dir, const char* name, std::size_t limit) {
    const auto fd = openAt(dir, name);
    return fd ? readBounded(fd->get(), limit) : Result<std::string>(std::unexpected(fd.error()));
}

class PendingFile {
public:
    explicit PendingFile(int directory) : directory_(directory) {}

    ~PendingFile() {
        if (pending_) {
            ::unlinkat(directory_, name_.data(), 0);
        }
    }

    Result<UniqueFd> create() {
        constexpr std::string_view prefix = ".jgt-tmp-";
        constexpr std::string_view hex = "0123456789abcdef";
        std::ranges::copy(prefix, name_.begin());
        for (int attempt = 0; attempt < 8; ++attempt) {
            std::array<unsigned char, 16> random{};
            if (::RAND_bytes(random.data(), static_cast<int>(random.size())) != 1) {
                return storageError("Could not generate temporary filename");
            }
            auto offset = prefix.size();
            for (const auto byte : random) {
                name_[offset++] = hex[byte >> 4];
                name_[offset++] = hex[byte & 15];
            }
            UniqueFd fd(::openat(directory_, name_.data(),
                                 O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL, 0600));
            if (fd) {
                pending_ = true;
                return fd;
            }
            if (errno != EEXIST) {
                return storageError("Could not create temporary storage file", errno);
            }
        }
        return storageError("Could not find an unused temporary filename", EEXIST);
    }

    Result<void> replace(const char* target, unsigned flags = 0) {
        if (::renameat2(directory_, name_.data(), directory_, target, flags) < 0) {
            return storageError("Could not replace storage file", errno);
        }
        pending_ = false;
        return sync(directory_, "Could not sync storage directory after rename", DurabilityUncertain);
    }

private:
    int directory_;
    std::array<char, 42> name_{};
    bool pending_ = false;
};

Result<void> publish(PendingFile& pending, UniqueFd& file, const char* name, unsigned flags = 0) {
    if (auto synced = sync(file.get(), "Could not sync temporary storage file", NotApplied);
        !synced) {
        return synced;
    }
    if (::close(file.release()) < 0) {
        return storageError("Could not close temporary storage file", errno);
    }
    return pending.replace(name, flags);
}

struct FileIdentity {
    dev_t device;
    ino_t inode;
};

Result<void> writeAt(int directory, const char* name, std::string_view contents,
                     unsigned flags = 0, FileIdentity* identity = nullptr) {
    PendingFile pending(directory);
    auto file = pending.create();
    if (!file) {
        return std::unexpected(file.error());
    }
    while (!contents.empty()) {
        const auto chunk = std::min(contents.size(), std::size_t{1024 * 1024});
        const auto count = ::write(file->get(), contents.data(), chunk);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return storageError("Could not write temporary storage file", count < 0 ? errno : EIO);
        }
        contents.remove_prefix(static_cast<std::size_t>(count));
    }
    if (identity) {
        struct stat status {};
        if (::fstat(file->get(), &status) < 0) {
            return storageError("Could not inspect temporary storage file", errno);
        }
        *identity = {status.st_dev, status.st_ino};
    }
    return publish(pending, *file, name, flags);
}

constexpr std::string_view truncatedSuffix = "-truncated";

bool validArchiveStamp(std::string_view stamp) noexcept {
    if (stamp.size() < 18 || stamp[8] != 'T' || stamp[15] != 'Z' || stamp[16] != '-') {
        return false;
    }
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    return std::ranges::all_of(stamp.substr(0, 8), digit) &&
           std::ranges::all_of(stamp.substr(9, 6), digit) &&
           std::ranges::all_of(stamp.substr(17), digit);
}

bool isArchiveName(std::string_view name, std::string_view prefix) noexcept {
    if (!name.starts_with(prefix)) {
        return false;
    }
    name.remove_prefix(prefix.size());
    if (name.ends_with(truncatedSuffix)) {
        name.remove_suffix(truncatedSuffix.size());
    }
    return validArchiveStamp(name);
}

constexpr std::string_view backupPrefix = "backup-";

std::uint64_t backupSequence(std::string_view name) noexcept {
    if (!name.starts_with(backupPrefix)) {
        return 0;
    }
    const auto digits = name.substr(backupPrefix.size());
    if (digits.empty() || digits.front() == '0') {
        return 0;
    }
    std::uint64_t sequence = 0;
    const auto end = digits.data() + digits.size();
    const auto parsed = std::from_chars(digits.data(), end, sequence);
    return parsed.ec == std::errc{} && parsed.ptr == end ? sequence : 0;
}

std::string backupName(std::uint64_t sequence) {
    return std::string(backupPrefix) + std::to_string(sequence);
}

struct CloseDir {
    void operator()(DIR* stream) const noexcept { ::closedir(stream); }
};

} // namespace

Result<FileLock> FileLock::acquire(const fs::path& directory, bool wait) {
    auto fd = openDirectory(directory);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    return acquireAt(fd->get(), wait);
}

Result<FileLock> FileLock::acquireAt(int directory, bool wait) {
    if (auto checked = checkWritableDirectory(directory); !checked) {
        return std::unexpected(checked.error());
    }
    UniqueFd fd(::openat(directory, ".lock", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK,
                         0600));
    if (!fd) {
        return storageError("Could not open storage lock", errno);
    }
    struct stat status {};
    if (::fstat(fd.get(), &status) < 0) {
        return storageError("Could not inspect storage lock", errno);
    }
    if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() ||
        (status.st_mode & 0077) != 0 || status.st_nlink != 1) {
        return storageError("Storage lock ownership or permissions are unsafe");
    }
    while (::flock(fd.get(), LOCK_EX | (wait ? 0 : LOCK_NB)) < 0) {
        if (errno != EINTR) {
            return storageError("Could not acquire storage lock", errno);
        }
    }
    return FileLock(std::move(fd));
}

Result<ContentHash> hashContent(std::string_view contents) {
    ContentHash hash{};
    unsigned size = 0;
    if (::EVP_Digest(contents.data(), contents.size(), hash.data(), &size, ::EVP_sha256(), nullptr)
            != 1 || size != hash.size()) {
        return storageError("Could not hash storage contents");
    }
    return hash;
}

Result<UniqueFd> openFileForRead(const fs::path& path) try {
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    return openAt(file->directory.get(), file->name.c_str());
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage path");
}

Result<std::string> readFileBounded(const fs::path& path, std::size_t maxBytes) {
    const auto fd = openFileForRead(path);
    return fd ? readFileBounded(fd->get(), maxBytes) : Result<std::string>(std::unexpected(fd.error()));
}

Result<std::string> readFileBounded(int fd, std::size_t maxBytes) try {
    return readBounded(fd, maxBytes);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate bounded storage read");
} catch (const std::length_error&) {
    return storageError("Storage file exceeds string capacity", EFBIG);
}

Result<std::string> readFileBoundedAt(int directory, std::string_view name, std::size_t maxBytes) try {
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    return readAt(directory, std::string(name).c_str(), maxBytes);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate bounded storage read");
} catch (const std::length_error&) {
    return storageError("Storage file exceeds string capacity", EFBIG);
}

Result<void> atomicWrite(const fs::path& path, std::string_view contents) try {
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto dir = file->directory.get();
    if (auto checked = checkWritableDirectory(dir); !checked) {
        return checked;
    }
    return writeAt(dir, file->name.c_str(), contents);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage path");
}

Result<void> archiveFile(const fs::path& path, std::string_view archiveName,
                         std::optional<std::string_view> contents) try {
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    if (!archiveName.starts_with(file->name + ".invalid-") ||
        !validStorageName(archiveName)) {
        return storageError("Invalid archive filename");
    }
    const auto dir = file->directory.get();
    if (auto checked = checkWritableDirectory(dir); !checked) {
        return checked;
    }
    const std::string name(archiveName);
    if (contents) {
        return writeAt(dir, name.c_str(), *contents, RENAME_NOREPLACE);
    }
    UniqueFd source(::openat(dir, file->name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    struct stat status {};
    if (!source || ::fstat(source.get(), &status) != 0) {
        return storageError("Could not open archive source", errno);
    }
    if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() || status.st_size < 0) {
        return storageError("Archive source is unsafe");
    }
    PendingFile pending(dir);
    auto target = pending.create();
    if (!target) {
        return std::unexpected(target.error());
    }
    off_t remaining = status.st_size;
    while (remaining > 0) {
        const auto count = ::sendfile(target->get(), source.get(), nullptr,
                                      static_cast<std::size_t>(std::min<off_t>(remaining, 1024 * 1024)));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return storageError("Could not copy archive source", count < 0 ? errno : EIO);
        }
        remaining -= count;
    }
    return publish(pending, *target, name.c_str(), RENAME_NOREPLACE);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate archive path");
}

Result<ArchiveOutcome> archiveInvalid(const fs::path& path, std::string_view stamp,
                                      std::variant<std::string_view, int> source, ArchivePolicy policy) try {
    if (policy.keep == 0) {
        return storageError("Archive retention must keep at least one archive");
    }
    if (!validArchiveStamp(stamp)) {
        return storageError("Invalid archive filename");
    }
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto dir = file->directory.get();
    if (auto checked = checkWritableDirectory(dir); !checked) {
        return std::unexpected(checked.error());
    }
    const auto prefix = file->name + ".invalid-";

    // Read at most maxCopyBytes of the source: a huge or growing file costs bounded time and space.
    std::string bytes;
    bool truncated = false;
    if (const auto* contents = std::get_if<std::string_view>(&source)) {
        truncated = contents->size() > policy.maxCopyBytes;
        bytes.assign(contents->substr(0, policy.maxCopyBytes));
    } else {
        const auto fd = std::get<int>(source);
        struct stat status {};
        if (::fstat(fd, &status) != 0) {
            return storageError("Could not inspect archive source", errno);
        }
        if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() || status.st_size < 0) {
            return storageError("Archive source is unsafe");
        }
        truncated = std::cmp_greater(status.st_size, policy.maxCopyBytes);
        bytes.resize(std::min(static_cast<std::size_t>(status.st_size), policy.maxCopyBytes));
        std::size_t filled = 0;
        while (filled < bytes.size()) {
            const auto count = ::pread(fd, bytes.data() + filled, bytes.size() - filled,
                                       static_cast<off_t>(filled));
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count < 0) {
                return storageError("Could not read archive source", errno);
            }
            if (count == 0) {
                break; // The file shrank after fstat: archive what was read.
            }
            filled += static_cast<std::size_t>(count);
        }
        bytes.resize(filled);
    }

    // Sort this file's UTC-stamped archives by name. Ignore symlinks, other users' files and special files.
    struct Archive {
        std::string name;
        FileIdentity identity{};
    };
    std::vector<Archive> archives;
    {
        UniqueFd listing(::dup(dir));
        if (!listing) {
            return storageError("Could not list archive directory", errno);
        }
        std::unique_ptr<DIR, CloseDir> stream(::fdopendir(listing.get()));
        if (!stream) {
            return storageError("Could not list archive directory", errno);
        }
        listing.release();
        for (;;) {
            errno = 0;
            const auto* entry = ::readdir(stream.get());
            if (!entry) {
                if (errno != 0) {
                    return storageError("Could not read archive directory", errno);
                }
                break;
            }
            const std::string_view name(entry->d_name);
            if (!isArchiveName(name, prefix)) {
                continue;
            }
            struct stat status {};
            if (::fstatat(dir, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISREG(status.st_mode) && status.st_uid == ::geteuid()) {
                archives.push_back({std::string(name), {status.st_dev, status.st_ino}});
            }
        }
    }
    std::ranges::sort(archives, {}, &Archive::name);

    auto outcome = ArchiveOutcome::Archived;
    if (!archives.empty() && archives.back().name.ends_with(truncatedSuffix) == truncated) {
        const auto newest = readAt(dir, archives.back().name.c_str(), policy.maxCopyBytes);
        if (newest && *newest == bytes) {
            outcome = ArchiveOutcome::Duplicate;
        }
    }
    if (outcome == ArchiveOutcome::Archived) {
        auto name = prefix + std::string(stamp);
        if (truncated) {
            name += truncatedSuffix;
        }
        archives.reserve(archives.size() + 1);
        auto entry = std::ranges::lower_bound(archives, name, {}, &Archive::name);
        if (entry == archives.end() || entry->name != name) {
            entry = archives.insert(entry, Archive{std::move(name)});
        }
        if (auto written = writeAt(dir, entry->name.c_str(), bytes, RENAME_NOREPLACE,
                                   &entry->identity); !written) {
            return std::unexpected(written.error());
        }
    }

    // After publication, pruning uses only the existing records and filesystem calls.
    if (archives.size() <= policy.keep) {
        return outcome;
    }
    for (std::size_t index = 0; index + policy.keep < archives.size(); ++index) {
        const auto& archive = archives[index];
        struct stat status {};
        if (::fstatat(dir, archive.name.c_str(), &status, AT_SYMLINK_NOFOLLOW) < 0) {
            if (errno == ENOENT) {
                continue;
            }
            return storageError("Could not inspect archive before pruning", errno, DurabilityUncertain);
        }
        if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() ||
            status.st_dev != archive.identity.device || status.st_ino != archive.identity.inode) {
            continue;
        }
        if (::unlinkat(dir, archive.name.c_str(), 0) < 0 && errno != ENOENT) {
            return storageError("Archive was written but pruning failed", errno, DurabilityUncertain);
        }
    }
    if (auto synced = sync(dir, "Could not sync archive pruning", DurabilityUncertain); !synced) {
        return std::unexpected(synced.error());
    }
    return outcome;
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate archive state");
} catch (const std::length_error&) {
    return storageError("Could not allocate archive state");
}

Result<void> writeIfBaseHashMatches(const fs::path& path, std::string_view contents,
                                   std::optional<ContentHash> base, std::size_t maxBaseBytes) try {
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto dir = file->directory.get();
    const auto lock = FileLock::acquireAt(dir, true);
    if (!lock) {
        return std::unexpected(lock.error());
    }

    const auto current = readAt(dir, file->name.c_str(), maxBaseBytes);
    std::optional<ContentHash> actual;
    if (current) {
        const auto hash = hashContent(*current);
        if (!hash) {
            return std::unexpected(hash.error());
        }
        actual = *hash;
    } else if (current.error().systemError != ENOENT) {
        return std::unexpected(current.error());
    }
    if (actual != base) {
        return fail(ErrorCode::CONFIG_004, "Storage revision changed", {}, NotApplied);
    }
    return writeAt(dir, file->name.c_str(), contents);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage revision check");
} catch (const std::length_error&) {
    return storageError("Storage file exceeds string capacity", EFBIG);
}

Result<void> rotateBackups(const fs::path& directory, std::string_view previousContents,
                           const std::function<Result<void>()>& publish) try {
    auto fd = openDirectory(directory);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    auto lock = FileLock::acquireAt(fd->get(), true);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    std::unique_ptr<DIR, CloseDir> stream(::fdopendir(fd->get()));
    if (!stream) {
        return storageError("Could not list backup directory", errno);
    }
    const int dir = fd->release();
    // Find the four largest previous revisions with fixed-size storage. Prune only
    // after the newest snapshot is durable, so a failed write preserves all history.
    std::array<std::uint64_t, 4> newest{};
    for (;;) {
        errno = 0;
        const auto* entry = ::readdir(stream.get());
        if (!entry) {
            if (errno != 0) {
                return storageError("Could not read backup directory", errno);
            }
            break;
        }
        const auto sequence = backupSequence(entry->d_name);
        if (sequence == 0) {
            continue;
        }
        struct stat status {};
        if (::fstatat(dir, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) < 0) {
            return storageError("Could not inspect backup", errno);
        }
        if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() ||
            (status.st_mode & 0077) != 0) {
            return storageError("Backup ownership or permissions are unsafe");
        }
        const auto oldestKept = std::ranges::min_element(newest);
        *oldestKept = std::max(*oldestKept, sequence);
    }
    const auto latest = std::ranges::max(newest);
    if (latest == std::numeric_limits<std::uint64_t>::max()) {
        return storageError("Backup sequence is exhausted");
    }
    const auto backup = backupName(latest + 1);
    if (auto written = writeAt(dir, backup.c_str(), previousContents); !written) {
        if (publish) {
            written.error().outcome = NotApplied;
        }
        return written;
    }
    if (publish) {
        auto committed = publish();
        if (!committed) {
            if (committed.error().outcome == NotApplied) {
                if (::unlinkat(dir, backup.c_str(), 0) != 0) {
                    return storageError("Could not discard uncommitted backup", errno);
                }
                if (auto synced = sync(dir, "Could not sync backup rollback", NotApplied); !synced) {
                    return synced;
                }
            }
            return committed;
        }
    }

    const auto cutoff = std::ranges::min(newest);
    if (cutoff == 0) {
        return {};
    }
    ::rewinddir(stream.get());
    for (;;) {
        errno = 0;
        const auto* entry = ::readdir(stream.get());
        if (!entry) {
            if (errno != 0) {
                return storageError("Backup was written but listing for pruning failed", errno,
                                    DurabilityUncertain);
            }
            break;
        }
        const auto sequence = backupSequence(entry->d_name);
        if (sequence != 0 && sequence < cutoff &&
            ::unlinkat(dir, entry->d_name, 0) < 0 && errno != ENOENT) {
            return storageError("Backup was written but pruning failed", errno, DurabilityUncertain);
        }
    }
    return sync(dir, "Could not sync backup pruning", DurabilityUncertain);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate backup rotation state");
}

} // namespace jgt::os
