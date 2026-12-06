#include <jgt/launcher/desktop_entry.hpp>

#include <algorithm>
#include <map>
#include <new>
#include <utility>

#include "text_support.hpp"

namespace jgt::launcher {
namespace {

using Keys = std::map<std::string_view, std::string_view, std::less<>>;
using Groups = std::map<std::string_view, Keys, std::less<>>;
constexpr std::string_view mainGroup = "Desktop Entry";
constexpr char backtick = 0x60;

auto invalid(std::string_view reason) noexcept {
    return fail(ErrorCode::LAUNCHER_001, reason);
}

bool horizontalSpace(char ch) noexcept { return ch == ' ' || ch == '\t'; }

std::string_view trimLeft(std::string_view text) noexcept {
    while (!text.empty() && horizontalSpace(text.front())) text.remove_prefix(1);
    return text;
}

std::string_view trimRight(std::string_view text) noexcept {
    while (!text.empty() && horizontalSpace(text.back())) text.remove_suffix(1);
    return text;
}

bool plainKeyChar(char ch) noexcept {
    return detail::asciiLetter(ch) || detail::asciiDigit(ch) || ch == '-';
}

bool validKey(std::string_view key) noexcept {
    const auto localeStart = key.find('[');
    const auto base = key.substr(0, localeStart);
    if (base.empty() || !std::ranges::all_of(base, plainKeyChar)) return false;
    if (localeStart == std::string_view::npos) return true;
    if (key.back() != ']' || key.size() - localeStart < 3) return false;
    return std::ranges::all_of(key.substr(localeStart + 1, key.size() - localeStart - 2),
                               [](char ch) {
                                   return plainKeyChar(ch) || ch == '_' || ch == '@' || ch == '.';
                               });
}

Result<Groups> readGroups(std::string_view text) {
    if (text.size() > maxDesktopFileBytes) return invalid("Desktop file is too large");
    if (!detail::validUtf8(text)) return invalid("Desktop file contains invalid UTF-8 or NUL");

    Groups groups;
    Keys* current = nullptr;
    std::size_t keyCount = 0;
    while (!text.empty()) {
        const auto newline = text.find('\n');
        auto line = trimLeft(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        if (line.front() == '[') {
            line = trimRight(line);
            if (line.size() < 3 || line.back() != ']')
                return invalid("Malformed desktop group");
            const auto group = line.substr(1, line.size() - 2);
            if (!std::ranges::all_of(group, [](char ch) {
                    return ch >= ' ' && ch <= '~' && ch != '[' && ch != ']';
                }) || (groups.empty() && group != mainGroup))
                return invalid("Invalid desktop group");
            const auto [it, inserted] = groups.try_emplace(group);
            if (!inserted) return invalid("Duplicate desktop group");
            current = &it->second;
            continue;
        }
        const auto equals = line.find('=');
        if (!current || equals == std::string_view::npos)
            return invalid("Desktop key outside a group or missing delimiter");
        const auto key = trimRight(line.substr(0, equals));
        const auto value = line.substr(equals + 1);
        if (++keyCount > maxDesktopKeys || value.size() > maxDesktopValueBytes)
            return invalid("Desktop key or value limit exceeded");
        if (!validKey(key) || !current->try_emplace(key, trimLeft(value)).second)
            return invalid("Invalid or duplicate desktop key");
    }
    if (!current) return invalid("Desktop Entry group is missing");
    return groups;
}

std::optional<std::string_view> lookup(const Keys& keys, std::string_view key) noexcept {
    const auto it = keys.find(key);
    if (it == keys.end()) return std::nullopt;
    return it->second;
}

std::vector<std::string> localeFallbacks(std::string_view locale) {
    if (locale.empty() || locale.size() > 128) return {};
    const auto at = locale.find('@');
    const auto modifier = at == std::string_view::npos ? std::string_view{} : locale.substr(at);
    const auto base = locale.substr(0, at);
    const auto withoutEncoding = base.substr(0, base.find('.'));
    const auto language = withoutEncoding.substr(0, withoutEncoding.find('_'));
    if (language.empty() || language == "C" || language == "POSIX") return {};

    std::vector<std::string> variants;
    if (!modifier.empty()) variants.push_back(std::string(withoutEncoding).append(modifier));
    variants.emplace_back(withoutEncoding);
    if (language != withoutEncoding) {
        if (!modifier.empty()) variants.push_back(std::string(language).append(modifier));
        variants.emplace_back(language);
    }
    return variants;
}

std::optional<std::string_view> localized(const Keys& keys, std::string_view key,
                                          const std::vector<std::string>& locales) {
    const auto fallback = lookup(keys, key);
    if (!fallback) return std::nullopt;
    for (const auto& locale : locales) {
        const auto variant = std::string(key).append("[").append(locale).append("]");
        if (auto value = lookup(keys, variant)) return value;
    }
    return fallback;
}

Result<char> escape(char ch, bool inList) {
    switch (ch) {
    case 's': return ' ';
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case '\\': return '\\';
    case ';':
        if (inList) return ';';
        break;
    }
    return invalid("Invalid desktop value escape");
}

Result<std::string> stringValue(std::string_view value) {
    std::string decoded;
    decoded.reserve(value.size());
    for (std::size_t pos = 0; pos < value.size(); ++pos) {
        if (value[pos] != '\\') {
            decoded.push_back(value[pos]);
            continue;
        }
        if (++pos == value.size()) return invalid("Incomplete desktop value escape");
        auto ch = escape(value[pos], false);
        if (!ch) return std::unexpected(ch.error());
        decoded.push_back(*ch);
    }
    return decoded;
}

enum class ListOverflow { Truncate, Reject };

// Empty items carry no meaning in desktop lists and are dropped, so a short
// value of separators cannot expand into thousands of strings. Escapes are
// still validated past the item limit.
Result<std::vector<std::string>> listValue(std::string_view value, ListOverflow overflow) {
    std::vector<std::string> items;
    std::string item;
    bool overflowed = false;
    const auto finish = [&] {
        if (item.empty()) return;
        if (items.size() < maxDesktopListItems) items.push_back(std::move(item));
        else overflowed = true;
        item.clear();
    };
    for (std::size_t pos = 0; pos < value.size(); ++pos) {
        const char ch = value[pos];
        if (ch == ';') {
            finish();
        } else if (ch == '\\') {
            if (++pos == value.size()) return invalid("Incomplete desktop list escape");
            auto escaped = escape(value[pos], true);
            if (!escaped) return std::unexpected(escaped.error());
            item.push_back(*escaped);
        } else {
            item.push_back(ch);
        }
    }
    finish();
    if (overflowed && overflow == ListOverflow::Reject) return invalid("Desktop list has too many items");
    return items;
}

Result<bool> booleanValue(const Keys& keys, std::string_view key) {
    const auto value = lookup(keys, key);
    if (!value || *value == "false") return false;
    if (*value == "true") return true;
    return invalid("Invalid desktop boolean");
}

bool execReserved(char ch) noexcept {
    return std::string_view("\"'\\><~|&;$*?#()\n\r").contains(ch) || ch == backtick;
}

Result<std::string> readArgument(std::string_view& text, bool quoted) {
    if (quoted) text.remove_prefix(1);
    std::string arg;
    while (!text.empty()) {
        auto ch = text.front();
        if (!quoted && horizontalSpace(ch)) break;
        text.remove_prefix(1);
        if (quoted && ch == '"') {
            if (!text.empty() && !horizontalSpace(text.front()))
                return invalid("Desktop Exec quoted argument must end at a separator");
            return arg;
        }
        if (quoted && ch == '\\') {
            if (text.empty()) return invalid("Incomplete desktop Exec quote escape");
            ch = text.front();
            text.remove_prefix(1);
            if (ch != '"' && ch != '\\' && ch != '$' && ch != backtick)
                return invalid("Invalid desktop Exec quote escape");
        } else if (quoted ? (ch == '$' || ch == backtick) : execReserved(ch)) {
            return invalid("Unescaped reserved character in desktop Exec");
        }
        arg.push_back(ch);
    }
    if (quoted) return invalid("Unclosed desktop Exec quote");
    return arg;
}

struct ExecFields {
    std::string_view name;
    std::string_view icon;
    std::string_view location;
};

std::size_t argvBytes(const std::vector<std::string>& argv) {
    std::size_t bytes = 0;
    for (const auto& argument : argv) {
        bytes += argument.size() + 1;
    }
    return bytes;
}

Result<std::vector<std::string>> execValue(std::string_view raw, const ExecFields& fields) {
    constexpr std::size_t maxExecBytes = 16 * 1024;
    auto decoded = stringValue(raw);
    if (!decoded) return std::unexpected(decoded.error());

    std::vector<std::string> argv;
    std::size_t remaining = maxExecBytes;
    bool fileCodeSeen = false;
    for (auto text = trimLeft(*decoded); !text.empty(); text = trimLeft(text)) {
        const bool quoted = text.front() == '"';
        auto argument = readArgument(text, quoted);
        if (!argument) return std::unexpected(argument.error());
        std::string expanded;
        bool retainEmpty = quoted;
        for (std::size_t pos = 0; pos < argument->size(); ++pos) {
            const auto ch = (*argument)[pos];
            if (ch != '%') {
                expanded.push_back(ch);
                continue;
            }
            if (++pos == argument->size()) return invalid("Incomplete desktop Exec field code");
            const auto code = (*argument)[pos];
            if (code == '%') {
                expanded.push_back('%');
                continue;
            }
            if (quoted || argv.empty()) return invalid("Desktop Exec field code in an invalid position");
            if (std::string_view("fFuU").contains(code)) {
                if (std::exchange(fileCodeSeen, true))
                    return invalid("Multiple file or URL field codes in desktop Exec");
            } else if (!std::string_view("ick").contains(code)) {
                return invalid("Unknown or deprecated desktop Exec field code");
            }
            if (std::string_view("FUi").contains(code) && argument->size() != 2)
                return invalid("Desktop Exec field code requires a standalone argument");
            if (code == 'i' && !fields.icon.empty()) {
                constexpr std::string_view option = "--icon";
                const auto bytes = option.size() + fields.icon.size() + 2;
                if (bytes > remaining) return invalid("Expanded desktop Exec exceeds its byte limit");
                if (argv.size() + 2 > maxDesktopArguments) return invalid("Desktop Exec has too many arguments");
                remaining -= bytes;
                argv.emplace_back(option);
                argv.emplace_back(fields.icon);
            } else if (code == 'c' || code == 'k') {
                const auto substitute = code == 'c' ? fields.name : fields.location;
                if (expanded.size() >= remaining || substitute.size() >= remaining - expanded.size())
                    return invalid("Expanded desktop Exec exceeds its byte limit");
                expanded.append(substitute);
                retainEmpty = true;
            }
        }
        if (!expanded.empty() || retainEmpty) {
            if (expanded.size() >= remaining) return invalid("Expanded desktop Exec exceeds its byte limit");
            if (argv.size() >= maxDesktopArguments) return invalid("Desktop Exec has too many arguments");
            remaining -= expanded.size() + 1;
            argv.push_back(std::move(expanded));
        }
    }
    if (argv.empty() || argv.front().empty() || argv.front().contains('=') ||
        (argv.front().contains('/') && argv.front().front() != '/'))
        return invalid("Desktop Exec executable is missing or invalid");
    return argv;
}

std::string displayIcon(std::string_view icon) {
    if (icon == "." || icon == ".." ||
        std::ranges::any_of(icon, [](char ch) {
            const auto byte = static_cast<unsigned char>(ch);
            return ch == '/' || ch == '\\' || byte < 0x20 || byte == 0x7F;
        })) {
        return {};
    }
    return std::string(icon);
}

Result<bool> showInDesktop(const Keys& keys, const DesktopEntryEnvironment& environment) {
    const auto only = lookup(keys, "OnlyShowIn");
    // Truncating a visibility list could change which desktops it names.
    auto included = listValue(only.value_or(""), ListOverflow::Reject);
    auto excluded = listValue(lookup(keys, "NotShowIn").value_or(""), ListOverflow::Reject);
    if (!included) return std::unexpected(included.error());
    if (!excluded) return std::unexpected(excluded.error());
    for (const auto& desktop : environment.currentDesktops) {
        const bool show = std::ranges::contains(*included, desktop);
        const bool hide = std::ranges::contains(*excluded, desktop);
        if (show && hide) return invalid("Desktop occurs in both visibility lists");
        if (show || hide) return show;
    }
    return !only;
}

std::vector<DesktopAction> readActions(const Groups& groups, const std::vector<std::string>& ids,
                                       const std::vector<std::string>& locales, const ExecFields& fields,
                                       std::size_t remaining) {
    std::vector<DesktopAction> actions;
    constexpr std::size_t maxActions = 64;
    for (const auto& id : ids) {
        if (actions.size() == maxActions) break;
        if (id.empty() || !std::ranges::all_of(id, plainKeyChar) ||
            std::ranges::find(actions, id, &DesktopAction::id) != actions.end()) continue;
        const auto group = groups.find(std::string("Desktop Action ").append(id));
        if (group == groups.end()) continue;
        const auto& keys = group->second;
        auto name = stringValue(localized(keys, "Name", locales).value_or(""));
        auto icon = stringValue(lookup(keys, "Icon").value_or(""));
        auto argv = execValue(lookup(keys, "Exec").value_or(""), fields);
        if (name && !name->empty() && icon && argv) {
            const auto bytes = argvBytes(*argv);
            if (bytes > remaining) continue;
            remaining -= bytes;
            actions.push_back({id, std::move(*name), displayIcon(*icon), std::move(*argv)});
        }
    }
    return actions;
}

Result<std::optional<DesktopEntry>> parseEntry(std::string_view text,
                                               const DesktopEntryEnvironment& environment,
                                               std::string_view location) {
    auto groups = readGroups(text);
    if (!groups) return std::unexpected(groups.error());
    const auto& keys = groups->find(mainGroup)->second;

    auto hidden = booleanValue(keys, "Hidden");
    if (!hidden) return std::unexpected(hidden.error());
    if (*hidden) return std::nullopt;
    const auto type = lookup(keys, "Type");
    if (!type) return invalid("Desktop entry has no type");
    if (*type != "Application") return std::nullopt;
    auto noDisplay = booleanValue(keys, "NoDisplay");
    auto shown = showInDesktop(keys, environment);
    if (!noDisplay) return std::unexpected(noDisplay.error());
    if (!shown) return std::unexpected(shown.error());
    if (*noDisplay || !*shown) return std::nullopt;
    if (const auto raw = lookup(keys, "TryExec")) {
        auto executable = stringValue(*raw);
        if (!executable) return std::unexpected(executable.error());
        if (executable->empty() ||
            (executable->contains('/') && executable->front() != '/') ||
            !environment.tryExec || !environment.tryExec(*executable))
            return std::nullopt;
    }

    const auto locales = localeFallbacks(environment.locale);
    auto name = stringValue(localized(keys, "Name", locales).value_or(""));
    if (!name) return std::unexpected(name.error());
    if (name->empty()) return invalid("Desktop entry has no name");
    auto genericName = stringValue(localized(keys, "GenericName", locales).value_or(""));
    if (!genericName) return std::unexpected(genericName.error());
    auto icon = stringValue(lookup(keys, "Icon").value_or(""));
    if (!icon) return std::unexpected(icon.error());
    auto keywords = listValue(localized(keys, "Keywords", locales).value_or(""), ListOverflow::Truncate);
    if (!keywords) return std::unexpected(keywords.error());
    const ExecFields fields{*name, *icon, location};
    auto argv = execValue(lookup(keys, "Exec").value_or(""), fields);
    if (!argv) return std::unexpected(argv.error());
    auto workingDirectory = stringValue(lookup(keys, "Path").value_or(""));
    if (!workingDirectory) return std::unexpected(workingDirectory.error());
    auto terminal = booleanValue(keys, "Terminal");
    if (!terminal) return std::unexpected(terminal.error());
    auto actionIds = listValue(lookup(keys, "Actions").value_or(""), ListOverflow::Truncate);
    if (!actionIds) return std::unexpected(actionIds.error());
    auto actions = readActions(*groups, *actionIds, locales, fields, maxDesktopFileBytes - argvBytes(*argv));
    return DesktopEntry{
        std::move(*name), std::move(*genericName), displayIcon(*icon), std::move(*keywords),
        std::move(actions), std::move(*argv), std::move(*workingDirectory), *terminal,
    };
}

} // namespace

std::size_t desktopEntryFootprint(const DesktopEntry& entry) noexcept {
    const auto text = [](const std::string& value) { return sizeof(std::string) + value.size(); };
    const auto list = [&](const std::vector<std::string>& values) {
        std::size_t bytes = sizeof(values);
        for (const auto& value : values) bytes += text(value);
        return bytes;
    };
    std::size_t bytes = sizeof(DesktopEntry) + text(entry.name) + text(entry.genericName) +
        text(entry.icon) + list(entry.keywords) + list(entry.argv) + text(entry.workingDirectory);
    for (const auto& action : entry.actions) {
        bytes += sizeof(DesktopAction) + text(action.id) + text(action.name) + text(action.icon) +
            list(action.argv);
    }
    return bytes;
}

Result<std::optional<DesktopEntry>> parseDesktopEntry(std::string_view text,
                                                     const DesktopEntryEnvironment& environment,
                                                     std::string_view location) {
    try {
        if (location.size() > maxDesktopValueBytes || !detail::validUtf8(location)) {
            return invalid("Invalid desktop file location");
        }
        return parseEntry(text, environment, location);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Desktop entry allocation failed");
    } catch (...) {
        return fail(ErrorCode::EXT_001, "Desktop entry lookup failed");
    }
}

} // namespace jgt::launcher
