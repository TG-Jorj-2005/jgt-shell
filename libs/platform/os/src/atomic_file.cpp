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
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <sys/file.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace jgt::os {
namespace {

namespace fs = std::filesystem;
using enum ErrorOutcome;

constexpr std::string_view temporaryPrefix = ".jgt-tmp-";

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
        !name.starts_with(temporaryPrefix) && name.find_first_of(std::string_view("/\0", 2)) == name.npos;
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

// Returns the current size of a regular file that fits the limit.
Result<std::size_t> checkReadSize(int fd, std::size_t limit) {
    struct stat status {};
    if (::fstat(fd, &status) < 0) {
        return storageError("Could not inspect storage file", errno);
    }
    if (!S_ISREG(status.st_mode)) {
        return storageError("Storage file is not regular");
    }
    if (status.st_size < 0 || std::cmp_greater(status.st_size, limit)) {
        return storageError("Storage file exceeds size limit", EFBIG);
    }
    return static_cast<std::size_t>(status.st_size);
}

Result<std::string> readBounded(int fd, std::size_t limit, std::optional<core::MonoTime> deadline) {
    const auto size = checkReadSize(fd, limit);
    if (!size) {
        return std::unexpected(size.error());
    }
    std::string contents;
    // Callers reserve memory for the file size; growing by doubling could hold twice that.
    contents.reserve(*size);
    std::array<char, 8192> buffer;
    for (;;) {
        if (deadline && core::MonoClock::now() >= *deadline) {
            return storageError("Storage read exceeded its deadline", ETIMEDOUT);
        }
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
            if (deadline && core::MonoClock::now() >= *deadline) {
                return storageError("Storage read exceeded its deadline", ETIMEDOUT);
            }
            return contents;
        }
        if (std::cmp_greater(count, remaining)) {
            return storageError("Storage file exceeds size limit", EFBIG);
        }
        contents.append(buffer.data(), static_cast<std::size_t>(count));
    }
}

Result<std::string> readAt(int dir, const char* name, std::size_t limit,
                           std::optional<core::MonoTime> deadline) {
    const auto fd = openAt(dir, name);
    return fd ? readBounded(fd->get(), limit, deadline) : Result<std::string>(std::unexpected(fd.error()));
}

bool matchesArchiveAt(int dir, const char* name, std::string_view bytes) {
    struct stat status {};
    if (::fstatat(dir, name, &status, AT_SYMLINK_NOFOLLOW) < 0 || !S_ISREG(status.st_mode) ||
        status.st_uid != ::geteuid() || !std::cmp_equal(status.st_size, bytes.size())) {
        return false;
    }
    const auto fd = openAt(dir, name);
    if (!fd || checkReadSize(fd->get(), bytes.size()) != bytes.size()) {
        return false;
    }
    std::array<char, 8192> buffer;
    for (std::size_t offset = 0; offset < bytes.size();) {
        const auto count = ::pread(fd->get(), buffer.data(), std::min(buffer.size(), bytes.size() - offset),
                                   static_cast<off_t>(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        const auto length = static_cast<std::size_t>(count);
        if (std::string_view(buffer.data(), length) != bytes.substr(offset, length)) return false;
        offset += length;
    }
    return checkReadSize(fd->get(), bytes.size()) == bytes.size();
}

Result<ContentHash> hashAt(int dir, const char* name, std::size_t limit) {
    const auto fd = openAt(dir, name);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    if (auto checked = checkReadSize(fd->get(), limit); !checked) {
        return std::unexpected(checked.error());
    }
    const std::unique_ptr<EVP_MD_CTX, decltype(&::EVP_MD_CTX_free)> digest(
        ::EVP_MD_CTX_new(), ::EVP_MD_CTX_free);
    if (!digest || ::EVP_DigestInit_ex(digest.get(), ::EVP_sha256(), nullptr) != 1) {
        return storageError("Could not initialize storage hash");
    }

    std::array<char, 64 * 1024> buffer;
    for (auto remaining = limit;;) {
        const auto count = ::read(fd->get(), buffer.data(),
                                  remaining < buffer.size() ? remaining + 1 : buffer.size());
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return storageError("Could not read storage file", errno);
        if (count == 0) break;
        if (std::cmp_greater(count, remaining)) {
            return storageError("Storage file exceeds size limit", EFBIG);
        }
        const auto bytes = static_cast<std::size_t>(count);
        if (::EVP_DigestUpdate(digest.get(), buffer.data(), bytes) != 1) {
            return storageError("Could not hash storage contents");
        }
        remaining -= bytes;
    }

    ContentHash hash{};
    unsigned size = 0;
    if (::EVP_DigestFinal_ex(digest.get(), hash.data(), &size) != 1 || size != hash.size()) {
        return storageError("Could not finalize storage hash");
    }
    return hash;
}

void pruneTemporaryFiles(int directory);

class PendingFile {
public:
    explicit PendingFile(int directory) : directory_(directory) {}

    ~PendingFile() {
        if (pending_) {
            ::unlinkat(directory_, name_.data(), 0);
        }
    }

    Result<UniqueFd> create() {
        UniqueFd file(::openat(directory_, ".", O_WRONLY | O_CLOEXEC | O_TMPFILE, 0600));
        if (file) return file;
        const auto openError = errno;
        if (openError != EOPNOTSUPP && openError != EISDIR && openError != EINVAL) {
            return storageError("Could not create anonymous storage file", openError);
        }
        const auto named = useName([&](const char* name) {
            file = UniqueFd(::openat(directory_, name, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL, 0600));
            return static_cast<bool>(file);
        }, "Could not create temporary storage file");
        if (!named) return std::unexpected(named.error());
        return file;
    }

    Result<void> replace(UniqueFd& file, const char* target, unsigned flags,
                         const std::function<bool()>& cancelled) {
        if (cancelled && cancelled()) {
            return fail(ErrorCode::CORE_003, "Storage write cancelled", {}, NotApplied);
        }
        if (!pending_) {
            std::array<char, 32> source{};
            std::snprintf(source.data(), source.size(), "/proc/self/fd/%d", file.get());
            const auto named = useName([&](const char* name) {
                return ::linkat(AT_FDCWD, source.data(), directory_, name, AT_SYMLINK_FOLLOW) == 0;
            }, "Could not link anonymous storage file");
            if (!named) return named;
        }
        if (::close(file.release()) < 0) {
            return storageError("Could not close temporary storage file", errno);
        }
        if (::renameat2(directory_, name_.data(), directory_, target, flags) == 0) {
            pending_ = false;
            return finish("Could not sync storage directory after rename");
        }
        const auto renameError = errno;
        if (flags != RENAME_NOREPLACE || (renameError != EINVAL && renameError != ENOSYS)) {
            return storageError("Could not replace storage file", renameError);
        }
        if (cancelled && cancelled()) {
            return fail(ErrorCode::CORE_003, "Storage write cancelled", {}, NotApplied);
        }
        if (::linkat(directory_, name_.data(), directory_, target, 0) < 0) {
            return storageError("Could not link storage file", errno);
        }
        const auto unlinkError = ::unlinkat(directory_, name_.data(), 0) < 0 ? errno : 0;
        pending_ = unlinkError != 0 && unlinkError != ENOENT;
        if (pending_) {
            (void)sync(directory_, "Could not sync storage directory after link", DurabilityUncertain);
            return storageError("Could not remove temporary storage file after link", unlinkError, DurabilityUncertain);
        }
        return finish("Could not sync storage directory after link");
    }

private:
    template <class Create>
    Result<void> useName(Create create, std::string_view error) {
        constexpr std::string_view hex = "0123456789abcdef";
        std::ranges::copy(temporaryPrefix, name_.begin());
        for (int attempt = 0; attempt < 8; ++attempt) {
            std::array<unsigned char, 16> random{};
            if (::RAND_bytes(random.data(), static_cast<int>(random.size())) != 1) {
                return storageError("Could not generate temporary filename");
            }
            auto offset = temporaryPrefix.size();
            for (const auto byte : random) {
                name_[offset++] = hex[byte >> 4];
                name_[offset++] = hex[byte & 15];
            }
            if (create(name_.data())) {
                pending_ = true;
                return {};
            }
            if (errno != EEXIST) {
                return storageError(error, errno);
            }
        }
        return storageError("Could not find an unused temporary filename", EEXIST);
    }

    Result<void> finish(std::string_view message) {
        const auto synced = sync(directory_, message, DurabilityUncertain);
        if (synced) pruneTemporaryFiles(directory_);
        return synced;
    }

    int directory_;
    std::array<char, 42> name_{};
    bool pending_ = false;
};

Result<void> publish(PendingFile& pending, UniqueFd& file, const char* name, unsigned flags,
                     const std::function<bool()>& cancelled = {}) {
    if (auto synced = sync(file.get(), "Could not sync temporary storage file", NotApplied);
        !synced) {
        return synced;
    }
    return pending.replace(file, name, flags, cancelled);
}

Result<void> writeAt(int directory, const char* name, std::string_view contents,
                     unsigned flags = 0, const std::function<bool()>& cancelled = {}) {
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
    return publish(pending, *file, name, flags, cancelled);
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

constexpr std::size_t directoryScanLimit = 4096;

template <class Visit>
Result<void> scanDirectory(int dir, Visit visit, ErrorOutcome outcome = NotApplied) {
    UniqueFd listing(::openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!listing) {
        return storageError("Could not list storage directory", errno, outcome);
    }
    std::unique_ptr<DIR, CloseDir> stream(::fdopendir(listing.get()));
    if (!stream) {
        return storageError("Could not list storage directory", errno, outcome);
    }
    listing.release();
    for (std::size_t count = 0;; ++count) {
        errno = 0;
        const auto* entry = ::readdir(stream.get());
        if (!entry) {
            if (errno != 0) return storageError("Could not read storage directory", errno, outcome);
            return {};
        }
        if (count == directoryScanLimit) {
            return storageError("Storage directory scan budget exhausted", EOVERFLOW, outcome);
        }
        if (auto visited = visit(*entry); !visited) return visited;
    }
}

template <class Match>
Result<void> pruneDirectory(int dir, Match match, std::optional<timespec> cutoff = {}) {
    bool removed = false;
    const auto pruned = scanDirectory(dir, [&](const dirent& entry) -> Result<void> {
        if (!match(entry.d_name)) return {};
        struct stat status {};
        if (::fstatat(dir, entry.d_name, &status, AT_SYMLINK_NOFOLLOW) < 0) {
            if (errno == ENOENT) return {};
            return storageError("Could not inspect storage file before pruning", errno, DurabilityUncertain);
        }
        if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid()) return {};
        if (cutoff && std::pair(status.st_mtim.tv_sec, status.st_mtim.tv_nsec) >
                          std::pair(cutoff->tv_sec, cutoff->tv_nsec)) return {};
        if (::unlinkat(dir, entry.d_name, 0) == 0) {
            removed = true;
        } else if (errno != ENOENT) {
            return storageError("Could not prune storage file", errno, DurabilityUncertain);
        }
        return {};
    }, DurabilityUncertain);
    // Leave entries beyond the scan budget for a later publication or rotation.
    if (!pruned && pruned.error().systemError != EOVERFLOW) return pruned;
    if (cutoff && !removed) return {};
    return sync(dir, "Could not sync storage pruning", DurabilityUncertain);
}

void pruneTemporaryFiles(int directory) {
    timespec cutoff{};
    if (::clock_gettime(CLOCK_REALTIME, &cutoff) != 0) return;
    cutoff.tv_sec -= std::chrono::seconds(std::chrono::minutes(10)).count();
    // Publication is already durable. Retry cleanup after a later publication if necessary.
    (void)pruneDirectory(directory, [](std::string_view name) {
        return name.starts_with(temporaryPrefix);
    }, cutoff);
}

} // namespace

Result<UniqueFd> openStorageDirectory(const fs::path& directory) { return openDirectory(directory); }

Result<FileLock> FileLock::acquire(const fs::path& directory, bool wait) {
    auto fd = openDirectory(directory);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    return acquireAt(fd->get(), wait);
}

Result<FileLock> FileLock::acquireAt(int directory, core::MonoTime deadline) {
    if (core::monoNow() > deadline) {
        return storageError("Storage lock deadline expired", ETIMEDOUT);
    }
    for (;;) {
        auto lock = acquireAt(directory, false);
        const auto now = core::monoNow();
        if (lock) {
            if (now > deadline) return storageError("Storage lock deadline expired", ETIMEDOUT);
            return lock;
        }
        if (lock.error().systemError != EWOULDBLOCK || now >= deadline) return lock;
        std::this_thread::sleep_for(std::min<core::MonoTime::duration>(std::chrono::milliseconds(10),
                                                                       deadline - now));
        if (core::monoNow() >= deadline) return lock;
    }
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
        if (errno != EINTR || !wait) {
            return storageError("Could not acquire storage lock", errno == EINTR ? EWOULDBLOCK : errno);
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

Result<UniqueFd> openFileForReadAt(int directory, std::string_view name) try {
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    return openAt(directory, std::string(name).c_str());
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage path");
}

Result<std::string> readFileBounded(const fs::path& path, std::size_t maxBytes,
                                    std::optional<core::MonoTime> deadline) {
    const auto fd = openFileForRead(path);
    return fd ? readFileBounded(fd->get(), maxBytes, deadline) : Result<std::string>(std::unexpected(fd.error()));
}

Result<std::string> readFileBounded(int fd, std::size_t maxBytes, std::optional<core::MonoTime> deadline) try {
    return readBounded(fd, maxBytes, deadline);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate bounded storage read");
} catch (const std::length_error&) {
    return storageError("Storage file exceeds string capacity", EFBIG);
}

Result<std::string> readFileBoundedAt(int directory, std::string_view name, std::size_t maxBytes,
                                      std::optional<core::MonoTime> deadline) try {
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    return readAt(directory, std::string(name).c_str(), maxBytes, deadline);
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
    return atomicWriteAt(file->directory.get(), file->name, contents);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage path");
}

Result<void> atomicWriteAt(int directory, std::string_view name, std::string_view contents) try {
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    if (auto checked = checkWritableDirectory(directory); !checked) {
        return checked;
    }
    return writeAt(directory, std::string(name).c_str(), contents);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage path");
}

Result<void> writeNewAt(int directory, const std::string& name, std::string_view contents,
                        core::MonoTime lockDeadline,
                        const std::function<Result<void>()>& beforePublish,
                        const std::function<bool()>& cancelled) try {
    if (!validStorageName(name)) {
        return storageError("Invalid storage filename");
    }
    const auto lock = FileLock::acquireAt(directory, lockDeadline);
    if (!lock) return std::unexpected(lock.error());

    struct stat status {};
    if (::fstatat(directory, name.c_str(), &status, AT_SYMLINK_NOFOLLOW) == 0) {
        return storageError("Storage file already exists", EEXIST);
    }
    if (errno != ENOENT) {
        return storageError("Could not inspect storage file", errno);
    }
    if (beforePublish) {
        if (auto ready = beforePublish(); !ready) return ready;
    }
    return writeAt(directory, name.c_str(), contents, RENAME_NOREPLACE, cancelled);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate storage write state");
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
    const auto file = locate(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    return archiveInvalidAt(file->directory.get(), file->name, stamp, source, policy);
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate archive path");
}

Result<ArchiveOutcome> archiveInvalidAt(int dir, std::string_view filename, std::string_view stamp,
                                       std::variant<std::string_view, int> source, ArchivePolicy policy) try {
    if (policy.keep == 0) {
        return storageError("Archive retention must keep at least one archive");
    }
    if (!validArchiveStamp(stamp) || !validStorageName(filename)) {
        return storageError("Invalid archive filename");
    }
    if (auto checked = checkWritableDirectory(dir); !checked) {
        return std::unexpected(checked.error());
    }
    const auto prefix = std::string(filename) + ".invalid-";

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

    // Retain only the newest names needed to determine the pruning cutoff.
    std::set<std::string, std::less<>> newest;
    std::size_t archiveCount = 0;
    const auto remember = [&](std::string_view name) {
        ++archiveCount;
        if (newest.size() < policy.keep || name > *newest.begin()) {
            newest.emplace(name);
            if (newest.size() > policy.keep) newest.erase(newest.begin());
        }
    };
    const auto scanned = scanDirectory(dir, [&](const dirent& entry) -> Result<void> {
        if (!isArchiveName(entry.d_name, prefix)) return {};
        struct stat status {};
        if (::fstatat(dir, entry.d_name, &status, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISREG(status.st_mode) && status.st_uid == ::geteuid()) {
            remember(entry.d_name);
        }
        return {};
    });
    if (!scanned) {
        return std::unexpected(scanned.error());
    }

    auto outcome = ArchiveOutcome::Archived;
    if (!newest.empty() && newest.rbegin()->ends_with(truncatedSuffix) == truncated &&
        matchesArchiveAt(dir, newest.rbegin()->c_str(), bytes)) {
        outcome = ArchiveOutcome::Duplicate;
    }
    if (outcome == ArchiveOutcome::Archived) {
        auto name = prefix + std::string(stamp);
        if (truncated) {
            name += truncatedSuffix;
        }
        remember(name);
        if (auto written = writeAt(dir, name.c_str(), bytes, RENAME_NOREPLACE); !written) {
            return std::unexpected(written.error());
        }
    }

    if (archiveCount > policy.keep) {
        const auto pruned = pruneDirectory(dir, [&](std::string_view name) {
            return name < *newest.begin() && isArchiveName(name, prefix);
        });
        if (!pruned) return std::unexpected(pruned.error());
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

    const auto current = hashAt(dir, file->name.c_str(), maxBaseBytes);
    std::optional<ContentHash> actual;
    if (current) {
        actual = *current;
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
                           const std::function<Result<void>()>& publish) {
    const auto fd = openDirectory(directory);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    return rotateBackupsAt(fd->get(), previousContents, publish);
}

Result<void> rotateBackupsAt(int dir, std::string_view previousContents,
                             const std::function<Result<void>()>& publish,
                             std::optional<core::MonoTime> lockDeadline) try {
    const auto lock = lockDeadline ? FileLock::acquireAt(dir, *lockDeadline) : FileLock::acquireAt(dir, true);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    // Find the four largest previous revisions with fixed-size storage. Prune only
    // after the newest snapshot is durable, so a failed write preserves all history.
    std::array<std::uint64_t, 4> newest{};
    std::size_t backupCount = 0;
    const auto scanned = scanDirectory(dir, [&](const dirent& entry) -> Result<void> {
        const auto sequence = backupSequence(entry.d_name);
        if (sequence == 0) {
            return {};
        }
        struct stat status {};
        if (::fstatat(dir, entry.d_name, &status, AT_SYMLINK_NOFOLLOW) < 0) {
            return storageError("Could not inspect backup", errno);
        }
        if (!S_ISREG(status.st_mode) || status.st_uid != ::geteuid() ||
            (status.st_mode & 0077) != 0) {
            return storageError("Backup ownership or permissions are unsafe");
        }
        const auto oldestKept = std::ranges::min_element(newest);
        *oldestKept = std::max(*oldestKept, sequence);
        ++backupCount;
        return {};
    });
    if (!scanned) return scanned;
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

    if (backupCount <= newest.size()) {
        return {};
    }
    const auto cutoff = std::ranges::min(newest);
    return pruneDirectory(dir, [&](std::string_view name) {
        const auto sequence = backupSequence(name);
        return sequence != 0 && sequence < cutoff;
    });
} catch (const std::bad_alloc&) {
    return storageError("Could not allocate backup rotation state");
}

} // namespace jgt::os
