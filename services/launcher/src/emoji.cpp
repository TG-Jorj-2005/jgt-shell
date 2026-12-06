#include <jgt/launcher/emoji.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <new>
#include <ranges>
#include <stdexcept>

#include "provider_support.hpp"
#include "text_support.hpp"

namespace jgt::launcher {
namespace detail { std::string_view emojiData() noexcept; }
namespace {

using namespace extensions;
constexpr std::size_t maxRows = 5000;
constexpr std::size_t maxGlyphBytes = 128;
constexpr std::size_t maxSearchBytes = 256;

struct Emoji {
    std::string glyph;
    std::string base;
    std::array<std::string_view, 4> namesAndKeywords;
    std::string searchable;
    bool variant = false;
};

std::string searchText(std::string_view text);

void appendPoint(std::string& text, std::uint32_t point) {
    if (point <= 0x7Fu) {
        text += static_cast<char>(point);
        return;
    }
    const unsigned tail = point <= 0x7FFu ? 1u : point <= 0xFFFFu ? 2u : 3u;
    constexpr std::array prefix{0u, 0xC0u, 0xE0u, 0xF0u};
    text += static_cast<char>(prefix[tail] | (point >> (tail * 6)));
    for (unsigned next = tail; next > 0; --next) {
        text += static_cast<char>(0x80u | ((point >> ((next - 1) * 6)) & 0x3Fu));
    }
}

bool parsePoints(Emoji& entry, std::string_view points) {
    unsigned count = 0;
    bool containsTone = false;
    for (auto part : points | std::views::split(' ')) {
        if (part.empty() || ++count > 32) {
            return false;
        }
        std::uint32_t point = 0;
        const auto token = std::string_view(part);
        const auto end = token.data() + token.size();
        const auto parsed = std::from_chars(token.data(), end, point, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end || point == 0 || point > 0x10FFFFu ||
            (point >= 0xD800u && point <= 0xDFFFu)) {
            return false;
        }
        appendPoint(entry.glyph, point);
        if (point >= 0x1F3FBu && point <= 0x1F3FFu) {
            containsTone = true;
        } else if (point != 0xFE0Fu) {
            appendPoint(entry.base, point);
        }
    }
    entry.variant = count > 1 && containsTone;
    return count != 0;
}

const std::vector<Emoji>& catalogue() {
    static const auto table = [] {
        std::vector<Emoji> data;
        for (auto line : detail::emojiData() | std::views::split('\n')) {
            if (line.empty()) {
                continue;
            }
            std::array<std::string_view, 5> fields{};
            std::size_t field = 0;
            for (auto column : std::string_view(line) | std::views::split('\t')) {
                if (field == fields.size()) {
                    throw std::invalid_argument("Invalid emoji table");
                }
                fields[field++] = std::string_view(column);
            }
            Emoji emoji;
            if (data.size() == maxRows || field != fields.size() || fields[1].empty() ||
                fields[3].empty() || !parsePoints(emoji, fields[0])) {
                throw std::invalid_argument("Invalid emoji table");
            }
            std::ranges::copy(fields | std::views::drop(1), emoji.namesAndKeywords.begin());
            if (!emoji.variant) {
                for (const auto text : emoji.namesAndKeywords) {
                    emoji.searchable += searchText(text);
                    emoji.searchable += '\0';
                }
            }
            data.push_back(std::move(emoji));
        }
        return data;
    }();
    return table;
}

std::string searchText(std::string_view text) {
    constexpr std::array<std::pair<std::string_view, char>, 14> letters{{
        {"ă", 'a'}, {"Ă", 'a'}, {"â", 'a'}, {"Â", 'a'}, {"î", 'i'}, {"Î", 'i'},
        {"ș", 's'}, {"Ș", 's'}, {"ş", 's'}, {"Ş", 's'},
        {"ț", 't'}, {"Ț", 't'}, {"ţ", 't'}, {"Ţ", 't'},
    }};
    std::string folded;
    folded.reserve(text.size());
    while (!text.empty()) {
        if (static_cast<unsigned char>(text.front()) < 128) {
            folded += detail::asciiLower(text.front());
            text.remove_prefix(1);
            continue;
        }
        const auto match = std::ranges::find_if(letters, [&](const auto& letter) {
            return text.starts_with(letter.first);
        });
        if (match != letters.end()) {
            folded += match->second;
            text.remove_prefix(match->first.size());
        } else {
            folded += text.front();
            text.remove_prefix(1);
        }
    }
    return folded;
}

LauncherResult resultFor(const Emoji& emoji, EmojiLanguage language) {
    auto label = emoji.glyph + " ";
    label += emoji.namesAndKeywords[language == EmojiLanguage::Romanian ? 2 : 0];
    return {emoji.glyph, std::move(label), {}, {}};
}

} // namespace

EmojiProvider::EmojiProvider(ClipboardWriter& clipboard, EmojiLanguage language, core::MonotonicNow now)
    : clipboard_(clipboard), language_(language), now_(now ? std::move(now) : core::monoNow) {}

Result<RequestHandle> EmojiProvider::query(LauncherQuery query, std::stop_token cancellation,
                                           Completion<LauncherResults> completion) try {
    if (!completion) {
        return fail(ErrorCode::EXT_001, "Emoji completion is required");
    }
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
        return std::unexpected(active.error());
    }
    LauncherResults results{query.id, {}};
    if (query.text.size() > maxSearchBytes || !detail::validUtf8(query.text) || query.maxResults == 0 ||
        query.maxResultBytes == 0) {
        return detail::deliver<LauncherResults>(completion, std::move(results));
    }
    const auto term = searchText(query.text);
    auto remaining = query.maxResultBytes;
    for (const auto& emoji : catalogue()) {
        if (results.entries.size() == query.maxResults || remaining == 0) {
            break;
        }
        if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
            return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
        }
        if (emoji.variant || (!term.empty() && emoji.glyph != query.text && !emoji.searchable.contains(term))) {
            continue;
        }
        auto entry = resultFor(emoji, language_);
        const auto bytes = detail::resultBytes(entry);
        if (bytes <= remaining) {
            remaining -= bytes;
            results.entries.push_back(std::move(entry));
        }
    }
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
        return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
    }
    return detail::deliver<LauncherResults>(completion, std::move(results));
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Emoji query allocation failed");
} catch (...) {
    return fail(ErrorCode::EXT_001, "Emoji table is unavailable");
}

Result<RequestHandle> EmojiProvider::activate(LauncherResultId id, ActionContext context,
                                              Completion<ActionReceipt> completion) try {
    if (!completion) {
        return fail(ErrorCode::EXT_001, "Emoji completion is required");
    }
    if (auto active = detail::checkDeadline(now_, context.deadline); !active) {
        return std::unexpected(active.error());
    }
    if (id.empty() || id.size() > maxGlyphBytes || !std::ranges::contains(catalogue(), id, &Emoji::glyph)) {
        return detail::deliver<ActionReceipt>(completion, fail(ErrorCode::LAUNCHER_003, "Emoji is unavailable"));
    }
    if (auto active = detail::checkDeadline(now_, context.deadline); !active) {
        return detail::deliver<ActionReceipt>(completion, std::unexpected(active.error()));
    }
    if (auto copied = clipboard_.writeText(id, context.deadline); !copied) {
        return detail::deliver<ActionReceipt>(completion, std::unexpected(copied.error()));
    }
    return detail::deliver<ActionReceipt>(completion, ActionReceipt::Accepted);
} catch (...) {
    return fail(ErrorCode::EXT_001, "Emoji activation failed");
}

Result<std::vector<LauncherResult>> EmojiProvider::variants(std::string_view base) const try {
    std::vector<LauncherResult> result;
    if (base.empty() || base.size() > maxGlyphBytes) {
        return result;
    }
    const auto& data = catalogue();
    const auto found = std::ranges::find(data, base, &Emoji::glyph);
    if (found != data.end() && !found->variant) {
        for (const auto& emoji : data) {
            if (emoji.variant && emoji.base == found->base) {
                result.push_back(resultFor(emoji, language_));
            }
        }
    }
    return result;
} catch (...) {
    return fail(ErrorCode::EXT_001, "Emoji variants are unavailable");
}

} // namespace jgt::launcher
