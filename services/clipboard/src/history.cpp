#include <jgt/clipboard/history.hpp>

#include <algorithm>
#include <array>
#include <new>

#include <jgt/os/atomic_file.hpp>

namespace jgt::clipboard {
namespace {

constexpr std::array<std::string_view, 3> textMimes{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};
constexpr std::string_view pngMime = "image/png";
constexpr std::string_view pngSignature = "\x89PNG\r\n\x1a\n";

std::string identifier(HistoryKind kind, const os::ContentHash& digest) {
    constexpr char hex[] = "0123456789abcdef";
    std::string id = kind == HistoryKind::Text ? "text-" : "png-";
    for (const auto byte : digest) {
        id += hex[byte >> 4];
        id += hex[byte & 15];
    }
    return id;
}

} // namespace

bool CapturePlan::mayRead(std::optional<std::string_view> hint) const noexcept {
    return !checkHint || (hint && hint->size() <= maxHintBytes && *hint != "secret");
}

ClipboardHistory::ClipboardHistory(HistoryOptions options) noexcept : options_(options) {
    options_.maxEntries = std::min(options_.maxEntries, maxHistoryEntries);
    options_.maxBytes = std::min(options_.maxBytes, maxHistoryBytes);
}

std::optional<CapturePlan> ClipboardHistory::plan(const platform::ClipboardSelection& selection) const noexcept {
    const auto& mimes = selection.mimeTypes;
    if (!options_.enabled || !selection.available || !selection.complete ||
        options_.maxEntries == 0 || options_.maxBytes == 0 ||
        mimes.size() > platform::maxClipboardMimeTypes ||
        std::ranges::any_of(mimes, [](const auto& mime) {
            return mime.empty() || mime.size() > platform::maxClipboardMimeBytes || mime.contains('\0');
        }) ||
        std::ranges::contains(mimes, secretMime)) {
        return std::nullopt;
    }

    const bool checkHint = std::ranges::contains(mimes, passwordManagerHint);
    for (const auto mime : textMimes) {
        if (std::ranges::contains(mimes, mime)) {
            return CapturePlan{selection.generation, HistoryKind::Text, mime,
                               std::min(options_.maxBytes, maxHistoryText), checkHint};
        }
    }
    if (options_.images && std::ranges::contains(mimes, pngMime)) {
        return CapturePlan{selection.generation, HistoryKind::Png, pngMime,
                           std::min(options_.maxBytes, maxHistoryImage), checkHint};
    }
    return std::nullopt;
}

Result<bool> ClipboardHistory::record(const platform::ClipboardSelection& selection,
                                      std::uint64_t generation, std::optional<std::string_view> hint,
                                      std::string payload) {
    const auto capture = plan(selection);
    if (!capture || capture->generation != generation || !capture->mayRead(hint) ||
        payload.empty() || payload.size() > capture->maxBytes ||
        (capture->kind == HistoryKind::Png && !payload.starts_with(pngSignature))) {
        return false;
    }
    return insert(capture->kind, std::move(payload));
}

Result<bool> ClipboardHistory::insert(HistoryKind kind, std::string payload) try {
    auto digest = os::hashContent(payload);
    if (!digest) {
        return std::unexpected(digest.error());
    }
    auto id = identifier(kind, *digest);
    if (const auto duplicate = std::ranges::find(entries_, id, &HistoryEntry::id);
        duplicate != entries_.end()) {
        entries_.splice(entries_.begin(), entries_, duplicate);
        return false;
    }

    std::size_t keptBytes = bytes_;
    std::size_t keptEntries = entries_.size();
    auto boundary = entries_.end();
    while (keptEntries >= options_.maxEntries || payload.size() > options_.maxBytes - keptBytes) {
        if (boundary == entries_.begin()) {
            return false;
        }
        --boundary;
        if (!boundary->pinned) {
            --keptEntries;
            keptBytes -= boundary->bytes.size();
        }
    }

    const auto size = payload.size();
    entries_.push_front(HistoryEntry{std::move(id), kind, std::move(payload)});
    if (keptEntries != entries_.size() - 1) {
        while (boundary != entries_.end()) {
            if (boundary->pinned) {
                ++boundary;
            } else {
                boundary = entries_.erase(boundary);
            }
        }
    }
    bytes_ = keptBytes + size;
    return true;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Clipboard history allocation failed");
}

bool ClipboardHistory::pin(std::string_view id, bool pinned) noexcept {
    const auto entry = std::ranges::find(entries_, id, &HistoryEntry::id);
    if (entry == entries_.end()) {
        return false;
    }
    entry->pinned = pinned;
    return true;
}

bool ClipboardHistory::erase(std::string_view id) noexcept {
    const auto entry = std::ranges::find(entries_, id, &HistoryEntry::id);
    if (entry == entries_.end()) {
        return false;
    }
    bytes_ -= entry->bytes.size();
    entries_.erase(entry);
    return true;
}

std::vector<std::string> ClipboardHistory::searchText(std::string_view query, std::size_t maxResults) const {
    std::vector<std::string> matches;
    for (const auto& entry : entries_) {
        if (matches.size() == maxResults) {
            break;
        }
        if (entry.kind == HistoryKind::Text && entry.bytes.contains(query)) {
            matches.push_back(entry.id);
        }
    }
    return matches;
}

} // namespace jgt::clipboard
