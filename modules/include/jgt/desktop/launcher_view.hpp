#pragma once

#include <span>

#include <jgt/desktop/views.hpp>

namespace jgt::desktop {

enum class LauncherMode { Universal, Clipboard, Emoji };

class LauncherInput {
public:
    enum class Action { None, Search, Move, Activate, Close, Rescan };
    static constexpr std::size_t maxQueryBytes = 256;
    static constexpr std::size_t visibleRows = 6;

    Action key(std::uint32_t keysym, std::string_view text, bool repeat);
    void resetSelection() noexcept { selected_ = 0; count_ = 0; }
    void setCount(std::size_t count) noexcept;
    std::string_view query() const noexcept { return query_; }
    std::size_t selected() const noexcept { return selected_; }
    std::size_t firstVisible() const noexcept;

private:
    std::string query_;
    std::size_t count_ = 0;
    std::size_t selected_ = 0;
};

struct LauncherRow {
    std::string title;
    std::string subtitle;
};

std::unique_ptr<engine::Node> launcherView(const engine::TextShaper&, Style, LauncherMode,
    const LauncherInput&, std::span<const LauncherRow>, std::string_view message);

} // namespace jgt::desktop
