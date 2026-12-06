#pragma once

#include <jgt/desktop/views.hpp>
#include <jgt/services/notifications.hpp>

namespace jgt::desktop {

class ToastStack {
public:
    static constexpr std::size_t capacity = 4;
    explicit ToastStack(core::MonotonicNow now = core::monoNow) : now_(std::move(now)) {}
    void update(const services::NotificationState&, bool enabled);
    std::vector<services::NotificationTarget> visible() const;
    std::optional<core::MonoTime> deadline() const;

private:
    struct Entry {
        services::NotificationTarget target;
        std::optional<core::MonoTime> expires;
        bool eligible;
    };
    core::MonotonicNow now_;
    std::vector<Entry> entries_;
};

using NotificationAction = std::function<void(services::NotificationTarget, std::string_view)>;
std::unique_ptr<engine::Node> notificationToasts(const engine::TextShaper&, Style,
    const services::NotificationState&, std::span<const services::NotificationTarget>, NotificationAction);
std::unique_ptr<engine::Node> notificationCenter(const engine::TextShaper&, Style,
    const services::NotificationState&, NotificationAction, std::function<void()> dismissAll,
    std::function<void()> close);
void revealNotificationFocus(engine::SceneRoot&);

} // namespace jgt::desktop
