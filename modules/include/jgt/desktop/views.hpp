#pragma once

#include <chrono>
#include <map>

#include <jgt/config/config.hpp>
#include <jgt/desktop/control_center.hpp>
#include <jgt/engine/widgets.hpp>
#include <jgt/extensions/widget_registry.hpp>
#include <jgt/platform/compositor.hpp>
#include <jgt/theme/theme.hpp>

namespace jgt::desktop {

struct ToggleCalendar {};
struct CloseCalendar {};
struct ToggleControlCenter {};
struct ToggleNotifications {};
class MediaWidget;
using Intent = std::variant<platform::FocusWorkspace, platform::FocusWindow,
                            ToggleCalendar, CloseCalendar, ToggleControlCenter, ToggleNotifications>;
using IntentSink = std::function<void(Intent)>;

struct Accessibility {
    float textScale = 1.0F; // Clamped to 0.75..2.0.
    bool highContrast = false;
    bool operator==(const Accessibility&) const = default;
};

// Copies share one immutable theme, so a Style outlives a theme switch in the engine.
class Style {
public:
    explicit Style(const theme::Theme& theme, Accessibility = {});
    explicit Style(std::shared_ptr<const theme::ThemeSnapshot>, Accessibility = {});
    engine::Color color(std::string_view token) const;
    float metric(const char* group, const char* token) const;
    engine::LabelStyle label(const char* role, const char* color = "text") const;
    engine::PanelStyle panel() const;
    engine::ButtonStyle button(bool active = false, bool focused = false) const;
    void apply(engine::SceneRoot&, bool reducedMotion) const;
    const theme::Theme& theme() const noexcept { return *theme_; }
    const Accessibility& accessibility() const noexcept { return accessibility_; }

private:
    std::shared_ptr<const theme::Theme> theme_;
    Accessibility accessibility_;
};

std::optional<engine::Color> parseColor(std::string_view hex);
std::chrono::system_clock::duration untilClockBoundary(
    std::chrono::system_clock::time_point now, bool seconds);
std::chrono::year_month_day localDate(std::chrono::system_clock::time_point now);

enum class PrivacyState { Unknown, None, Active };
PrivacyState capturePrivacy(const platform::CompositorSnapshot*);

struct RefusedBarWidget {
    std::string_view id;
    extensions::WidgetRefusalReason reason;
};

class Bar final : public engine::Container {
public:
    static Result<std::unique_ptr<Bar>> create(const engine::TextShaper&, Style, IntentSink,
                                               const config::ConfigSnapshot::Bar& = {},
                                               ControlSink = {});
    void updateControls(const ControlSnapshots&);
    bool mediaVisible() const noexcept;
    void update(const platform::CompositorSnapshot*, std::string_view output);
    void setNotifications(bool available, std::optional<std::size_t> unread);
    void setTime(std::chrono::system_clock::time_point now);
    bool hasClock() const noexcept { return clock_ != nullptr; }
    std::span<const std::string_view> widgets() const noexcept { return widgets_; }
    std::span<const RefusedBarWidget> refused() const noexcept { return refused_; }
    std::optional<PrivacyState> privacyState() const noexcept { return privacyState_; }
    bool privacyVisible() const noexcept { return privacy_ && privacy_->visible(); }
    engine::LogicalRect clockBounds() const noexcept;
    std::size_t workspaceCount() const noexcept;
    float appLabelWidth() const noexcept;
    bool pressClock(engine::LogicalPoint);

private:
    Bar(const engine::TextShaper&, Style, IntentSink, const config::ConfigSnapshot::Bar&, ControlSink);
    Result<void> build(std::span<const config::BarWidget> order);
    std::unique_ptr<engine::Node> makeWidget(config::BarWidget);
    void updateWorkspaces(const platform::CompositorSnapshot*, std::string_view output);
    struct Pill {
        platform::WorkspaceId id;
        std::uint32_t index;
        bool active;
        bool focused;
        bool operator==(const Pill&) const = default;
    };
    const engine::TextShaper& shaper_;
    Style style_;
    IntentSink emit_;
    ControlSink controls_;
    MediaWidget* media_ = nullptr;
    engine::Label* audio_ = nullptr;
    bool showDate_;
    bool showSeconds_;
    engine::Box* workspaces_ = nullptr;
    engine::Button* clockButton_ = nullptr;
    engine::Label* clock_ = nullptr;
    engine::Label* app_ = nullptr;
    engine::Label* notifications_ = nullptr;
    engine::Label* privacy_ = nullptr;
    std::optional<PrivacyState> privacyState_;
    std::vector<std::string_view> widgets_;
    std::vector<RefusedBarWidget> refused_;
    std::vector<Pill> pills_;
};

struct DockApp {
    std::string appId;
    std::optional<platform::WindowId> target;
    bool focused = false;
    bool operator==(const DockApp&) const = default;
};

class DockModel {
public:
    std::vector<DockApp> update(const platform::CompositorSnapshot*,
                               std::span<const std::string> pinned);

private:
    std::uint64_t generation_ = 0;
    std::uint64_t sequence_ = 0;
    std::map<std::uint64_t, std::uint64_t> focusOrder_;
};

class Dock final : public engine::Container {
public:
    Dock(const engine::TextShaper&, Style, IntentSink, bool vertical = false);
    void update(const std::vector<DockApp>&);
    std::size_t appCount() const noexcept;

private:
    const engine::TextShaper& shaper_;
    Style style_;
    IntentSink emit_;
    engine::Box* row_;
    std::vector<DockApp> apps_;
};

struct CalendarGrid {
    unsigned firstWeekday; // Monday is zero.
    unsigned days;
};
CalendarGrid calendarGrid(std::chrono::year_month);

class CalendarPopup final : public engine::Container {
public:
    CalendarPopup(const engine::TextShaper&, Style, IntentSink, std::chrono::year_month_day today);
    std::chrono::year_month month() const noexcept { return month_; }
    void setToday(std::chrono::year_month_day);

protected:
    bool onInput(const engine::InputEvent&) override;

private:
    void rebuild();
    const engine::TextShaper& shaper_;
    Style style_;
    IntentSink emit_;
    std::chrono::year_month_day today_;
    std::chrono::year_month month_;
};

} // namespace jgt::desktop
