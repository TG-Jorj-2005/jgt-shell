#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <thread>
#include <vector>

#include <jgt/os/atomic_file.hpp>

#include "test_directory.hpp"

using namespace jgt;
using namespace jgt::os;
using namespace jgt::test;
namespace fs = std::filesystem;

namespace {

bool supportsAnonymousFile(int directory) {
    const UniqueFd file(::openat(directory, ".", O_WRONLY | O_CLOEXEC | O_TMPFILE, 0600));
    if (file) return true;
    const auto error = errno;
    REQUIRE((error == EOPNOTSUPP || error == EISDIR || error == EINVAL));
    return false;
}

} // namespace

TEST_CASE("Atomic write replaces a private file and cleans up on failed rename", "[unit]") {
    TempDirectory temp;
    const auto path = temp.path / "config.json";
    REQUIRE(atomicWrite(path, "old"));
    REQUIRE(atomicWrite(path, "new"));
    CHECK(readFileBounded(path, 64) == "new");
    struct stat status {};
    REQUIRE(::stat(path.c_str(), &status) == 0);
    CHECK((status.st_mode & 0777) == 0600);

    const auto blocked = temp.path / "directory";
    REQUIRE(fs::create_directory(blocked));
    const auto result = atomicWrite(blocked, "replacement");
    REQUIRE_FALSE(result);
    CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    CHECK(fs::is_directory(blocked));
    CHECK(std::distance(fs::directory_iterator(temp.path), fs::directory_iterator()) == 2);
}

TEST_CASE("File lock excludes a second writer and releases on destruction", "[unit]") {
    TempDirectory temp;
    {
        const auto first = FileLock::acquire(temp.path);
        REQUIRE(first);
        const auto second = FileLock::acquire(temp.path, false);
        REQUIRE_FALSE(second);
        CHECK(second.error().systemError == EWOULDBLOCK);
    }
    CHECK(FileLock::acquire(temp.path, false));
    CHECK(fs::is_regular_file(temp.path / ".lock"));
}

TEST_CASE("File lock with a deadline waits for a release and gives up at the deadline", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    {
        const auto held = FileLock::acquire(temp.path);
        REQUIRE(held);
        const auto start = core::monoNow();
        const auto refused = FileLock::acquireAt(directory->get(), core::deadlineAfter(std::chrono::milliseconds(60)));
        REQUIRE_FALSE(refused);
        CHECK(refused.error().systemError == EWOULDBLOCK);
        CHECK(core::monoNow() - start >= std::chrono::milliseconds(60));
    }
    std::optional<FileLock> held = *FileLock::acquire(temp.path);
    std::thread release([&held] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        held.reset();
    });
    const auto waited = FileLock::acquireAt(directory->get(), core::deadlineAfter(std::chrono::seconds(5)));
    release.join();
    CHECK(waited);
}

TEST_CASE("File lock with an expired deadline leaves the directory untouched", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    const auto refused = FileLock::acquireAt(directory->get(), core::monoNow() - std::chrono::seconds(1));
    REQUIRE_FALSE(refused);
    CHECK(refused.error().systemError == ETIMEDOUT);
    CHECK(refused.error().outcome == ErrorOutcome::NotApplied);
    CHECK_FALSE(fs::exists(temp.path / ".lock"));
    CHECK(FileLock::acquireAt(directory->get(), false));
}

TEST_CASE("A new storage file requires a vacant name, an available lock and approval", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    const auto path = temp.path / "new.json";
    bool called = false;
    const auto beforePublish = [&]() -> Result<void> {
        called = true;
        return fail(ErrorCode::CORE_003, "Publish refused", ECANCELED, ErrorOutcome::NotApplied);
    };
    const auto deadline = core::deadlineAfter(std::chrono::seconds(5));
    REQUIRE(atomicWrite(path, "original"));
    const auto existing = writeNewAt(directory->get(), "new.json", "replacement", deadline, beforePublish);
    REQUIRE_FALSE(existing);
    CHECK(existing.error().systemError == EEXIST);
    CHECK(existing.error().outcome == ErrorOutcome::NotApplied);
    CHECK_FALSE(called);
    CHECK(readFileBounded(path, 64) == "original");
    REQUIRE(fs::remove(path));

    {
        const auto held = FileLock::acquireAt(directory->get(), false);
        REQUIRE(held);
        const auto contended = writeNewAt(directory->get(), "new.json", "replacement",
            core::deadlineAfter(std::chrono::milliseconds(40)), beforePublish);
        REQUIRE_FALSE(contended);
        CHECK(contended.error().systemError == EWOULDBLOCK);
        CHECK(contended.error().outcome == ErrorOutcome::NotApplied);
        CHECK_FALSE(called);
        CHECK_FALSE(fs::exists(path));
    }

    const auto denied = writeNewAt(directory->get(), "new.json", "replacement", deadline, beforePublish);
    REQUIRE_FALSE(denied);
    CHECK(denied.error().code == ErrorCode::CORE_003);
    CHECK(denied.error().systemError == ECANCELED);
    CHECK(denied.error().outcome == ErrorOutcome::NotApplied);
    CHECK(called);
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("A cancelled new storage write removes its temporary file before publication", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    const bool anonymous = supportsAnonymousFile(directory->get());
    const auto deadline = core::deadlineAfter(std::chrono::seconds(5));
    constexpr std::string_view contents = "contents";
    bool hadTemporaryContents = false;
    bool checkedCancellation = false;
    const auto cancelled = [&] {
        checkedCancellation = true;
        hadTemporaryContents = std::ranges::any_of(fs::directory_iterator(temp.path), [&](const auto& entry) {
            return entry.path().filename().native().starts_with(".jgt-tmp-") &&
                entry.file_size() == contents.size();
        });
        return true;
    };
    const auto result = writeNewAt(directory->get(), "new.json", contents, deadline, {}, cancelled);
    REQUIRE_FALSE(result);
    CHECK(result.error().code == ErrorCode::CORE_003);
    CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    CHECK(checkedCancellation);
    CHECK(hadTemporaryContents == !anonymous);
    CHECK_FALSE(fs::exists(temp.path / "new.json"));
    CHECK(std::distance(fs::directory_iterator(temp.path), fs::directory_iterator()) == 1);
}

TEST_CASE("An anonymous storage write has no name until publication", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    if (!supportsAnonymousFile(directory->get())) {
        SKIP("Test filesystem does not support O_TMPFILE");
    }

    bool checkedBeforePublication = false;
    const auto beforeLink = [&] {
        checkedBeforePublication = true;
        // The vacant-name write holds its lock while the already-synced inode is unnamed.
        CHECK(std::distance(fs::directory_iterator(temp.path), fs::directory_iterator()) == 1);
        CHECK(fs::exists(temp.path / ".lock"));
        return false;
    };
    const auto deadline = core::deadlineAfter(std::chrono::seconds(5));
    REQUIRE(writeNewAt(directory->get(), "new.json", "contents", deadline, {}, beforeLink));
    CHECK(checkedBeforePublication);
    CHECK(readFileBounded(temp.path / "new.json", 64) == "contents");
    CHECK(std::distance(fs::directory_iterator(temp.path), fs::directory_iterator()) == 2);
}

TEST_CASE("Atomic publication prunes only stale regular temporary siblings", "[unit]") {
    TempDirectory temp;
    const auto stale = temp.path / ".jgt-tmp-stale";
    const auto fresh = temp.path / ".jgt-tmp-fresh";
    const auto unrelated = temp.path / "other.json";
    const auto directory = temp.path / ".jgt-tmp-directory";
    const auto symlink = temp.path / ".jgt-tmp-symlink";
    const auto fifo = temp.path / ".jgt-tmp-fifo";
    REQUIRE(atomicWrite(unrelated, "unrelated"));
    for (const auto& file : {stale, fresh}) {
        const UniqueFd fd(::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
        REQUIRE(fd);
    }
    REQUIRE(fs::create_directory(directory));
    fs::create_symlink(unrelated, symlink);
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    const auto old = fs::file_time_type::clock::now() - std::chrono::minutes(11);
    for (const auto& path : {stale, unrelated, directory, fifo}) {
        fs::last_write_time(path, old);
    }
    struct stat status {};
    REQUIRE(::stat(stale.c_str(), &status) == 0);
    const timespec times[] = {status.st_atim, status.st_mtim};
    REQUIRE(::utimensat(AT_FDCWD, symlink.c_str(), times, AT_SYMLINK_NOFOLLOW) == 0);

    REQUIRE(atomicWrite(temp.path / "config.json", "published"));
    CHECK_FALSE(fs::exists(stale));
    CHECK(fs::is_regular_file(fresh));
    CHECK(fs::is_directory(directory));
    CHECK(fs::is_symlink(fs::symlink_status(symlink)));
    CHECK(fs::is_fifo(fifo));
    CHECK(readFileBounded(unrelated, 64) == "unrelated");
}

TEST_CASE("A base hash guards config creation and replacement", "[unit]") {
    TempDirectory temp;
    const auto path = temp.path / "config.json";
    REQUIRE(writeIfBaseHashMatches(path, "old", std::nullopt, 64));
    const auto base = hashContent("old");
    REQUIRE(base);
    REQUIRE(writeIfBaseHashMatches(path, "new", *base, 64));
    for (const auto& stale : {std::optional<ContentHash>{*base}, std::optional<ContentHash>{}}) {
        const auto conflict = writeIfBaseHashMatches(path, "stale", stale, 64);
        REQUIRE_FALSE(conflict);
        CHECK(conflict.error().code == ErrorCode::CONFIG_004);
        CHECK(conflict.error().outcome == ErrorOutcome::NotApplied);
    }
    CHECK(readFileBounded(path, 64) == "new");
    REQUIRE(fs::remove(path));
    const auto missing = writeIfBaseHashMatches(path, "stale", *base, 64);
    REQUIRE_FALSE(missing);
    CHECK(missing.error().code == ErrorCode::CONFIG_004);
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("Storage revision hashing checks a large file within the byte limit", "[unit]") {
    TempDirectory temp;
    const auto path = temp.path / "data";
    std::string contents(1024 * 1024, 'a');
    const auto base = hashContent(contents);
    REQUIRE(base);
    REQUIRE(atomicWrite(path, contents));
    const auto oversized = writeIfBaseHashMatches(path, "replacement", *base, contents.size() - 1);
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().systemError == EFBIG);
    REQUIRE(writeIfBaseHashMatches(path, "replacement", *base, contents.size()));

    contents.back() = 'b';
    REQUIRE(atomicWrite(path, contents));
    const auto conflict = writeIfBaseHashMatches(path, "replacement", *base, contents.size());
    REQUIRE_FALSE(conflict);
    CHECK(conflict.error().code == ErrorCode::CONFIG_004);
    CHECK(readFileBounded(path, contents.size()) == contents);
}

TEST_CASE("Concurrent commits from one base have a single winner", "[unit]") {
    TempDirectory temp;
    const auto path = temp.path / "config.json";
    REQUIRE(atomicWrite(path, "old"));
    const auto base = hashContent("old");
    REQUIRE(base);

    Result<void> first;
    Result<void> second;
    std::jthread a([&] { first = writeIfBaseHashMatches(path, "a", *base, 64); });
    std::jthread b([&] { second = writeIfBaseHashMatches(path, "b", *base, 64); });
    a.join();
    b.join();
    REQUIRE(first.has_value() != second.has_value());
    CHECK((first ? second : first).error().code == ErrorCode::CONFIG_004);
    CHECK(readFileBounded(path, 64) == (first ? "a" : "b"));
}

TEST_CASE("Backup rotation retains the five newest committed snapshots", "[unit]") {
    TempDirectory temp;
    REQUIRE(atomicWrite(temp.path / "last-known-good", "preserve"));
    for (int revision = 1; revision <= 12; ++revision) {
        REQUIRE(rotateBackups(temp.path, std::to_string(revision)));
    }
    for (int revision = 1; revision <= 12; ++revision) {
        const auto path = temp.path / ("backup-" + std::to_string(revision));
        if (revision <= 7) {
            CHECK_FALSE(fs::exists(path));
        } else {
            CHECK(readFileBounded(path, 64) == std::to_string(revision));
        }
    }
    CHECK(readFileBounded(temp.path / "last-known-good", 64) == "preserve");
}

TEST_CASE("Backup rotation gives up at its deadline while another writer holds the lock", "[unit]") {
    TempDirectory temp;
    const auto directory = openStorageDirectory(temp.path);
    REQUIRE(directory);
    const auto held = FileLock::acquireAt(directory->get(), false);
    REQUIRE(held);
    const auto result = rotateBackupsAt(directory->get(), "previous", {},
                                        core::deadlineAfter(std::chrono::milliseconds(40)));
    REQUIRE_FALSE(result);
    CHECK(result.error().systemError == EWOULDBLOCK);
    CHECK_FALSE(fs::exists(temp.path / "backup-1"));
}

TEST_CASE("A failed config publish preserves the existing backup history", "[unit]") {
    TempDirectory temp;
    for (int revision = 1; revision <= 5; ++revision) {
        REQUIRE(rotateBackups(temp.path, std::to_string(revision)));
    }
    const auto blocked = temp.path / "directory";
    REQUIRE(fs::create_directory(blocked));
    const auto result = rotateBackups(temp.path, "uncommitted",
                                      [&] { return atomicWrite(blocked, "replacement"); });
    REQUIRE_FALSE(result);
    CHECK(result.error().outcome == ErrorOutcome::NotApplied);
    for (int revision = 1; revision <= 5; ++revision) {
        CHECK(readFileBounded(temp.path / ("backup-" + std::to_string(revision)), 64) ==
              std::to_string(revision));
    }
    CHECK_FALSE(fs::exists(temp.path / "backup-6"));
}

TEST_CASE("Storage mutations reject a directory writable by other users", "[unit]") {
    TempDirectory temp;
    REQUIRE(::chmod(temp.path.c_str(), 0777) == 0);
    CHECK_FALSE(FileLock::acquire(temp.path, false));
    CHECK_FALSE(atomicWrite(temp.path / "new", "contents"));
    CHECK(fs::is_empty(temp.path));
}

TEST_CASE("Invalid archives preserve existing files and symlinks", "[unit]") {
    TempDirectory temp;
    const auto source = temp.path / "config.json";
    const auto existing = temp.path / "config.json.invalid-existing";
    const auto symlink = temp.path / "config.json.invalid-symlink";
    REQUIRE(atomicWrite(source, "source"));
    REQUIRE(archiveFile(source, existing.filename().native(), "first archive"));
    fs::create_symlink(existing, symlink);
    for (const auto& destination : {existing, symlink}) {
        const auto copied = archiveFile(source, destination.filename().native());
        REQUIRE_FALSE(copied);
        CHECK(copied.error().systemError == EEXIST);
        const auto saved = archiveFile(source, destination.filename().native(), "second archive");
        REQUIRE_FALSE(saved);
        CHECK(saved.error().systemError == EEXIST);
    }
    CHECK(fs::is_symlink(symlink));
    CHECK(readFileBounded(existing, 64) == "first archive");
}

TEST_CASE("Invalid archives are bounded, deduplicated and pruned", "[unit]") {
    TempDirectory temp;
    const auto source = temp.path / "config.json";
    const auto archives = [&] {
        std::vector<std::string> names;
        for (const auto& entry : fs::directory_iterator(temp.path)) {
            const auto name = entry.path().filename().string();
            if (name.starts_with("config.json.invalid-") && !fs::is_symlink(entry.symlink_status())) {
                names.push_back(name);
            }
        }
        std::ranges::sort(names);
        return names;
    };
    const ArchivePolicy policy{.maxCopyBytes = 4, .keep = 3};

    // A source above the cap is archived as its first maxCopyBytes under a truncated name.
    REQUIRE(atomicWrite(source, "0123456789"));
    const auto opened = openFileForRead(source);
    REQUIRE(opened);
    const auto oversized = readFileBounded(opened->get(), policy.maxCopyBytes);
    REQUIRE_FALSE(oversized);
    REQUIRE(oversized.error().systemError == EFBIG);
    // An editor can atomically replace the active file between reading and archiving.
    REQUIRE(atomicWrite(source, "replacement"));
    auto first = archiveInvalid(source, "20260101T000000Z-1", opened->get(), policy);
    REQUIRE(first);
    CHECK(*first == ArchiveOutcome::Archived);
    REQUIRE(archives() == std::vector<std::string>{"config.json.invalid-20260101T000000Z-1-truncated"});
    CHECK(readFileBounded(temp.path / archives().front(), 64) == "0123");
    CHECK(readFileBounded(source, 64) == "replacement");

    // The same invalid bytes on the next launch are not archived again.
    auto again = archiveInvalid(source, "20260101T000000Z-2", opened->get(), policy);
    REQUIRE(again);
    CHECK(*again == ArchiveOutcome::Duplicate);
    CHECK(archives().size() == 1);

    // Contents already read follow the same rules; an untruncated copy differs from a truncated one.
    auto small = archiveInvalid(source, "20260101T000000Z-3", std::string_view("0123"), policy);
    REQUIRE(small);
    CHECK(*small == ArchiveOutcome::Archived);
    CHECK(archives().back() == "config.json.invalid-20260101T000000Z-3");

    // A foreign symlink that matches the pattern is neither counted nor removed.
    const auto foreign = temp.path / "config.json.invalid-00000000T000000Z-0";
    fs::create_symlink(temp.path / "elsewhere", foreign);

    const auto notes = temp.path / "config.json.invalid-0-notes";
    const auto malformed = temp.path / "config.json.invalid-20990101T000000X-1";
    REQUIRE(atomicWrite(notes, "note"));
    REQUIRE(atomicWrite(malformed, "v7"));

    // Only the newest `keep` regular archives remain.
    for (int index = 4; index <= 7; ++index) {
        const auto stamp = "20260101T000000Z-" + std::to_string(index);
        const auto contents = "v" + std::to_string(index);
        auto written = archiveInvalid(source, stamp, std::string_view(contents), policy);
        REQUIRE(written);
        CHECK(*written == ArchiveOutcome::Archived);
    }
    CHECK(archives() == std::vector<std::string>{"config.json.invalid-0-notes",
                                                 "config.json.invalid-20260101T000000Z-5",
                                                 "config.json.invalid-20260101T000000Z-6",
                                                 "config.json.invalid-20260101T000000Z-7",
                                                 "config.json.invalid-20990101T000000X-1"});
    CHECK(readFileBounded(temp.path / "config.json.invalid-20260101T000000Z-7", 64) == "v7");
    CHECK(fs::is_symlink(fs::symlink_status(foreign)));
    CHECK(readFileBounded(notes, 64) == "note");
    CHECK(readFileBounded(malformed, 64) == "v7");

    CHECK_FALSE(archiveInvalid(source, "20260101T000000Z-8", opened->get(), {.maxCopyBytes = 4, .keep = 0}));
    CHECK_FALSE(archiveInvalid(source, "bad/name", std::string_view("other"), policy));
}

TEST_CASE("Invalid archive deduplication skips opening a differently sized archive", "[unit]") {
    TempDirectory temp;
    const auto source = temp.path / "history.json";
    const auto previous = temp.path / "history.json.invalid-20260101T000000Z-1";
    REQUIRE(atomicWrite(previous, ""));
    fs::resize_file(previous, 4 * 1024 * 1024);
    const UniqueFd events(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    REQUIRE(events);
    REQUIRE(::inotify_add_watch(events.get(), previous.c_str(), IN_OPEN) >= 0);

    const auto result = archiveInvalid(source, "20260101T000000Z-2", std::string_view("tiny"),
                                       {.maxCopyBytes = 16, .keep = 2});
    REQUIRE(result);
    CHECK(*result == ArchiveOutcome::Archived);
    CHECK(readFileBounded(temp.path / "history.json.invalid-20260101T000000Z-2", 16) == "tiny");
    pollfd event{events.get(), POLLIN, 0};
    CHECK(::poll(&event, 1, 0) == 0);
}

TEST_CASE("Bounded reads preserve binary data and reject oversized or special files", "[unit]") {
    TempDirectory temp;
    const auto path = temp.path / "data";
    const std::string data("a\0b", 3);
    REQUIRE(atomicWrite(path, data));
    CHECK(readFileBounded(path, data.size()) == data);
    const auto oversized = readFileBounded(path, data.size() - 1);
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().systemError == EFBIG);
    const auto fifo = temp.path / "fifo";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    CHECK_FALSE(readFileBounded(fifo, 64));
    const auto symlink = temp.path / "symlink";
    fs::create_symlink(path, symlink);
    CHECK_FALSE(readFileBounded(symlink, 64));
    REQUIRE(atomicWrite(path, ""));
    CHECK(readFileBounded(path, 0) == "");
}
