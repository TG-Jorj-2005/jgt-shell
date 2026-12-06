#include <jgt/desktop/notification_views.hpp>

#include <algorithm>
#include <ranges>

namespace jgt::desktop {
namespace {

using namespace engine;
using namespace services;

std::unique_ptr<Button> button(const TextShaper& shaper, Style style, std::string label,
                               std::function<void()> action) {
    auto result = std::make_unique<Button>(std::move(action));
    result->setStyle(style.button());
    result->setPadding({8, 5, 8, 5});
    auto text = style.label("label");
    text.ellipsize = true;
    result->append(std::make_unique<Label>(shaper, std::move(label), text));
    return result;
}

void text(Node& node, const TextShaper& shaper, Style style, const Notification& notification,
          unsigned lines) {
    auto summary = style.label("label");
    summary.ellipsize = true;
    node.append(std::make_unique<Label>(shaper, notification.summary, summary));
    if (notification.body.empty()) return;
    auto body = style.label("body", "textMuted");
    body.multiline = true;
    body.ellipsize = true;
    body.maxLines = lines;
    node.append(std::make_unique<Label>(shaper, notification.body, body));
}

std::unique_ptr<Box> column(float padding = 8) {
    auto box = std::make_unique<Box>(Direction::Column);
    box->setPadding({padding, padding, padding, padding});
    box->setSpacing(6);
    return box;
}

class Center final : public Container {
public:
    Center(ScrollView& scroll, std::function<void()> close) : scroll_(scroll), close_(std::move(close)) {
        setFocusable(true);
    }

    void reveal(const Node* focus) {
        if (!focus) return;
        const auto height = focus->bounds().height;
        float y = 0;
        while (focus && focus != &scroll_) {
            y += focus->bounds().y;
            focus = focus->parent();
        }
        if (!focus) return;
        auto offset = scroll_.scrollOffset();
        if (y < 0) offset.y += y;
        else if (y + height > scroll_.bounds().height) offset.y += y + height - scroll_.bounds().height;
        scroll_.scrollTo(offset);
    }

private:
    bool onInput(const InputEvent& input) override {
        const auto* key = std::get_if<KeyEvent>(&input);
        if (!key || !key->down || key->keysym != 0xff1b) return false;
        close_();
        return true;
    }
    ScrollView& scroll_;
    std::function<void()> close_;
};

} // namespace

void ToastStack::update(const services::NotificationState& state, bool enabled) {
    using namespace std::chrono_literals;
    std::vector<Entry> next;
    next.reserve(state.notifications.size());
    const auto now = now_();
    for (const auto& item : state.notifications) {
        const auto existing = std::ranges::find(entries_, item.target, &Entry::target);
        next.push_back({item.target, existing == entries_.end()
            ? (item.stickyToast ? std::nullopt : std::optional(core::deadlineAfter(4s, now)))
            : existing->expires, enabled && item.showToast &&
                (!state.doNotDisturb || item.urgency == services::NotificationUrgency::Critical)});
    }
    entries_ = std::move(next);
}

std::vector<services::NotificationTarget> ToastStack::visible() const {
    std::vector<services::NotificationTarget> result;
    const auto now = now_();
    for (const auto& item : entries_ | std::views::reverse) {
        if (item.eligible && (!item.expires || now < *item.expires)) result.push_back(item.target);
        if (result.size() == capacity) break;
    }
    return result;
}

std::optional<core::MonoTime> ToastStack::deadline() const {
    std::optional<core::MonoTime> result;
    const auto now = now_();
    for (const auto& item : entries_) {
        if (item.eligible && item.expires && *item.expires > now && (!result || *item.expires < *result))
            result = item.expires;
    }
    return result;
}

std::unique_ptr<engine::Node> notificationToasts(const TextShaper& shaper, Style style,
    const NotificationState& state, std::span<const NotificationTarget> targets, NotificationAction action) {
    auto rows = column(0);
    for (const auto& target : targets) {
        const auto item = std::ranges::find(state.notifications, target, &Notification::target);
        if (item == state.notifications.end()) continue;
        std::unique_ptr<Node> card;
        if (std::ranges::contains(item->actions, "default", &services::NotificationAction::key)) {
            auto button = std::make_unique<Button>([action, target] { action(target, "default"); });
            button->setDirection(Direction::Column);
            button->setStyle(style.button());
            button->setPadding({8, 8, 8, 8});
            button->setSpacing(6);
            text(*button, shaper, style, *item, 2);
            card = std::move(button);
        } else {
            auto panel = std::make_unique<Container>();
            panel->setStyle(style.panel());
            auto body = column();
            text(*body, shaper, style, *item, 2);
            panel->append(std::move(body));
            card = std::move(panel);
        }
        Constraints bounds;
        bounds.min.height = bounds.max.height = 92;
        card->setSizeLimits(bounds);
        rows->append(std::move(card));
    }
    return rows;
}

std::unique_ptr<engine::Node> notificationCenter(const TextShaper& shaper, Style style,
    const NotificationState& state, NotificationAction action, std::function<void()> dismissAll,
    std::function<void()> close) {
    auto scroll = std::make_unique<ScrollView>();
    auto panel = std::make_unique<Center>(*scroll, close);
    panel->setStyle(style.panel());
    auto content = column();
    auto header = std::make_unique<Box>();
    header->setSpacing(6);
    header->append(button(shaper, style, "Close", std::move(close)));
    if (state.availability == core::Availability::Available)
        header->append(button(shaper, style, "Dismiss all", std::move(dismissAll)));
    content->append(std::move(header));
    scroll->setFlexGrow(1);
    auto entries = column(0);
    if (state.notifications.empty() && state.history.empty()) {
        const char* message = state.availability != core::Availability::Available
            ? "Notifications unavailable" : state.hasLocalModel ? "No notifications" : "History unavailable";
        entries->append(std::make_unique<Label>(shaper, message, style.label("body")));
    }
    const auto appendEntry = [&](const auto& item) {
        auto row = column(4);
        text(*row, shaper, style, item, 3);
        for (const auto& itemAction : item.actions) {
            row->append(button(shaper, style, itemAction.label, [action, target = item.target, key = itemAction.key] {
                action(target, key);
            }));
        }
        row->append(button(shaper, style, "Dismiss", [action, target = item.target] { action(target, {}); }));
        entries->append(std::move(row));
    };
    for (const auto& item : state.notifications | std::views::reverse) appendEntry(item);
    for (const auto& item : state.history | std::views::reverse) appendEntry(item);
    scroll->append(std::move(entries));
    content->append(std::move(scroll));
    panel->append(std::move(content));
    return panel;
}

void revealNotificationFocus(engine::SceneRoot& scene) {
    static_cast<Center&>(scene.node()).reveal(scene.find(scene.focused()));
}

} // namespace jgt::desktop
