#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jgt/core/module.hpp>
#include <jgt/services/dbus.hpp>

namespace jgt::services {

enum class NotificationMode { Bridge, Server };
enum class NotificationUrgency : std::uint8_t { Low, Normal, Critical };

struct NotificationTarget {
    std::uint32_t id = 0;
    std::uint64_t revision = 0;
    bool operator==(const NotificationTarget&) const = default;
};

struct NotificationAction {
    std::string key;
    std::string label;
};

struct NotificationImage {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::uint8_t> rgba;
};

struct Notification {
    NotificationTarget target{};
    std::string appName;
    std::string appIcon; // Untrusted icon reference. The service does not resolve it.
    std::string summary;
    std::string body; // Plain text. Render as text only.
    std::vector<NotificationAction> actions;
    std::shared_ptr<const NotificationImage> image;
    NotificationUrgency urgency = NotificationUrgency::Normal;
    bool resident = false;
    bool transient = false;
    bool unread = true;
    bool showToast = true;
    bool stickyToast = false;
    bool expired = false;
};

struct NotificationState {
    NotificationMode mode = NotificationMode::Bridge;
    core::Availability availability = core::Availability::Unavailable;
    bool hasLocalModel = false; // Active server notifications in this session.
    bool doNotDisturb = false;
    std::size_t unreadCount = 0;
    std::vector<Notification> notifications;
    std::vector<Notification> history;
};

// Owns a dedicated session-bus connection. All calls and observations belong to the loop thread.
class NotificationService final : public core::Module {
public:
    explicit NotificationService(core::EventLoop&, NotificationMode = NotificationMode::Bridge,
                                 std::optional<std::string> address = {},
                                 core::MonotonicNow now = core::monoNow, bool initialDnd = false);
    ~NotificationService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;
    std::size_t matchCount() const noexcept;

    const core::Observable<NotificationState>& state() const noexcept;
    void markRead();
    Result<void> dismiss(NotificationTarget, core::MonoTime deadline);
    Result<void> dismissAll(core::MonoTime deadline);
    Result<void> invokeAction(NotificationTarget, std::string_view key, core::MonoTime deadline);
    // Bridge actions are asynchronous. Observe state for the result of a DND change.
    Result<void> toggleDoNotDisturb(core::MonoTime deadline);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
