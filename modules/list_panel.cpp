#include <jgt/desktop/list_panel.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace jgt::desktop {

ListInput::Action ListInput::key(std::uint32_t keysym, std::string_view text, bool repeat) noexcept {
    using enum Action;
    switch (keysym) {
    case 0xff1b: return repeat ? None : Close; // Escape
    case 0xff0d: case 0xff8d: case 0x20: return repeat || count_ == 0 ? None : Activate;
    case 0xff51: return count_ == 0 ? None : Decrease; // Left
    case 0xff53: return count_ == 0 ? None : Increase; // Right
    case 0xff52: case 0xfe20: // Up, Shift+Tab
        if (count_ == 0) return None;
        selected_ = selected_ == 0 ? count_ - 1 : selected_ - 1;
        return Move;
    case 0xff54: case 0xff09: // Down, Tab
        if (count_ == 0) return None;
        selected_ = (selected_ + 1) % count_;
        return Move;
    case 0xff50: case 0xff57: // Home, End
        if (count_ == 0) return None;
        selected_ = keysym == 0xff50 ? 0 : count_ - 1;
        return Move;
    default:
        if (!repeat && (text == "c" || text == "C")) return Cancel;
        if (!repeat && (text == "r" || text == "R")) return Rollback;
        return None;
    }
}

void ListInput::setCount(std::size_t count) noexcept {
    count_ = count;
    select(selected_);
}

void ListInput::select(std::size_t index) noexcept {
    selected_ = count_ == 0 ? 0 : std::min(index, count_ - 1);
}

std::size_t ListInput::firstVisible() const noexcept {
    return (selected_ / visibleRows) * visibleRows;
}

engine::PanelStyle rowStyle(const Style& style, bool focused) {
    auto panel = style.panel();
    if (focused) {
        panel.background = style.color("raised");
        panel.border = style.color("focus");
        panel.borderWidth = style.metric("border", "focusWidth");
    }
    return panel;
}

std::unique_ptr<engine::Node> listPanel(const engine::TextShaper& shaper, const Style& style,
    ListPanelText text, const ListInput& input, std::span<const ListRow> rows) {
    using namespace engine;
    const auto label = [&](std::string_view value, const char* role, const char* colour = "text") {
        auto labelStyle = style.label(role, colour);
        labelStyle.ellipsize = true; // Long theme names and messages stay inside the fixed panel width.
        return std::make_unique<Label>(shaper, std::string(value), std::move(labelStyle));
    };
    auto panel = std::make_unique<Container>();
    panel->setStyle(style.panel());
    auto column = std::make_unique<Box>(Direction::Column);
    column->setPadding({12, 12, 12, 12});
    column->setSpacing(4);
    column->append(label(text.title, "title"));
    if (!text.summary.empty()) column->append(label(text.summary, "caption"));
    if (!text.message.empty()) column->append(label(text.message, "caption"));
    for (auto i = input.firstVisible(); i < rows.size() && i < input.firstVisible() + ListInput::visibleRows; ++i) {
        const auto& entry = rows[i];
        auto row = std::make_unique<Container>();
        row->setStyle(rowStyle(style, i == input.selected()));
        row->setPadding({10, 4, 10, 4});
        auto line = std::make_unique<Box>(Direction::Row);
        line->setSpacing(12);
        line->setAlignment(MainAlign::Start, CrossAlign::Center);
        auto details = std::make_unique<Box>(Direction::Column);
        details->setFlexGrow(1);
        details->append(label(entry.title, "label"));
        if (!entry.detail.empty()) details->append(label(entry.detail, "caption", "textMuted"));
        line->append(std::move(details));
        if (!entry.value.empty()) line->append(label(entry.value, "label", entry.marked ? "text" : "textMuted"));
        row->append(std::move(line));
        column->append(std::move(row));
    }
    if (!text.hint.empty()) column->append(label(text.hint, "caption", "textMuted"));
    panel->append(std::move(column));
    return panel;
}

bool panelEditable(const config::SettingSpec& spec) noexcept {
    using enum config::SettingType;
    return spec.type == Boolean || spec.type == Choice || spec.type == Number;
}

std::string formatSetting(const config::SettingSpec& spec, const config::SettingValue& value) {
    if (const auto* boolean = std::get_if<bool>(&value)) return *boolean ? "On" : "Off";
    if (const auto* choice = std::get_if<std::string>(&value)) return *choice;
    if (const auto* number = std::get_if<double>(&value)) {
        return spec.id == "accessibility.textScale" ? std::format("{:.2f}", *number) : std::format("{}", *number);
    }
    if (const auto* integer = std::get_if<int>(&value)) return std::to_string(*integer);
    return {};
}

std::optional<config::SettingValue> stepSetting(const config::SettingSpec& spec,
    const config::SettingValue& value, int direction) {
    using enum config::SettingType;
    if (spec.type == Boolean) {
        const auto* boolean = std::get_if<bool>(&value);
        if (!boolean) return std::nullopt;
        const bool next = direction == 0 ? !*boolean : direction > 0;
        if (next != *boolean) return config::SettingValue(next);
    } else if (spec.type == Choice) {
        const auto* choice = std::get_if<std::string>(&value);
        if (!choice) return std::nullopt;
        const auto found = std::ranges::find(spec.choices, *choice);
        if (found == spec.choices.end() || spec.choices.size() < 2) return std::nullopt;
        const auto count = spec.choices.size();
        const auto index = static_cast<std::size_t>(found - spec.choices.begin());
        const auto next = (index + (direction < 0 ? count - 1 : 1)) % count;
        return config::SettingValue(std::string(spec.choices[next]));
    } else if (spec.type == Number && direction != 0 && spec.minimum && spec.maximum) {
        const auto* number = std::get_if<double>(&value);
        if (!number || !std::isfinite(*number)) return std::nullopt;
        const bool textScale = spec.id == "accessibility.textScale";
        double step = textScale ? 0.05 : 1.0;
        while ((*spec.maximum - *spec.minimum) / step > 1000) step *= 10;
        auto next = *number + (direction < 0 ? -step : step);
        if (textScale) next = std::round(next * 20.0) / 20.0;
        next = std::clamp(next, *spec.minimum, *spec.maximum);
        if (next != *number) return config::SettingValue(next);
    }
    return std::nullopt;
}

} // namespace jgt::desktop
