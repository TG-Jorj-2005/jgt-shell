#include <jgt/desktop/launcher_view.hpp>

#include <algorithm>

namespace jgt::desktop {

LauncherInput::Action LauncherInput::key(std::uint32_t keysym, std::string_view text, bool repeat) {
    using enum Action;
    const auto step = [&](bool backwards) {
        if (count_ == 0) return None;
        if (backwards) selected_ = selected_ == 0 ? count_ - 1 : selected_ - 1;
        else selected_ = (selected_ + 1) % count_;
        return Move;
    };
    switch (keysym) {
    case 0xff1b: return repeat ? None : Close; // Escape
    case 0xffc2: return repeat ? None : Rescan; // F5
    case 0xff0d: case 0xff8d: return repeat || count_ == 0 ? None : Activate;
    case 0xff52: case 0xfe20: return step(true); // Up, Shift+Tab
    case 0xff54: case 0xff09: return step(false); // Down, Tab
    case 0xff08: { // Backspace
        if (query_.empty()) return None;
        auto start = query_.size() - 1;
        while (start > 0 && (static_cast<unsigned char>(query_[start]) & 0xC0) == 0x80) --start;
        query_.resize(start);
        return Search;
    }
    default:
        if (text.empty() || text.size() > maxQueryBytes - query_.size() || !engine::validUtf8(text) ||
            std::ranges::any_of(text, [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; })) {
            return None;
        }
        query_.append(text);
        return Search;
    }
}

void LauncherInput::setCount(std::size_t count) noexcept {
    count_ = count;
    selected_ = count == 0 ? 0 : std::min(selected_, count - 1);
}

std::size_t LauncherInput::firstVisible() const noexcept {
    return (selected_ / visibleRows) * visibleRows;
}

std::unique_ptr<engine::Node> launcherView(const engine::TextShaper& shaper, Style style, LauncherMode mode,
    const LauncherInput& input, std::span<const LauncherRow> rows, std::string_view message) {
    using namespace engine;
    const auto label = [&](std::string value, bool muted = false) {
        auto text = style.label("label", muted ? "textMuted" : "text");
        text.ellipsize = true;
        return std::make_unique<Label>(shaper, std::move(value), std::move(text));
    };
    auto panel = std::make_unique<Container>();
    panel->setStyle(style.panel());
    auto column = std::make_unique<Box>(Direction::Column);
    column->setPadding({12, 12, 12, 12});
    column->setSpacing(6);
    auto field = std::make_unique<Container>();
    field->setStyle(style.panel());
    field->setPadding({10, 7, 10, 7});
    if (input.query().empty()) {
        const auto hint = mode == LauncherMode::Clipboard ? "Search clipboard" :
            mode == LauncherMode::Emoji ? "Search emoji" : "Search applications, windows and more";
        field->append(label(hint, true));
    } else {
        field->append(label(std::string(input.query()) + "│"));
    }
    column->append(std::move(field));

    if (!message.empty()) column->append(label(std::string(message), true));
    for (auto i = input.firstVisible(); i < rows.size() && i < input.firstVisible() + LauncherInput::visibleRows; ++i) {
        auto row = std::make_unique<Container>();
        auto rowStyle = style.panel();
        if (i == input.selected()) rowStyle.background = style.button().hover;
        row->setStyle(rowStyle);
        row->setPadding({10, 5, 10, 5});
        auto details = std::make_unique<Box>(Direction::Column);
        details->append(label(rows[i].title));
        if (!rows[i].subtitle.empty()) details->append(label(rows[i].subtitle, true));
        row->append(std::move(details));
        column->append(std::move(row));
    }
    panel->append(std::move(column));
    return panel;
}

} // namespace jgt::desktop
