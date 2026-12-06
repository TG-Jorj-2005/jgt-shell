#include <jgt/config/shortcuts.hpp>

#include <algorithm>
#include <charconv>
#include <utility>

namespace jgt::config {
namespace {

constexpr std::array<std::string_view, 7> modifiers{
    "Mod", "Super", "Ctrl", "Alt", "Shift", "ISO_Level3_Shift", "ISO_Level5_Shift",
};
constexpr unsigned mod = 1U << 0;
constexpr unsigned super = 1U << 1;
constexpr unsigned ctrl = 1U << 2;
constexpr unsigned alt = 1U << 3;
constexpr unsigned shift = 1U << 4;
constexpr std::string_view namedKeys[]{
    "BackSpace", "Tab", "Return", "Escape", "space", "Home", "End", "Page_Up", "Page_Down",
    "Left", "Right", "Up", "Down", "Insert", "Delete", "Print", "Pause", "Menu",
    "comma", "period", "slash", "backslash", "semicolon", "apostrophe", "grave",
    "minus", "equal", "bracketleft", "bracketright",
};

constexpr char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool sameName(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, {}, lower, lower);
}

struct Chord {
    unsigned modifiers = 0;
    std::string key;

    unsigned effectiveModifiers() const {
        return (modifiers & mod) ? ((modifiers & ~mod) | super) : modifiers;
    }

    std::string text() const {
        std::string result;
        for (std::size_t i = 0; i < config::modifiers.size(); ++i) {
            if (modifiers & (1U << i)) {
                result += config::modifiers[i];
                result += '+';
            }
        }
        return result + key;
    }
};

std::optional<Chord> parse(std::string_view input) {
    if (input.size() > 128) {
        return {};
    }
    Chord result;
    if (input.empty()) {
        return result;
    }
    for (auto plus = input.find('+'); plus != input.npos; plus = input.find('+')) {
        const auto token = input.substr(0, plus);
        const auto found = std::ranges::find_if(modifiers, [&](auto name) { return sameName(token, name); });
        if (found == modifiers.end()) {
            return {};
        }
        const unsigned bit = 1U << (found - modifiers.begin());
        if ((result.modifiers & bit) || ((bit & (mod | super)) && (result.modifiers & (mod | super)))) {
            return {};
        }
        result.modifiers |= bit;
        input.remove_prefix(plus + 1);
    }
    unsigned function = 0;
    if (input.size() == 1 && ((lower(input.front()) >= 'a' && lower(input.front()) <= 'z') ||
                             (input.front() >= '0' && input.front() <= '9'))) {
        const auto c = lower(input.front());
        result.key = c >= 'a' ? static_cast<char>(c - ('a' - 'A')) : c;
    } else if (input.size() >= 2 && input.size() <= 3 && lower(input.front()) == 'f' && input[1] != '0') {
        const auto [end, error] = std::from_chars(input.data() + 1, input.data() + input.size(), function);
        if (error != std::errc{} || end != input.data() + input.size() || function < 1 || function > 35) {
            return {};
        }
        result.key = "F" + std::to_string(function);
    } else {
        const auto found = std::ranges::find_if(namedKeys, [&](auto name) { return sameName(input, name); });
        if (found == std::end(namedKeys)) {
            return {};
        }
        result.key = *found;
    }
    const auto mask = result.effectiveModifiers();
    if (((mask & (ctrl | alt)) == (ctrl | alt) &&
         ((function >= 1 && function <= 12) || result.key == "BackSpace" || result.key == "Delete")) ||
        (mask == (super | shift) && result.key == "E")) {
        return {};
    }
    return result;
}

} // namespace

Result<std::string> normalizeShortcut(std::string_view chord) {
    if (const auto parsed = parse(chord)) {
        return parsed->text();
    }
    return fail(ErrorCode::SETTINGS_002, "Shortcut has an invalid or reserved chord");
}

std::optional<ShortcutIssue> shortcutIssue(const Shortcuts& shortcuts) {
    std::array<Chord, shortcutSchema.size()> seen;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        auto chord = parse(shortcuts.chords[i]);
        if (!chord) {
            return ShortcutIssue{shortcutSchema[i].action, ErrorCode::SETTINGS_002};
        }
        if (!chord->key.empty() && std::ranges::any_of(seen.begin(), seen.begin() + i, [&](const auto& old) {
                return old.key == chord->key && old.effectiveModifiers() == chord->effectiveModifiers();
            })) {
            return ShortcutIssue{shortcutSchema[i].action, ErrorCode::SETTINGS_003};
        }
        seen[i] = std::move(*chord);
    }
    return {};
}

Result<std::string> niriShortcutSnippet(const Shortcuts& shortcuts) {
    if (const auto issue = shortcutIssue(shortcuts)) {
        return fail(issue->code, "Shortcut configuration cannot generate niri bindings");
    }
    std::string result = "binds {\n";
    for (std::size_t i = 0; i < shortcutSchema.size(); ++i) {
        const auto& spec = shortcutSchema[i];
        if (!shortcuts.chords[i].empty()) {
            result += "    " + *normalizeShortcut(shortcuts.chords[i]) + " { spawn \"jgtctl\" \"";
            result += spec.command;
            result += "\" \"";
            result += spec.argument;
            result += "\"; }\n";
        }
    }
    result += "}\n";
    return result;
}

} // namespace jgt::config
