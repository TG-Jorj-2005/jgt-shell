#include <jgt/desktop/views.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <ctime>
#include <set>

namespace jgt::desktop {
namespace {
using namespace engine;
using namespace std::chrono;

std::tm localTime(system_clock::time_point now) {
    auto time = system_clock::to_time_t(floor<seconds>(now));
    std::tm local{};
    localtime_r(&time, &local);
    return local;
}

std::unique_ptr<Label> label(const TextShaper& shaper, std::string text, LabelStyle style) {
    return std::make_unique<Label>(shaper, std::move(text), std::move(style));
}

void clear(Node& node) {
    while (!node.children().empty()) {
        node.detach(*node.children().back());
    }
}

std::string letterTile(std::string_view id) {
    const auto index = id.find_last_of('.');
    const auto name = index != id.npos && index + 1 < id.size() ? id.substr(index + 1) : id;
    const auto first = static_cast<unsigned char>(name.front());
    if (first < 0x80) {
        const auto letter = first >= 'a' && first <= 'z' ? first - 'a' + 'A' : first;
        return std::string(1, static_cast<char>(letter));
    }
    const auto bytes = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    return std::string(name.substr(0, static_cast<std::size_t>(bytes)));
}

std::unique_ptr<Stack> centered(std::unique_ptr<Node> child) {
    auto stack = std::make_unique<Stack>();
    stack->setAlignment(CrossAlign::Center, CrossAlign::Center);
    stack->append(std::move(child));
    return stack;
}
} // namespace

std::optional<engine::Color> parseColor(std::string_view hex) {
    if ((hex.size() != 7 && hex.size() != 9) || hex.front() != '#') {
        return {};
    }
    std::array<float, 4> components{0, 0, 0, 1};
    for (std::size_t i = 0; i < (hex.size() - 1) / 2; ++i) {
        unsigned byte = 0;
        const auto* start = hex.data() + 1 + 2 * i;
        const auto [end, error] = std::from_chars(start, start + 2, byte, 16);
        if (error != std::errc{} || end != start + 2) {
            return {};
        }
        components[i] = static_cast<float>(byte) / 255.0F;
    }
    return Color::fromStraight(components[0], components[1], components[2], components[3]);
}

engine::Color Style::color(std::string_view token) const {
    const auto& colors = theme_.tokens.at("colour");
    auto it = colors.find(std::string(token));
    if (it == colors.end()) {
        it = colors.find("text");
    }
    return parseColor(it->get_ref<const std::string&>()).value_or(Color::fromStraight(1, 1, 1, 1));
}

float Style::metric(const char* group, const char* token) const {
    return theme_.tokens.at(group).at(token).get<float>();
}

engine::LabelStyle Style::label(const char* role, const char* token) const {
    const auto& typography = theme_.tokens.at("typography");
    const auto& settings = typography.at("roles").at(role);
    return {token, typography.at("families").at(0).get<std::string>(),
            settings.at("size").get<float>(), settings.at("weight").get<int>(), false, true, 1};
}

engine::PanelStyle Style::panel() const {
    auto fill = color("surface");
    const auto opacity = metric("opacity", "panel");
    fill = fill.withOpacity(opacity);
    return {fill, color("border"), metric("border", "width"), metric("geometry", "panelRadius")};
}

engine::ButtonStyle Style::button(bool active, bool focused) const {
    const auto fill = focused ? color("accent") : active ? color("raised") : color("surface");
    const auto overlay = [fill, tint = color(focused ? "onAccent" : "text")](float amount) {
        return Color{fill.r * (1 - amount) + tint.r * amount,
                     fill.g * (1 - amount) + tint.g * amount,
                     fill.b * (1 - amount) + tint.b * amount, fill.a};
    };
    return {fill, overlay(metric("interaction", "hover")), overlay(metric("interaction", "pressed")),
            color("raised"), color("focus"), metric("geometry", "radius"), metric("border", "focusWidth")};
}

void Style::apply(engine::SceneRoot& scene, bool reducedMotion) const {
    scene.setColorResolver([style = *this](std::string_view token) { return style.color(token); });
    scene.setReducedMotion(reducedMotion);
}

system_clock::duration untilClockBoundary(system_clock::time_point now, bool showSeconds) {
    if (showSeconds) {
        return floor<seconds>(now) + seconds(1) - now;
    }
    return floor<minutes>(now) + minutes(1) - now;
}

year_month_day localDate(system_clock::time_point now) {
    const auto local = localTime(now);
    return year(local.tm_year + 1900) / (local.tm_mon + 1) / local.tm_mday;
}

Bar::Bar(const TextShaper& shaper, Style style, IntentSink emit)
    : shaper_(shaper), style_(style), emit_(std::move(emit)) {
    setStyle(style_.panel());
    setClipToBounds(true);
    const auto gap = style_.metric("spacing", "sm");
    auto row = std::make_unique<Box>();
    row->setSpacing(gap);
    row->setPadding({gap, 0, gap, 0});
    row->setAlignment(MainAlign::Start, CrossAlign::Center);

    auto scroll = std::make_unique<ScrollView>(true);
    auto workspaces = std::make_unique<Box>();
    workspaces->setSpacing(style_.metric("spacing", "xs"));
    workspaces_ = workspaces.get();
    scroll->append(std::move(workspaces));
    row->append(std::move(scroll));

    auto app = label(shaper_, "Compositor unavailable", style_.label("body", "textMuted"));
    app_ = app.get();
    auto appSlot = centered(std::move(app));
    appSlot->setFlexGrow(1);
    row->append(std::move(appSlot));

    auto clock = std::make_unique<Button>([this] { emit_(ToggleCalendar{}); });
    clock->setStyle(style_.button());
    clock->setPadding({gap, 0, gap, 0});
    Constraints clockSize;
    clockSize.min.height = style_.metric("geometry", "controlMin");
    clock->setSizeLimits(clockSize);
    auto clockLabel = label(shaper_, "", style_.label("label"));
    clock_ = clockLabel.get();
    clockButton_ = clock.get();
    clock->append(std::move(clockLabel));
    row->append(std::move(clock));
    append(std::move(row));
}

void Bar::update(const platform::CompositorSnapshot* snapshot, std::string_view output) {
    std::vector<Pill> next;
    if (snapshot && !snapshot->workspacesStale) {
        for (const auto& workspace : snapshot->workspaces) {
            if (workspace.outputName && *workspace.outputName == output) {
                next.push_back({workspace.id, workspace.index, workspace.active, workspace.focused});
            }
        }
        std::ranges::sort(next, {}, &Pill::index);
    }

    if (next != pills_) {
        pills_ = std::move(next);
        clear(*workspaces_);
        const auto control = style_.metric("geometry", "controlMin");
        for (const auto& pill : pills_) {
            auto button = std::make_unique<Button>([this, id = pill.id] {
                emit_(platform::FocusWorkspace{id});
            });
            auto style = style_.button(pill.active, pill.focused);
            style.radius = control / 2;
            button->setStyle(style);
            button->setFixedSize(LogicalSize{control, control});
            const char* token = pill.focused ? "onAccent" : pill.active ? "text" : "textMuted";
            button->append(label(shaper_, std::to_string(pill.index), style_.label("label", token)));
            workspaces_->append(std::move(button));
        }
    }

    if (!snapshot) {
        app_->setText("Compositor unavailable");
        return;
    }
    const auto focused = std::ranges::find(snapshot->windows, true, &platform::WindowInfo::focused);
    app_->setText(!snapshot->windowsStale && focused != snapshot->windows.end()
                     ? focused->appId.value_or("") : "");
}

void Bar::setTime(system_clock::time_point now, bool showSeconds) {
    const auto time = localTime(now);
    std::array<char, 9> text{};
    std::strftime(text.data(), text.size(), showSeconds ? "%H:%M:%S" : "%H:%M", &time);
    clock_->setText(text.data());
}

engine::LogicalRect Bar::clockBounds() const noexcept {
    auto bounds = clockButton_->bounds();
    bounds.x += clockButton_->parent()->bounds().x;
    bounds.y += clockButton_->parent()->bounds().y;
    return bounds;
}

float Bar::appLabelWidth() const noexcept {
    return hasDirty(app_->dirty(), DirtyFlags::Layout) ? 0 : app_->bounds().width;
}

std::size_t Bar::workspaceCount() const noexcept {
    return hasDirty(workspaces_->dirty(), DirtyFlags::Layout) ? 0 : pills_.size();
}

bool Bar::pressClock(engine::LogicalPoint point) {
    const auto bounds = clockBounds();
    if (point.x < bounds.x || point.x >= bounds.x + bounds.width ||
        point.y < bounds.y || point.y >= bounds.y + bounds.height) {
        return false;
    }
    emit_(ToggleCalendar{});
    return true;
}

std::vector<DockApp> DockModel::update(const platform::CompositorSnapshot* snapshot,
                                      std::span<const std::string> pinned) {
    if (!snapshot || snapshot->generation != generation_) {
        generation_ = snapshot ? snapshot->generation : 0;
        focusOrder_.clear();
        sequence_ = 0;
    }
    const auto fresh = snapshot && !snapshot->windowsStale;
    std::map<std::uint64_t, std::uint64_t> retained;
    std::map<std::string, DockApp, std::less<>> apps;
    if (fresh) {
        for (const auto& window : snapshot->windows) {
            if (!window.appId || window.appId->empty()) {
                continue;
            }
            const auto prior = focusOrder_.find(window.id.value);
            const auto priority = window.focused ? ++sequence_ :
                prior != focusOrder_.end() ? prior->second : 0;
            retained.emplace(window.id.value, priority);
        }
        for (const auto& window : snapshot->windows) {
            if (!window.appId || window.appId->empty()) {
                continue;
            }
            auto& app = apps.try_emplace(*window.appId, DockApp{*window.appId, {}, false}).first->second;
            if (!app.target || retained.at(window.id.value) > retained.at(app.target->value) ||
                (retained.at(window.id.value) == retained.at(app.target->value) &&
                 window.id.value < app.target->value)) {
                app.target = window.id;
            }
            app.focused |= window.focused;
        }
        focusOrder_ = std::move(retained);
    }
    std::vector<DockApp> result;
    std::set<std::string_view> listed;
    for (const auto& id : pinned) {
        if (id.empty() || !listed.insert(id).second) {
            continue;
        }
        const auto existing = apps.find(id);
        result.push_back(existing == apps.end() ? DockApp{id, {}, false} : existing->second);
        if (existing != apps.end()) {
            apps.erase(existing);
        }
    }
    for (auto& [id, app] : apps) {
        result.push_back(std::move(app));
    }
    return result;
}

Dock::Dock(const TextShaper& shaper, Style style, IntentSink emit)
    : shaper_(shaper), style_(style), emit_(std::move(emit)) {
    setStyle(style_.panel());
    setClipToBounds(true);
    auto scroll = std::make_unique<ScrollView>(true);
    auto row = std::make_unique<Box>();
    const auto gap = style_.metric("spacing", "xs");
    row->setSpacing(gap);
    row->setPadding({gap, gap, gap, gap});
    row->setAlignment(MainAlign::Center, CrossAlign::Center);
    row_ = row.get();
    scroll->append(std::move(row));
    append(centered(std::move(scroll)));
}

void Dock::update(const std::vector<DockApp>& apps) {
    if (apps == apps_) {
        return;
    }
    apps_ = apps;
    clear(*row_);
    const auto control = style_.metric("geometry", "controlMin");
    for (const auto& app : apps_) {
        auto tile = std::make_unique<Button>([this, target = app.target] {
            if (target) {
                emit_(platform::FocusWindow{*target});
            }
        });
        tile->setFixedSize(LogicalSize{control, control});
        tile->setStyle(style_.button(app.target.has_value(), app.focused));
        tile->setEnabled(app.target.has_value());
        tile->append(label(shaper_, letterTile(app.appId), style_.label("label",
            app.focused ? "onAccent" : app.target ? "text" : "textDisabled")));
        row_->append(std::move(tile));
    }
}

std::size_t Dock::appCount() const noexcept {
    return hasDirty(row_->dirty(), DirtyFlags::Layout) ? 0 : apps_.size();
}

CalendarGrid calendarGrid(year_month month) {
    const auto start = weekday(sys_days(month / 1));
    return {start.iso_encoding() - 1, unsigned((month / last).day())};
}

CalendarPopup::CalendarPopup(const TextShaper& shaper, Style style, IntentSink emit, year_month_day today)
    : shaper_(shaper), style_(style), emit_(std::move(emit)), today_(today),
      month_(today.year() / today.month()) {
    setStyle(style_.panel());
    setClipToBounds(true);
    setFocusable(true);
    rebuild();
}

void CalendarPopup::setToday(year_month_day value) {
    if (value != today_) {
        today_ = value;
        rebuild();
    }
}

bool CalendarPopup::onInput(const engine::InputEvent& input) {
    const auto* key = std::get_if<KeyEvent>(&input);
    if (!key || !key->down) {
        return false;
    }
    switch (key->keysym) {
    case 0xff1b: // Escape
        emit_(CloseCalendar{});
        return true;
    case 0xff51: // Left
        month_ -= months(1);
        break;
    case 0xff53: // Right
        month_ += months(1);
        break;
    default:
        return false;
    }
    rebuild();
    return true;
}

void CalendarPopup::rebuild() {
    clear(*this);
    constexpr std::array monthsByName{"January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"};
    constexpr std::array weekdays{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    const auto gap = style_.metric("spacing", "xs");
    const auto padding = style_.metric("spacing", "sm");
    auto column = std::make_unique<Box>(Direction::Column);
    column->setPadding({padding, padding, padding, padding});
    column->setSpacing(gap);
    const auto heading = std::string(monthsByName[unsigned(month_.month()) - 1]) +
                         " " + std::to_string(int(month_.year()));
    column->append(centered(label(shaper_, heading, style_.label("title"))));

    const auto grid = calendarGrid(month_);
    const bool current = today_.year() / today_.month() == month_;
    for (unsigned week = 0; week < 7; ++week) {
        auto row = std::make_unique<Box>();
        row->setSpacing(gap);
        row->setFlexGrow(1);
        for (unsigned weekday = 0; weekday < 7; ++weekday) {
            const auto day = static_cast<int>(week * 7 + weekday) - 6 - static_cast<int>(grid.firstWeekday);
            const bool today = week != 0 && current && day == static_cast<int>(unsigned(today_.day()));
            std::string text;
            if (week == 0) {
                text = weekdays[weekday];
            } else if (day > 0 && day <= static_cast<int>(grid.days)) {
                text = std::to_string(day);
            }
            auto cell = std::make_unique<Container>();
            if (today) {
                cell->setStyle({style_.color("accent"), {}, 0, style_.metric("geometry", "radius")});
            }
            cell->setAlignment(CrossAlign::Center, CrossAlign::Center);
            cell->setFixedSize(LogicalSize{style_.metric("geometry", "controlMin") + gap, 24});
            cell->setFlexGrow(1);
            cell->append(label(shaper_, std::move(text), style_.label("caption", today ? "onAccent" :
                week == 0 ? "textMuted" : "text")));
            row->append(std::move(cell));
        }
        row->setAlignment(MainAlign::Center, CrossAlign::Center);
        column->append(std::move(row));
    }
    append(std::move(column));
}
} // namespace jgt::desktop
