#include "model.hpp"

#include <algorithm>
#include <array>

namespace jgt::services::notifications {
namespace {

using namespace std::chrono_literals;

constexpr bool asciiLetter(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

std::optional<core::MonoTime> expiration(std::int32_t timeout, NotificationUrgency value,
                                        core::MonoTime now) noexcept {
    if (timeout == 0 || (timeout == -1 && value == NotificationUrgency::Critical)) return {};
    return core::deadlineAfter(timeout < 0 ? 5s : std::chrono::milliseconds(timeout), now);
}

} // namespace

bool validText(std::string_view text, std::size_t limit) noexcept {
    if (text.size() > limit) return false;
    for (std::size_t offset = 0; offset < text.size();) {
        const auto first = static_cast<unsigned char>(text[offset++]);
        if (first < 0x80) {
            if (first == 0) return false;
            continue;
        }
        if (first < 0xC2 || first > 0xF4) return false;
        const std::size_t count = first < 0xE0 ? 1 : first < 0xF0 ? 2 : 3;
        if (text.size() - offset < count) return false;
        const auto second = static_cast<unsigned char>(text[offset]);
        if ((first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0) ||
            (first == 0xF0 && second < 0x90) || (first == 0xF4 && second >= 0x90)) return false;
        for (std::size_t i = 0; i < count; ++i) {
            if ((static_cast<unsigned char>(text[offset++]) & 0xC0u) != 0x80u) return false;
        }
    }
    return true;
}

std::string_view truncateText(std::string_view text, std::size_t limit) noexcept {
    if (text.size() <= limit) return text;
    auto size = limit;
    while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u) --size;
    return text.substr(0, size);
}

Result<std::string> plainBody(std::string_view text) {
    if (!validText(text, maxWireBodyBytes)) return invalid();
    constexpr std::array<std::pair<std::string_view, char>, 5> entities{{
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&apos;", '\''}, {"&quot;", '"'},
    }};
    std::string plain;
    plain.reserve(text.size());
    while (!text.empty()) {
        if (text.starts_with("<!--")) {
            const auto end = text.find("-->", 4);
            if (end == text.npos) return invalid();
            text.remove_prefix(end + 3);
            continue;
        }
        if (text.starts_with('<')) {
            const std::size_t start = text.starts_with("</") ? 2 : 1;
            if (start < text.size() && asciiLetter(text[start])) {
                char quote = 0;
                std::size_t end = start + 1;
                for (; end < text.size(); ++end) {
                    const char ch = text[end];
                    if (quote) {
                        if (ch == quote) quote = 0;
                    } else if (ch == '"' || ch == '\'') {
                        quote = ch;
                    } else if (ch == '>') {
                        break;
                    } else if (ch == '<') {
                        return invalid();
                    }
                }
                if (end == text.size()) return invalid();
                text.remove_prefix(end + 1);
                continue;
            }
        }
        if (text.starts_with('&')) {
            const auto entity = std::ranges::find_if(entities,
                [&](const auto& entry) { return text.starts_with(entry.first); });
            if (entity != entities.end()) {
                plain.push_back(entity->second);
                text.remove_prefix(entity->first.size());
                continue;
            }
        }
        plain.push_back(text.front());
        text.remove_prefix(1);
    }
    plain.resize(truncateText(plain, maxBodyBytes).size());
    return plain;
}

Result<std::shared_ptr<const NotificationImage>> decodeImage(const ImageData& input) {
    if (input.width < 1 || input.width > 512 || input.height < 1 || input.height > 512 ||
        input.bitsPerSample != 8 || input.channels != (input.alpha ? 4 : 3) ||
        input.rowstride < input.width * input.channels || input.rowstride > 512 * 4) return invalid();
    const auto stride = static_cast<std::size_t>(input.rowstride);
    const auto width = static_cast<std::size_t>(input.width);
    const auto height = static_cast<std::size_t>(input.height);
    const auto channels = static_cast<std::size_t>(input.channels);
    if (input.bytes.size() != (height - 1) * stride + width * channels) return invalid();
    auto image = std::make_shared<NotificationImage>(NotificationImage{
        static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
        std::vector<std::uint8_t>(width * height * 4)});
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto in = y * stride + x * channels;
            const auto out = (y * width + x) * 4;
            std::copy_n(input.bytes.data() + in, channels, image->rgba.data() + out);
            if (!input.alpha) image->rgba[out + 3] = 255;
        }
    }
    return image;
}

Result<NotificationUrgency> urgency(std::uint8_t raw) noexcept {
    if (raw > static_cast<std::uint8_t>(NotificationUrgency::Critical)) return invalid();
    return static_cast<NotificationUrgency>(raw);
}

bool allowsToast(bool dnd, NotificationUrgency value) noexcept {
    return !dnd || value == NotificationUrgency::Critical;
}

Model::Model(core::MonotonicNow now)
    : now_(std::move(now)), admission_(admissionBurst, admissionRefill, now_()) {}

bool Model::admit(std::string_view sender) {
    const auto now = now_();
    auto it = rates_.find(sender);
    if (it == rates_.end()) {
        if (rates_.size() == maxNotifications) {
            std::erase_if(rates_, [&](const auto& entry) {
                return now >= core::deadlineAfter(60s, entry.second.lastSeen);
            });
        }
        // A new slot is created only with a global token, so connection churn cannot cycle
        // the table faster than the shared budget. A fresh bucket always has its first token.
        if (rates_.size() == maxNotifications || !admission_.tryConsume(now)) return false;
        it = rates_.emplace(std::string(sender), SenderRate{core::TokenBucket(12, 500ms, now), now}).first;
        return it->second.bucket.tryConsume(now);
    }
    it->second.lastSeen = now;
    // The sender's own bucket is checked first: a sender over its budget cannot drain the
    // global budget that bounds the work of all senders together.
    return it->second.bucket.tryConsume(now) && admission_.tryConsume(now);
}

void Model::senderDisconnected(std::string_view sender) noexcept {
    rates_.erase(sender);
}

Result<Receipt> Model::notify(std::string_view sender, std::uint32_t replaces, Notification value,
                              std::int32_t timeoutMs) {
    if (timeoutMs < -1) return invalid();
    auto existing = std::ranges::find_if(records_, [&](const Record& record) {
        return record.notification.target.id == replaces && record.sender == sender;
    });
    if (value.image) {
        constexpr std::size_t maxImageBytes = 32 * 1024 * 1024;
        auto bytes = value.image->rgba.size();
        const auto removed = existing == records_.end() && records_.size() == maxNotifications
            ? records_.begin() : existing;
        for (auto it = records_.begin(); it != records_.end(); ++it) {
            if (it != removed && it->notification.image) bytes += it->notification.image->rgba.size();
        }
        if (bytes > maxImageBytes) return fail(ErrorCode::CORE_003, "Notification image budget exhausted");
    }
    Receipt receipt{};
    if (existing != records_.end()) {
        receipt.id = replaces;
    } else {
        do {
            if (++lastId_ == 0) ++lastId_;
        } while (std::ranges::any_of(records_, [&](const Record& record) {
            return record.notification.target.id == lastId_;
        }));
        receipt.id = lastId_;
    }
    value.target = {receipt.id, ++revision_};
    const auto expires = expiration(timeoutMs, value.urgency, now_());
    value.stickyToast = !expires;
    Record record{std::move(value), std::string(sender), expires};
    if (existing != records_.end()) {
        *existing = std::move(record);
    } else if (records_.size() == maxNotifications) {
        receipt.evicted = std::move(records_.front());
        records_.erase(records_.begin());
        records_.push_back(std::move(record));
    } else {
        records_.push_back(std::move(record));
    }
    return receipt;
}

Record* Model::find(NotificationTarget target) noexcept {
    auto entry = std::ranges::find(records_, target, [](const auto& r) { return r.notification.target; });
    return entry == records_.end() ? nullptr : &*entry;
}

std::optional<Record> Model::close(std::uint32_t id, std::string_view sender) {
    auto entry = std::ranges::find_if(records_, [&](const Record& record) {
        return record.notification.target.id == id && (sender.empty() || sender == record.sender);
    });
    if (entry == records_.end()) return {};
    auto record = std::move(*entry);
    records_.erase(entry);
    return record;
}

std::vector<Record> Model::closeAll() noexcept { return std::exchange(records_, {}); }

std::vector<Record> Model::expire() {
    const auto now = now_();
    std::vector<Record> expired;
    for (auto it = records_.begin(); it != records_.end();) {
        if (it->expires && *it->expires <= now) {
            if (expired.empty()) expired.reserve(records_.size());
            if (!it->notification.transient) {
                constexpr std::size_t historyLimit = 64;
                auto item = it->notification;
                item.actions.clear();
                item.image.reset();
                item.showToast = false;
                item.expired = true;
                if (history_.size() == historyLimit) history_.erase(history_.begin());
                history_.push_back(std::move(item));
            }
            expired.push_back(std::move(*it));
            it = records_.erase(it);
        } else {
            ++it;
        }
    }
    return expired;
}

std::optional<core::MonoTime> Model::nextExpiry() const noexcept {
    std::optional<core::MonoTime> next;
    for (const auto& record : records_) {
        if (record.expires && (!next || *record.expires < *next)) next = record.expires;
    }
    return next;
}

NotificationState Model::snapshot(NotificationMode mode, bool available) const {
    NotificationState state;
    state.mode = mode;
    state.availability = available ? core::Availability::Available : core::Availability::Unavailable;
    state.hasLocalModel = available && mode == NotificationMode::Server;
    state.doNotDisturb = available && dnd;
    if (!state.hasLocalModel) return state;
    state.history = history_;
    for (const auto& item : history_) state.unreadCount += static_cast<std::size_t>(item.unread);
    state.notifications.reserve(records_.size());
    for (const auto& record : records_) {
        auto& value = state.notifications.emplace_back(record.notification);
        state.unreadCount += static_cast<std::size_t>(value.unread);
        value.showToast = allowsToast(dnd, value.urgency);
    }
    return state;
}

bool Model::markRead() noexcept {
    bool changed = false;
    for (auto& item : history_) changed |= std::exchange(item.unread, false);
    for (auto& item : records_) changed |= std::exchange(item.notification.unread, false);
    return changed;
}

bool Model::dismissExpired(NotificationTarget target) noexcept {
    return std::erase_if(history_, [&](const auto& item) { return item.target == target; }) != 0;
}

void Model::clear() noexcept {
    history_.clear();
    records_.clear();
    rates_.clear();
}

} // namespace jgt::services::notifications
