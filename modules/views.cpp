#include <jgt/desktop/views.hpp>
#include <jgt/desktop/media_widget.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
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

namespace {

Accessibility bounded(Accessibility value) {
    value.textScale = std::isfinite(value.textScale) ? std::clamp(value.textScale, 0.75F, 2.0F) : 1.0F;
    return value;
}

} // namespace

Style::Style(const theme::Theme& theme, Accessibility accessibility)
    : theme_(std::make_shared<const theme::Theme>(theme)), accessibility_(bounded(accessibility)) {}

Style::Style(std::shared_ptr<const theme::ThemeSnapshot> snapshot, Accessibility accessibility)
    : theme_(snapshot, &snapshot->theme), accessibility_(bounded(accessibility)) {}

engine::Color Style::color(std::string_view token) const {
    if (accessibility_.highContrast) {
        // Secondary text and outlines use the primary foreground; disabled text stays distinct.
        if (token == "textMuted" || token == "border") token = "text";
        else if (token == "textDisabled") token = "textMuted";
    }
    const auto& colors = theme_->tokens.at("colour");
    auto it = colors.find(std::string(token));
    if (it == colors.end()) {
        it = colors.find("text");
    }
    return parseColor(it->get_ref<const std::string&>()).value_or(Color::fromStraight(1, 1, 1, 1));
}

float Style::metric(const char* group, const char* token) const {
    const auto value = theme_->tokens.at(group).at(token).get<float>();
    if (accessibility_.highContrast) {
        const std::string_view name(token);
        if (std::string_view(group) == "opacity" && name == "panel") return 1.0F;
        if (std::string_view(group) == "border" && name == "width") return std::max(value, 2.0F);
        if (std::string_view(group) == "border" && name == "focusWidth") return std::max(value, 3.0F);
    }
    return value;
}

engine::LabelStyle Style::label(const char* role, const char* token) const {
    const auto& typography = theme_->tokens.at("typography");
    const auto& settings = typography.at("roles").at(role);
    return {token, typography.at("families").at(0).get<std::string>(),
            settings.at("size").get<float>() * accessibility_.textScale, settings.at("weight").get<int>(),
            false, true, 1};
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

namespace {

using config::BarWidget;

enum class BarSection { Left, Centre, Right };

struct BarWidgetKind {
    BarSection section;
    std::string_view requiredService;
};

constexpr std::array<BarWidgetKind, config::barWidgetIds.size()> barKinds{{
    {BarSection::Left, "branding"}, {BarSection::Left, {}}, {BarSection::Centre, {}},
    {BarSection::Right, "media"}, {BarSection::Right, "tray"}, {BarSection::Right, "network"},
    {BarSection::Right, "bluetooth"}, {BarSection::Right, "audio"}, {BarSection::Right, "battery"},
    {BarSection::Right, {}}, {BarSection::Right, {}}, {BarSection::Right, "power"},
    {BarSection::Right, {}},
}};

// The registry creates modules. These built-ins own only a scene node and need
// no subscriptions or separate lifecycle work before the bar adopts the node.
class WidgetNode final : public core::Module {
public:
    explicit WidgetNode(std::string_view id) : id_(id) {}
    core::ModuleDescriptor descriptor() const override {
        core::ModuleDescriptor descriptor{};
        descriptor.id = id_;
        return descriptor;
    }
    Result<void> initialize() override { return {}; }
    Result<void> activate() override { return {}; }
    void deactivate() noexcept override {}
    void shutdown() noexcept override {}
    const core::Observable<core::HealthReport>& health() const noexcept override { return health_.observable(); }

    std::unique_ptr<Node> node;

private:
    std::string_view id_;
    core::Publisher<core::HealthReport> health_;
};

} // namespace

PrivacyState capturePrivacy(const platform::CompositorSnapshot* snapshot) {
    if (!snapshot || snapshot->castsStale) {
        return PrivacyState::Unknown;
    }
    return std::ranges::any_of(snapshot->casts, &platform::CastInfo::active) ?
        PrivacyState::Active : PrivacyState::None;
}

Result<std::unique_ptr<Bar>> Bar::create(const TextShaper& shaper, Style style, IntentSink emit,
                                         const config::ConfigSnapshot::Bar& settings, ControlSink controls) try {
    auto bar = std::unique_ptr<Bar>(new Bar(shaper, style, std::move(emit), settings, std::move(controls)));
    if (auto built = bar->build(settings.widgetOrder); !built) {
        return std::unexpected(built.error());
    }
    return bar;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Could not allocate bar");
}

Bar::Bar(const TextShaper& shaper, Style style, IntentSink emit,
         const config::ConfigSnapshot::Bar& settings, ControlSink controls)
    : shaper_(shaper), style_(style), emit_(std::move(emit)),
      controls_(std::move(controls)), showDate_(settings.showDate), showSeconds_(settings.showSeconds) {
    setStyle(style_.panel());
    setClipToBounds(true);
}

Result<void> Bar::build(std::span<const BarWidget> order) {
    extensions::WidgetRegistry registry;
    for (std::size_t i = 0; i < barKinds.size(); ++i) {
        const auto id = config::barWidgetIds[i];
        const auto& kind = barKinds[i];
        extensions::WidgetDescriptor descriptor{};
        descriptor.id = id;
        if (!kind.requiredService.empty()) {
            descriptor.requiredServices.emplace_back(kind.requiredService);
        }
        if (auto added = registry.add(std::move(descriptor), [this, id, i]()
                -> Result<std::unique_ptr<core::Module>> {
                auto widget = std::make_unique<WidgetNode>(id);
                widget->node = makeWidget(static_cast<BarWidget>(i));
                if (!widget->node) {
                    return fail(ErrorCode::EXT_001, "Bar widget implementation unavailable");
                }
                return widget;
            }); !added) {
            return added;
        }
    }

    const auto gap = style_.metric("spacing", "sm");
    auto row = std::make_unique<Box>();
    row->setSpacing(gap);
    row->setPadding({gap, 0, gap, 0});
    row->setAlignment(MainAlign::Start, CrossAlign::Center);
    auto left = std::make_unique<Box>();
    left->setAlignment(MainAlign::Start, CrossAlign::Center);
    auto centre = std::make_unique<Stack>();
    centre->setAlignment(CrossAlign::Center, CrossAlign::Center);
    centre->setFlexGrow(1);
    auto right = std::make_unique<Box>();
    right->setAlignment(MainAlign::End, CrossAlign::Center);
    right->setSpacing(1);
    std::array<Node*, 3> sections{left.get(), centre.get(), right.get()};
    core::CapabilitySet services;
    if (controls_) {
        services.emplace("media", core::Availability::Available);
        services.emplace("audio", core::Availability::Available);
    }
    for (const auto widget : order) {
        const auto index = static_cast<std::size_t>(widget);
        if (index >= barKinds.size()) {
            return fail(ErrorCode::EXT_001, "Unknown bar widget kind");
        }
        const auto id = config::barWidgetIds[index];
        auto instance = registry.create(id, services, {});
        if (!instance) {
            refused_.push_back({id, instance.error().reason});
            continue;
        }
        const auto section = static_cast<std::size_t>(barKinds[index].section);
        auto& module = static_cast<WidgetNode&>(**instance);
        sections[section]->append(std::move(module.node));
        widgets_.push_back(id);
    }
    row->append(std::move(left));
    row->append(std::move(centre));
    row->append(std::move(right));
    append(std::move(row));
    return {};
}

void Bar::updateControls(const ControlSnapshots& snapshots) {
    if (media_) media_->update(snapshots.media);
    if (audio_) {
        const auto level = defaultSink(snapshots.audio);
        audio_->setText(level ? "Audio · " + volumeLabel(*level) : "Audio · Unavailable");
    }
}

bool Bar::mediaVisible() const noexcept { return media_ && media_->visible(); }

std::unique_ptr<Node> Bar::makeWidget(BarWidget widget) {
    const auto gap = style_.metric("spacing", "sm");
    switch (widget) {
    // T6b service widgets
    case BarWidget::Media: {
        auto media = std::make_unique<MediaWidget>(shaper_, style_, controls_);
        media_ = media.get();
        return media;
    }
    case BarWidget::Audio: {
        auto button = std::make_unique<Button>([this] { emit_(ToggleControlCenter{}); });
        button->setStyle(style_.button());
        button->setPadding({gap, 0, gap, 0});
        audio_ = static_cast<Label*>(&button->append(label(shaper_, "Audio · Unavailable", style_.label("label"))));
        return button;
    }
    case BarWidget::Workspaces: {
        auto scroll = std::make_unique<ScrollView>(true);
        auto workspaces = std::make_unique<Box>();
        workspaces->setSpacing(style_.metric("spacing", "xs"));
        workspaces_ = static_cast<Box*>(&scroll->append(std::move(workspaces)));
        return scroll;
    }
    case BarWidget::FocusedApp: {
        auto app = label(shaper_, "Compositor unavailable", style_.label("body", "textMuted"));
        app_ = app.get();
        return app;
    }
    case BarWidget::Clock: {
        auto clock = std::make_unique<Button>([this] { emit_(ToggleCalendar{}); });
        clock->setStyle(style_.button());
        clock->setPadding({gap, 0, gap, 0});
        Constraints size;
        size.min.height = style_.metric("geometry", "controlMin");
        clock->setSizeLimits(size);
        clock_ = static_cast<Label*>(&clock->append(label(shaper_, "", style_.label("label"))));
        clockButton_ = clock.get();
        return clock;
    }
    // T6c notification widget.
    case BarWidget::Notifications: {
        auto bell = std::make_unique<Button>([this] { emit_(ToggleNotifications{}); });
        bell->setStyle(style_.button());
        bell->setPadding({gap, 0, gap, 0});
        notifications_ = static_cast<Label*>(&bell->append(
            label(shaper_, "Notifications unavailable", style_.label("label"))));
        return bell;
    }
    case BarWidget::Privacy: {
        auto privacy = label(shaper_, "Capture status unknown", style_.label("label", "textMuted"));
        privacyState_ = PrivacyState::Unknown;
        privacy_ = privacy.get();
        return privacy;
    }
    default:
        return {};
    }
}

void Bar::updateWorkspaces(const platform::CompositorSnapshot* snapshot, std::string_view output) {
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
}

void Bar::update(const platform::CompositorSnapshot* snapshot, std::string_view output) {
    if (workspaces_) {
        updateWorkspaces(snapshot, output);
    }
    if (app_) {
        if (!snapshot) {
            app_->setText("Compositor unavailable");
        } else {
            const auto focused = std::ranges::find(snapshot->windows, true, &platform::WindowInfo::focused);
            const auto onOutput = !snapshot->focusedOutput || *snapshot->focusedOutput == output;
            app_->setText(onOutput && !snapshot->windowsStale && focused != snapshot->windows.end()
                              ? focused->appId.value_or("") : "");
        }
    }
    if (privacy_) {
        const auto state = capturePrivacy(snapshot);
        if (privacyState_ != state) {
            privacyState_ = state;
            privacy_->setVisible(state != PrivacyState::None);
            if (state == PrivacyState::Active) {
                privacy_->setStyle(style_.label("label", "danger"));
                privacy_->setText("Screen capture active");
            } else if (state == PrivacyState::Unknown) {
                privacy_->setStyle(style_.label("label", "textMuted"));
                privacy_->setText("Capture status unknown");
            }
        }
    }
}

void Bar::setNotifications(bool available, std::optional<std::size_t> unread) {
    if (!notifications_) return;
    if (!available) notifications_->setText("Notifications unavailable");
    else if (unread) notifications_->setText("Notifications " + std::to_string(*unread));
    else notifications_->setText("Notifications");
}

void Bar::setTime(system_clock::time_point now) {
    if (!clock_) {
        return;
    }
    const auto time = localTime(now);
    std::array<char, 9> text{};
    std::strftime(text.data(), text.size(), showSeconds_ ? "%H:%M:%S" : "%H:%M", &time);
    std::string clock(text.data());
    if (showDate_) {
        std::array<char, 128> date{};
        if (std::strftime(date.data(), date.size(), "%a %e %b", &time)) {
            clock += "  ";
            clock += date.data();
        }
    }
    clock_->setText(std::move(clock));
}

engine::LogicalRect Bar::clockBounds() const noexcept {
    if (!clockButton_) {
        return {};
    }
    auto bounds = clockButton_->bounds();
    for (auto* parent = clockButton_->parent(); parent && parent != this; parent = parent->parent()) {
        bounds.x += parent->bounds().x;
        bounds.y += parent->bounds().y;
    }
    return bounds;
}

float Bar::appLabelWidth() const noexcept {
    return !app_ || hasDirty(app_->dirty(), DirtyFlags::Layout) ? 0 : app_->bounds().width;
}

std::size_t Bar::workspaceCount() const noexcept {
    return !workspaces_ || hasDirty(workspaces_->dirty(), DirtyFlags::Layout) ? 0 : pills_.size();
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

Dock::Dock(const TextShaper& shaper, Style style, IntentSink emit, bool vertical)
    : shaper_(shaper), style_(style), emit_(std::move(emit)) {
    setStyle(style_.panel());
    setClipToBounds(true);
    auto scroll = std::make_unique<ScrollView>(!vertical, vertical);
    auto row = std::make_unique<Box>(vertical ? Direction::Column : Direction::Row);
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
