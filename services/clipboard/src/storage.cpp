#include <jgt/clipboard/history.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <format>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::clipboard {
namespace {

using nlohmann::json;
constexpr std::size_t maxFileBytes = maxHistoryFileBytes;
constexpr std::string_view pngSignature = "\x89PNG\r\n\x1a\n";

// Write the history document directly into one exactly sized string: no JSON tree, and no
// buffer growth, so a save holds the snapshot and twice its payload bytes (hex) at most.
std::string serialize(const std::list<HistoryEntry>& entries) {
    constexpr std::string_view head = R"({"schemaVersion":1,"entries":[)";
    constexpr std::string_view tail = "]}";
    constexpr std::string_view text = R"({"kind":"text","pinned":)";
    constexpr std::string_view png = R"({"kind":"png","pinned":)";
    constexpr std::string_view bytesKey = R"(,"bytes":")";
    std::size_t size = head.size() + tail.size();
    for (const auto& entry : entries) {
        size += (entry.kind == HistoryKind::Text ? text.size() : png.size()) + 5 + bytesKey.size() +
            2 * entry.bytes.size() + 2 + 1;
    }
    std::string result;
    result.reserve(size);
    constexpr char hex[] = "0123456789abcdef";
    result += head;
    bool first = true;
    for (const auto& entry : entries) {
        if (!std::exchange(first, false)) result += ',';
        result += entry.kind == HistoryKind::Text ? text : png;
        result += entry.pinned ? "true" : "false";
        result += bytesKey;
        for (const char ch : entry.bytes) {
            const auto value = static_cast<unsigned char>(ch);
            result += hex[value >> 4];
            result += hex[value & 15];
        }
        result += "\"}";
    }
    result += tail;
    return result;
}

} // namespace

// The JSON lexer keeps two growing buffers for the current string token. Refuse a document
// with a string longer than any valid entry before parsing, so parser scratch stays bounded.
bool detail::stringsWithin(std::string_view text, std::size_t limit) noexcept {
    bool inString = false;
    bool escaped = false;
    std::size_t length = 0;
    for (const char ch : text) {
        if (!inString) {
            if (ch == '"') {
                inString = true;
                length = 0;
            }
            continue;
        }
        if (++length > limit) return false;
        if (escaped) escaped = false;
        else if (ch == '\\') escaped = true;
        else if (ch == '"') inString = false;
    }
    return true;
}

namespace {

int digit(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
}

std::optional<std::string> decode(std::string_view hex, std::size_t cap) {
    if (hex.empty() || (hex.size() % 2) != 0 || hex.size() / 2 > cap) {
        return std::nullopt;
    }
    std::string bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = digit(hex[i]);
        const int lo = digit(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        bytes += static_cast<char>(hi * 16 + lo);
    }
    return bytes;
}

auto storageError(std::string_view text) {
    return fail(ErrorCode::CLIPBOARD_001, text);
}

bool validEntry(const json& entry) {
    return entry.is_object() && entry.size() == 3 && entry.contains("kind") &&
        (entry["kind"] == "text" || entry["kind"] == "png") &&
        entry.contains("pinned") && entry["pinned"].is_boolean() &&
        entry.contains("bytes") && entry["bytes"].is_string();
}

} // namespace

Result<HistoryFile> ClipboardHistory::probe(const std::filesystem::path& stateDirectory) const try {
    if (!stateDirectory.is_absolute()) {
        return storageError("Clipboard state directory must be absolute");
    }
    auto file = os::openFileForRead(stateDirectory / "clipboard.json");
    if (!file) {
        if (file.error().systemError != ENOENT) {
            return std::unexpected(file.error());
        }
        return HistoryFile{os::UniqueFd(), 0};
    }
    struct stat status {};
    if (::fstat(file->get(), &status) != 0 || status.st_uid != ::geteuid() || (status.st_mode & 0077) != 0) {
        return storageError("Clipboard history permissions are unsafe");
    }
    if (status.st_size < 0 || std::cmp_greater(status.st_size, maxFileBytes)) {
        return fail(ErrorCode::CLIPBOARD_001, "Clipboard history exceeds its size limit", EFBIG);
    }
    return HistoryFile{std::move(*file), static_cast<std::size_t>(status.st_size)};
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Clipboard history allocation failed");
}

Result<void> ClipboardHistory::load(const std::filesystem::path& stateDirectory) {
    if (!options_.enabled || !options_.persist) {
        return {};
    }
    auto file = probe(stateDirectory);
    if (!file) {
        loadedFile_.clear();
        savedHash_.reset();
        return std::unexpected(file.error());
    }
    return load(stateDirectory, std::move(*file));
}

Result<void> ClipboardHistory::load(const std::filesystem::path& stateDirectory, HistoryFile file) try {
    if (!options_.enabled || !options_.persist) {
        return {};
    }
    loadedFile_.clear();
    savedHash_.reset();
    if (!stateDirectory.is_absolute()) {
        return storageError("Clipboard state directory must be absolute");
    }
    const auto path = stateDirectory / "clipboard.json";
    if (!file.descriptor) {
        entries_.clear();
        bytes_ = 0;
        loadedFile_ = path;
        return {};
    }
    // The caller reserved memory for the probed size: a file that grew since is refused (EFBIG).
    const auto raw = os::readFileBounded(file.descriptor.get(), std::min(file.size, maxFileBytes));
    if (!raw) {
        // Keep oversized or unreadable files in place and prevent a subsequent save.
        return std::unexpected(raw.error());
    }
    auto digest = os::hashContent(*raw);
    if (!digest) {
        return std::unexpected(digest.error());
    }
    auto invalidFile = [&]() -> Result<void> {
        const auto now = std::chrono::system_clock::now();
        const auto stamp = std::format("{:%Y%m%dT%H%M%SZ}-{}",
            std::chrono::floor<std::chrono::seconds>(now), now.time_since_epoch().count());
        auto archived = os::archiveInvalid(path, stamp, std::string_view(*raw), {maxFileBytes, 2});
        if (!archived) {
            return std::unexpected(archived.error());
        }
        loadedFile_ = path;
        savedHash_ = *digest;
        return storageError("Invalid clipboard history was preserved");
    };

    if (!detail::stringsWithin(*raw, maxHistoryTokenBytes)) {
        return invalidFile();
    }
    auto document = core::detail::BoundedJson::parse(*raw, 4, 3 + 4 * maxHistoryEntries);
    if (!document || !document->is_object() || document->size() != 2 ||
        !document->contains("schemaVersion") || !(*document)["schemaVersion"].is_number_integer() ||
        (*document)["schemaVersion"] != 1 || !document->contains("entries") ||
        !(*document)["entries"].is_array() || (*document)["entries"].size() > maxHistoryEntries) {
        return invalidFile();
    }
    ClipboardHistory restored(options_);
    const auto& entries = (*document)["entries"];
    for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
        if (!validEntry(*entry)) {
            return invalidFile();
        }
        const auto kind = (*entry)["kind"] == "text" ? HistoryKind::Text : HistoryKind::Png;
        const auto& encoded = (*entry)["bytes"].get_ref<const std::string&>();
        auto payload = decode(encoded, kind == HistoryKind::Text ? maxHistoryText : maxHistoryImage);
        if (!payload || (kind == HistoryKind::Png && !payload->starts_with(pngSignature))) {
            return invalidFile();
        }
        if ((kind == HistoryKind::Png && !options_.images) || options_.maxEntries == 0 ||
            payload->size() > options_.maxBytes) {
            continue;
        }
        auto inserted = restored.insert(kind, std::move(*payload));
        if (!inserted) {
            return std::unexpected(inserted.error());
        }
        if (*inserted) {
            restored.entries_.front().pinned = (*entry)["pinned"].get<bool>();
        }
    }
    loadedFile_ = path;
    savedHash_ = *digest;
    entries_ = std::move(restored.entries_);
    bytes_ = restored.bytes_;
    return {};
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Clipboard history allocation failed");
}

Result<void> ClipboardHistory::save() {
    return saveSnapshot(*this);
}

Result<void> ClipboardHistory::saveSnapshot(const ClipboardHistory& snapshot) try {
    if (!options_.enabled || !options_.persist) {
        return {};
    }
    if (loadedFile_.empty()) {
        return storageError("Load clipboard history before saving");
    }
    const auto raw = serialize(snapshot.entries_);
    auto digest = os::hashContent(raw);
    if (!digest) {
        return std::unexpected(digest.error());
    }
    auto saved = os::writeIfBaseHashMatches(loadedFile_, raw, savedHash_, maxFileBytes);
    if (saved || saved.error().outcome == ErrorOutcome::DurabilityUncertain) {
        savedHash_ = *digest;
    }
    return saved;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Clipboard history allocation failed");
}

} // namespace jgt::clipboard
