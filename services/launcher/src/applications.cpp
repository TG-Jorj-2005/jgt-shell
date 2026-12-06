#include <jgt/launcher/applications.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <compare>
#include <dirent.h>
#include <fcntl.h>
#include <iterator>
#include <linux/openat2.h>
#include <memory>
#include <new>
#include <unordered_set>
#include <utility>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <jgt/os/atomic_file.hpp>
#include <jgt/os/unique_fd.hpp>

#include "provider_support.hpp"
#include "text_support.hpp"

namespace jgt::launcher {
namespace {

using namespace extensions;
using os::UniqueFd;
namespace fs = std::filesystem;
constexpr std::size_t maxEntries = 4096;
// Retained index bytes across all entries. A desktop of about 200 applications
// needs well under 1 MiB; the cap bounds hostile trees of many large entries.
constexpr std::size_t maxIndexBytes = 16 * 1024 * 1024;
constexpr std::size_t maxNodes = 32768;
constexpr std::size_t maxDirectories = 64;
constexpr std::size_t maxDepth = 4;
constexpr int directoryFlags = O_RDONLY | O_DIRECTORY;

struct CloseDirectory {
    void operator()(DIR* stream) const noexcept { ::closedir(stream); }
};

bool absolutePath(const fs::path& path) {
    return path.is_absolute() && !path.native().contains('\0');
}

UniqueFd openInRoot(int root, const fs::path& path, int flags) noexcept {
    const open_how how{
        .flags = static_cast<decltype(open_how::flags)>(flags | O_CLOEXEC),
        .mode = 0,
        .resolve = RESOLVE_IN_ROOT | RESOLVE_NO_MAGICLINKS,
    };
    return UniqueFd(static_cast<int>(::syscall(SYS_openat2, root, path.c_str(), &how, sizeof(how))));
}

class Scanner {
public:
    Scanner(int root, int procFds, const DesktopEntryEnvironment& environment)
        : root_(root), procFds_(procFds), environment_(environment) {}

    bool full() const noexcept {
        return candidates_ >= maxEntries || visited_ >= maxNodes || bytes_ >= maxIndexBytes;
    }

    Result<void> scan(const fs::path& path, std::string_view prefix = {}, std::size_t depth = 0) {
        if (full()) return {};
        auto directory = openInRoot(root_, path, directoryFlags);
        struct stat directoryStatus {};
        if (!directory || ::fstat(directory.get(), &directoryStatus) != 0) return {};
        const auto identity = std::pair{directoryStatus.st_dev, directoryStatus.st_ino};
        if (std::ranges::contains(std::span(ancestors_).first(depth), identity)) return {};
        ancestors_[depth] = identity;

        std::unique_ptr<DIR, CloseDirectory> stream(::fdopendir(directory.get()));
        if (!stream) return {};
        directory.release();

        while (!full()) {
            const auto* child = ::readdir(stream.get());
            if (!child) break;
            const std::string_view name = child->d_name;
            if (name == "." || name == "..") continue;
            ++visited_;

            const bool desktopFile = name.ends_with(".desktop");
            const bool mayBeDirectory = child->d_type == DT_DIR || child->d_type == DT_LNK ||
                                        child->d_type == DT_UNKNOWN;
            if (!desktopFile && (depth == maxDepth || !mayBeDirectory)) continue;

            // Keep the lexical path for IDs, but resolve every open from the injected
            // root so links can reach sibling trees such as Flatpak's deployments.
            const auto childPath = path / name;
            const auto target = openInRoot(root_, childPath, O_PATH);
            struct stat status {};
            if (!target || ::fstat(target.get(), &status) != 0) continue;
            if (S_ISDIR(status.st_mode) && depth < maxDepth && detail::validUtf8(name)) {
                auto scanned = scan(childPath, std::string(prefix).append(name).append("-"), depth + 1);
                if (!scanned) return scanned;
            } else if (S_ISREG(status.st_mode) && desktopFile) {
                ++candidates_;
                if (!detail::validUtf8(name)) continue;
                auto id = std::string(prefix).append(name);
                if (!ids_.insert(id).second) continue;
                // Open the checked inode via the held O_PATH descriptor. A concurrent
                // replacement of the name can neither change the file nor open a device.
                const auto descriptor = std::to_string(target.get());
                const UniqueFd file(::openat(procFds_, descriptor.c_str(),
                                             O_RDONLY | O_NONBLOCK | O_CLOEXEC));
                if (!file) continue;
                auto text = os::readFileBounded(file.get(), maxDesktopFileBytes);
                if (!text) continue;
                auto entry = parseDesktopEntry(*text, environment_, childPath.native());
                if (!entry && entry.error().code != ErrorCode::LAUNCHER_001)
                    return std::unexpected(entry.error());
                if (entry && *entry) {
                    const auto bytes = sizeof(IndexedApplication) + id.size() + desktopEntryFootprint(**entry);
                    if (bytes > maxIndexBytes - bytes_) {
                        // Stop at the budget instead of skipping, so the index stays a scan prefix.
                        bytes_ = maxIndexBytes;
                        return {};
                    }
                    bytes_ += bytes;
                    entries.push_back({std::move(id), std::move(**entry)});
                }
            }
        }
        return {};
    }

    std::vector<IndexedApplication> entries;

private:
    int root_;
    int procFds_;
    const DesktopEntryEnvironment& environment_;
    std::array<std::pair<dev_t, ino_t>, maxDepth + 1> ancestors_{};
    std::unordered_set<std::string> ids_;
    std::size_t candidates_ = 0;
    std::size_t visited_ = 0;
    std::size_t bytes_ = 0;
};

bool byName(const IndexedApplication& lhs, const IndexedApplication& rhs) noexcept {
    const auto& leftName = lhs.entry.name;
    const auto& rightName = rhs.entry.name;
    const auto order = std::lexicographical_compare_three_way(
        leftName.begin(), leftName.end(), rightName.begin(), rightName.end(),
        [](char left, char right) {
            return static_cast<unsigned char>(detail::asciiLower(left)) <=>
                   static_cast<unsigned char>(detail::asciiLower(right));
        });
    if (order != 0) return order < 0;
    if (leftName != rightName) return leftName < rightName;
    return lhs.id < rhs.id;
}

enum class Rank : std::size_t { None, Subsequence, Substring, WordStart, Prefix, Exact };

std::string foldAscii(std::string_view text) {
    std::string folded;
    folded.reserve(text.size());
    std::ranges::transform(text, std::back_inserter(folded), detail::asciiLower);
    return folded;
}

bool wordByte(char ch) noexcept {
    return detail::asciiLetter(ch) || detail::asciiDigit(ch) || static_cast<unsigned char>(ch) >= 0x80;
}

std::string_view nextCharacter(std::string_view& text) noexcept {
    std::size_t size = 1;
    while (size < text.size() && detail::utf8Continuation(text[size])) ++size;
    const auto character = text.substr(0, size);
    text.remove_prefix(size);
    return character;
}

bool isSubsequence(std::string_view field, std::string_view needle) noexcept {
    while (!needle.empty()) {
        const auto character = nextCharacter(needle);
        while (!field.empty() && !field.starts_with(character)) nextCharacter(field);
        if (field.empty()) return false;
        field.remove_prefix(character.size());
    }
    return true;
}

Rank scoreField(std::string_view text, std::string_view needle) {
    const auto folded = foldAscii(text);
    if (folded == needle) return Rank::Exact;
    if (folded.starts_with(needle)) return Rank::Prefix;
    const auto first = folded.find(needle);
    for (auto pos = first; pos != std::string::npos; pos = folded.find(needle, pos + 1)) {
        if (!wordByte(folded[pos - 1])) return Rank::WordStart;
    }
    if (first != std::string::npos) return Rank::Substring;
    if (isSubsequence(folded, needle)) return Rank::Subsequence;
    return Rank::None;
}

Result<Rank> score(const IndexedApplication& app, std::string_view needle, const core::MonotonicNow& now,
                   core::MonoTime deadline, std::stop_token cancellation) {
    if (needle.empty()) return Rank::Exact;
    auto rank = std::max({scoreField(app.entry.name, needle), scoreField(app.entry.genericName, needle),
                          scoreField(app.id, needle)});
    for (const auto& keyword : app.entry.keywords) {
        if (rank == Rank::Exact) break;
        if (auto active = detail::checkDeadline(now, deadline, cancellation); !active)
            return std::unexpected(active.error());
        rank = std::max(rank, scoreField(keyword, needle));
    }
    return rank;
}

} // namespace

const IndexedApplication* ApplicationIndex::find(std::string_view id) const noexcept {
    const auto it = std::ranges::find(entries_, id, &IndexedApplication::id);
    return it == entries_.end() ? nullptr : &*it;
}

Result<ApplicationIndex> scanApplications(const ApplicationScanOptions& options) {
    try {
        if (!absolutePath(options.filesystemRoot))
            return fail(ErrorCode::EXT_001, "Application scan requires an absolute filesystem root");
        const UniqueFd root(::open(options.filesystemRoot.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (!root) return fail(ErrorCode::EXT_001, "Application scan could not open the filesystem root", errno);
        if (!openInRoot(root.get(), ".", O_PATH | O_DIRECTORY))
            return fail(ErrorCode::EXT_001, "Application scan requires rooted path resolution", errno);
        const UniqueFd procFds(::open("/proc/self/fd", O_PATH | O_CLOEXEC | O_DIRECTORY));
        if (!procFds)
            return fail(ErrorCode::EXT_001, "Application scan requires process descriptor access", errno);

        Scanner scanner(root.get(), procFds.get(), options.desktop);
        const auto home = absolutePath(options.dataHome) ? options.dataHome :
            absolutePath(options.home) ? options.home / ".local/share" : fs::path{};
        if (!home.empty()) {
            auto scanned = scanner.scan(home / "applications");
            if (!scanned) return std::unexpected(scanned.error());
        }

        std::string_view dirs = options.dataDirs;
        if (dirs.empty()) dirs = "/usr/local/share:/usr/share";
        for (std::size_t count = 0; !dirs.empty() && count < maxDirectories && !scanner.full(); ++count) {
            const auto separator = dirs.find(':');
            const fs::path path = dirs.substr(0, separator);
            dirs.remove_prefix(separator == std::string_view::npos ? dirs.size() : separator + 1);
            if (!absolutePath(path)) continue;
            auto scanned = scanner.scan(path / "applications");
            if (!scanned) return std::unexpected(scanned.error());
        }

        ApplicationIndex index;
        std::ranges::sort(scanner.entries, byName);
        index.entries_ = std::move(scanner.entries);
        return index;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Application index allocation failed");
    } catch (...) {
        return fail(ErrorCode::EXT_001, "Application index scan failed");
    }
}

ApplicationsProvider::ApplicationsProvider(ApplicationLauncher& launcher, core::MonotonicNow now)
    : launcher_(launcher), now_(now ? std::move(now) : core::MonotonicNow(core::monoNow)) {}

void ApplicationsProvider::rescan(ApplicationIndex index) noexcept {
    index_ = std::move(index);
    ++generation_;
}

Result<RequestHandle> ApplicationsProvider::query(LauncherQuery query, std::stop_token cancellation,
                                                   Completion<LauncherResults> completion) {
    if (!completion) return fail(ErrorCode::EXT_001, "Applications completion is required");
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
        return std::unexpected(active.error());

    try {
        LauncherResults results{query.id, {}};
        if (query.text.size() > maxDesktopValueBytes || !detail::validUtf8(query.text) ||
            query.maxResults == 0 || query.maxResultBytes == 0)
            return detail::deliver<LauncherResults>(completion, std::move(results));

        const auto needle = foldAscii(query.text);
        const auto prefix = std::to_string(generation_) + ':';
        std::array<std::vector<const IndexedApplication*>, static_cast<std::size_t>(Rank::Exact) + 1> ranked;
        for (const auto& app : index_.entries()) {
            if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
                return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
            auto rank = score(app, needle, now_, query.deadline, cancellation);
            if (!rank) return detail::deliver<LauncherResults>(completion, std::unexpected(rank.error()));
            if (*rank != Rank::None) ranked[static_cast<std::size_t>(*rank)].push_back(&app);
        }

        auto remaining = query.maxResultBytes;
        for (std::size_t rank = ranked.size() - 1;
             rank > 0 && remaining != 0 && results.entries.size() < query.maxResults; --rank) {
            for (const auto* app : ranked[rank]) {
                if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
                    return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
                const auto& [id, entry] = *app;
                const auto bytes = prefix.size() + id.size() + entry.name.size() + entry.genericName.size() +
                    entry.icon.size();
                if (bytes > remaining) continue;
                remaining -= bytes;
                results.entries.push_back({prefix + id, entry.name, entry.genericName, entry.icon});
                if (results.entries.size() == query.maxResults || remaining == 0) break;
            }
        }

        if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
            return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
        return detail::deliver<LauncherResults>(completion, std::move(results));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Applications query allocation failed");
    }
}

Result<RequestHandle> ApplicationsProvider::activate(LauncherResultId result, ActionContext context,
                                                      Completion<ActionReceipt> completion) {
    if (!completion) return fail(ErrorCode::EXT_001, "Applications completion is required");
    if (auto active = detail::checkDeadline(now_, context.deadline); !active)
        return std::unexpected(active.error());
    try {
        const auto prefix = std::to_string(generation_) + ':';
        const auto* app = result.starts_with(prefix)
            ? index_.find(std::string_view(result).substr(prefix.size())) : nullptr;
        if (!app) {
            return detail::deliver<ActionReceipt>(completion,
                fail(ErrorCode::LAUNCHER_003, "Application result is stale"));
        }
        ApplicationLaunch request{app->entry.argv, app->entry.workingDirectory, app->entry.terminal};
        if (auto active = detail::checkDeadline(now_, context.deadline); !active)
            return detail::deliver<ActionReceipt>(completion, std::unexpected(active.error()));
        auto launched = launcher_.launch(std::move(request), context.deadline);
        if (!launched) return detail::deliver<ActionReceipt>(completion, std::unexpected(launched.error()));
        return detail::deliver<ActionReceipt>(completion, ActionReceipt::Accepted);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Application activation allocation failed");
    }
}

} // namespace jgt::launcher
