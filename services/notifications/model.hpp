#pragma once

#include <map>
#include <span>

#include <jgt/core/token_bucket.hpp>
#include <jgt/services/notifications.hpp>

namespace jgt::services::notifications {

constexpr std::size_t maxNotifications = 256;
constexpr int admissionBurst = 64;
constexpr auto admissionRefill = std::chrono::milliseconds(20);
constexpr std::size_t maxActions = 16;
constexpr std::size_t maxActionKeyBytes = 128;
constexpr std::size_t maxHints = 32;

inline auto invalid() noexcept {
    return fail(ErrorCode::DBUS_003, "Invalid notification payload");
}

bool validText(std::string_view text, std::size_t limit) noexcept;
// Display text longer than the limit is cut at a code-point boundary instead of rejected.
std::string_view truncateText(std::string_view text, std::size_t limit) noexcept;
inline constexpr std::size_t maxBodyBytes = 4096;
inline constexpr std::size_t maxWireBodyBytes = 64 * 1024;
// Strips markup from a body of at most maxWireBodyBytes, then truncates the plain text to maxBodyBytes.
Result<std::string> plainBody(std::string_view text);

struct ImageData {
    std::int32_t width;
    std::int32_t height;
    std::int32_t rowstride;
    bool alpha;
    std::int32_t bitsPerSample;
    std::int32_t channels;
    std::span<const std::uint8_t> bytes;
};
Result<std::shared_ptr<const NotificationImage>> decodeImage(const ImageData&);
Result<NotificationUrgency> urgency(std::uint8_t raw) noexcept;
bool allowsToast(bool dnd, NotificationUrgency urgency) noexcept;

enum class CloseReason : std::uint32_t { Expired = 1, Dismissed, Client, Undefined };

struct Record {
    Notification notification;
    std::string sender;
    std::optional<core::MonoTime> expires;
};

struct Receipt {
    std::uint32_t id;
    std::optional<Record> evicted;
};

class Model {
public:
    explicit Model(core::MonotonicNow now);
    bool admit(std::string_view sender);
    void senderDisconnected(std::string_view sender) noexcept;
    Result<Receipt> notify(std::string_view sender, std::uint32_t replaces, Notification notification,
                           std::int32_t timeoutMs);
    Record* find(NotificationTarget) noexcept;
    std::optional<Record> close(std::uint32_t id, std::string_view sender = {});
    std::vector<Record> closeAll() noexcept;
    std::vector<Record> expire();
    std::optional<core::MonoTime> nextExpiry() const noexcept;
    NotificationState snapshot(NotificationMode, bool available) const;
    bool markRead() noexcept;
    bool dismissExpired(NotificationTarget) noexcept;
    void clearHistory() noexcept { history_.clear(); }
    void clear() noexcept;
    bool dnd = false;

private:
    struct SenderRate {
        core::TokenBucket bucket;
        core::MonoTime lastSeen;
    };
    core::MonotonicNow now_;
    core::TokenBucket admission_;
    std::vector<Record> records_;
    std::vector<Notification> history_;
    std::map<std::string, SenderRate, std::less<>> rates_;
    std::uint64_t revision_ = 0;
    std::uint32_t lastId_ = 0;
};

} // namespace jgt::services::notifications
