#pragma once

#include <chrono>
#include <map>

#include <jgt/engine/widgets.hpp>
#include <jgt/platform/compositor.hpp>
#include <jgt/theme/theme.hpp>

namespace jgt::desktop {

struct ToggleCalendar {};
struct CloseCalendar {};
using Intent = std::variant<platform::FocusWorkspace, platform::FocusWindow,
                            ToggleCalendar, CloseCalendar>;
using IntentSink = std::function<void(Intent)>;

class Style {
public:
    explicit Style(const theme::Theme& theme) : theme_(theme) {}
    engine::Color color(std::string_view token) const;
    float metric(const char* group, const char* token) const;
    engine::LabelStyle label(const char* role, const char* color = "text") const;
    engine::PanelStyle panel() const;
    engine::ButtonStyle button(bool active = false, bool focused = false) const;
    void apply(engine::SceneRoot&, bool reducedMotion) const;

private:
    const theme::Theme& theme_;
};

std::optional<engine::Color> parseColor(std::string_view hex);
std::chrono::system_clock::duration untilClockBoundary(
    std::chrono::system_clock::time_point now, bool seconds);
std::chrono::year_month_day localDate(std::chrono::system_clock::time_point now);

class Bar final : public engine::Container {
public:
    Bar(const engine::TextShaper&, Style, IntentSink);
    void update(const platform::CompositorSnapshot*, std::string_view output);
    void setTime(std::chrono::system_clock::time_point now, bool seconds);
    engine::LogicalRect clockBounds() const noexcept;
    std::size_t workspaceCount() const noexcept;
    float appLabelWidth() const noexcept;
    bool pressClock(engine::LogicalPoint);

private:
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
    engine::Box* workspaces_;
    engine::Button* clockButton_;
    engine::Label* clock_;
    engine::Label* app_;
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
    Dock(const engine::TextShaper&, Style, IntentSink);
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
