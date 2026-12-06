#pragma once

#include <array>
#include <string>

#include <jgt/core/result.hpp>

namespace jgt::config {

enum class ShortcutAction { Launcher, ControlCenter, Notifications, Clipboard, Emoji, Wallpaper, Studio, Settings };

struct ShortcutSpec {
    ShortcutAction action;
    std::string_view key;
    std::string_view defaultChord;
    std::string_view command;
    std::string_view argument;
    std::string_view method;
};

inline constexpr std::array shortcutSchema{
    ShortcutSpec{ShortcutAction::Launcher, "launcher", "Mod+D", "launcher", "toggle", "launcher.toggle"},
    ShortcutSpec{ShortcutAction::ControlCenter, "controlCenter", "Mod+Shift+A", "control-center", "toggle", "controlCenter.toggle"},
    ShortcutSpec{ShortcutAction::Notifications, "notifications", "", "notifications", "toggle", "notifications.toggle"},
    ShortcutSpec{ShortcutAction::Clipboard, "clipboard", "", "clipboard", "toggle", "clipboard.toggle"},
    ShortcutSpec{ShortcutAction::Emoji, "emoji", "", "emoji", "toggle", "emoji.toggle"},
    ShortcutSpec{ShortcutAction::Wallpaper, "wallpaperNext", "Mod+Shift+W", "wallpaper", "next", "wallpaper.next"},
    ShortcutSpec{ShortcutAction::Studio, "studio", "", "studio", "toggle", "studio.toggle"},
    ShortcutSpec{ShortcutAction::Settings, "settings", "Mod+Comma", "settings", "toggle", "settings.toggle"},
};

struct Shortcuts {
    std::array<std::string, shortcutSchema.size()> chords = [] {
        std::array<std::string, shortcutSchema.size()> defaults;
        for (std::size_t i = 0; i < defaults.size(); ++i) {
            defaults[i] = shortcutSchema[i].defaultChord;
        }
        return defaults;
    }();

    const std::string& chord(ShortcutAction action) const { return chords[static_cast<std::size_t>(action)]; }
};

struct ShortcutIssue {
    ShortcutAction action;
    ErrorCode code;
};

Result<std::string> normalizeShortcut(std::string_view chord);
std::optional<ShortcutIssue> shortcutIssue(const Shortcuts& shortcuts);
// Returns standalone KDL text. The caller chooses whether and where to save it.
Result<std::string> niriShortcutSnippet(const Shortcuts& shortcuts);

} // namespace jgt::config
