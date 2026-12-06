#pragma once

#include <array>
#include <filesystem>
#include <list>
#include <optional>
#include <string_view>

#include <jgt/os/unique_fd.hpp>
#include <jgt/platform/clipboard.hpp>

namespace jgt::clipboard {

inline constexpr std::string_view secretMime = "application/x-jgt-secret";
inline constexpr std::string_view passwordManagerHint = "x-kde-passwordManagerHint";
inline constexpr std::size_t maxHintBytes = 64;
inline constexpr std::size_t maxHistoryEntries = 50;
inline constexpr std::size_t maxHistoryText = 256 * 1024;
inline constexpr std::size_t maxHistoryImage = 4 * 1024 * 1024;
inline constexpr std::size_t maxHistoryBytes = 64 * 1024 * 1024;
// Hex encoding doubles each payload; the rest is the JSON envelope.
inline constexpr std::size_t maxHistoryFileBytes = 2 * maxHistoryBytes + 8192;
// The longest JSON string a valid history holds: an image's hex encoding.
inline constexpr std::size_t maxHistoryTokenBytes = 2 * maxHistoryImage + 1;

struct HistoryOptions {
    bool enabled = false;
    bool images = false;
    std::size_t maxEntries = maxHistoryEntries;
    std::size_t maxBytes = 16 * 1024 * 1024;
    bool persist = false;
};

enum class HistoryKind { Text, Png };

struct CapturePlan {
    std::uint64_t generation;
    HistoryKind kind;
    std::string_view mime;
    std::size_t maxBytes;
    bool checkHint;

    // When a hint is offered, the caller must read it before requesting the payload.
    // A missing value means the probe failed.
    bool mayRead(std::optional<std::string_view> hint) const noexcept;
};

// A persisted history opened for a bounded restore. No descriptor means there is no file.
struct HistoryFile {
    os::UniqueFd descriptor;
    std::size_t size = 0;
};

struct HistoryEntry {
    std::string id;
    HistoryKind kind;
    std::string bytes;
    bool pinned = false;
};

class ClipboardHistory {
public:
    explicit ClipboardHistory(HistoryOptions options = {}) noexcept;

    std::optional<CapturePlan> plan(const platform::ClipboardSelection&) const noexcept;
    // Revalidate the generation and the original selection metadata at admission.
    Result<bool> record(const platform::ClipboardSelection& selection,
                        std::uint64_t generation, std::optional<std::string_view> hint,
                        std::string payload);
    bool pin(std::string_view id, bool pinned) noexcept;
    bool erase(std::string_view id) noexcept;
    std::vector<std::string> searchText(std::string_view query, std::size_t maxResults) const;
    // Open the history file (no symlinks, owner-only, at most maxHistoryFileBytes) and report its
    // size, so the caller can reserve memory for the restore before load(). Call on a worker.
    Result<HistoryFile> probe(const std::filesystem::path& stateDirectory) const;
    // Load before saving. Call on a worker and move the restored model to the owning thread.
    // A probed file is read through the same descriptor and never past its probed size.
    Result<void> load(const std::filesystem::path& stateDirectory, HistoryFile file);
    Result<void> load(const std::filesystem::path& stateDirectory);
    Result<void> save();
    // Write an owning-thread snapshot on the worker that holds the loaded file revision.
    // Success advances this object's revision even if the owning thread has newer entries.
    Result<void> saveSnapshot(const ClipboardHistory& snapshot);
    const std::list<HistoryEntry>& entries() const noexcept { return entries_; }
    std::size_t bytes() const noexcept { return bytes_; }

private:
    Result<bool> insert(HistoryKind kind, std::string payload);

    HistoryOptions options_;
    std::list<HistoryEntry> entries_;
    std::size_t bytes_ = 0;
    std::filesystem::path loadedFile_;
    std::optional<std::array<unsigned char, 32>> savedHash_;
};

namespace detail {
// True when every JSON string in text is at most limit bytes long, counting escapes as written
// and the closing quote. An unterminated string is measured to the end of the text.
bool stringsWithin(std::string_view text, std::size_t limit) noexcept;
} // namespace detail

} // namespace jgt::clipboard
