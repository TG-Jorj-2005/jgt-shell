#pragma once

#include <span>

#include <jgt/config/settings.hpp>
#include <jgt/desktop/views.hpp>

namespace jgt::desktop {

class ListInput {
public:
    enum class Action { None, Move, Activate, Decrease, Increase, Cancel, Rollback, Close };
    static constexpr std::size_t visibleRows = 7;

    Action key(std::uint32_t keysym, std::string_view text, bool repeat) noexcept;
    void setCount(std::size_t count) noexcept;
    void select(std::size_t index) noexcept;
    std::size_t selected() const noexcept { return selected_; }
    std::size_t firstVisible() const noexcept;

private:
    std::size_t count_ = 0;
    std::size_t selected_ = 0;
};

struct ListRow {
    std::string title;
    std::string detail;
    std::string value;
    bool marked = false;
};

struct ListPanelText {
    std::string_view title;
    std::string_view summary;
    std::string_view message;
    std::string_view hint;
};

engine::PanelStyle rowStyle(const Style&, bool focused);
std::unique_ptr<engine::Node> listPanel(const engine::TextShaper&, const Style&, ListPanelText,
    const ListInput&, std::span<const ListRow>);

bool panelEditable(const config::SettingSpec&) noexcept;
std::string formatSetting(const config::SettingSpec&, const config::SettingValue&);
std::optional<config::SettingValue> stepSetting(const config::SettingSpec&, const config::SettingValue&, int direction);

} // namespace jgt::desktop
