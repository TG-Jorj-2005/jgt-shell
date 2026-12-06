#include <jgt/config/config.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <set>
#include <sys/stat.h>

#include <jgt/core/detail/bounded_json.hpp>

namespace jgt::config {
namespace {

using Json = nlohmann::json;
namespace fs = std::filesystem;
constexpr auto invalidCode = ErrorCode::CONFIG_001;
constexpr auto activeName = "config.json";
constexpr auto lkgName = "config.last-known-good.json";

LoadedConfig invalidDocument() {
    LoadedConfig result;
    result.issues.push_back({"", invalidCode});
    return result;
}

bool safeText(std::string_view value, std::size_t limit) {
    return !value.empty() && value.size() <= limit &&
        std::ranges::none_of(value, [](unsigned char ch) { return ch < 32 || ch == 127; });
}

bool identifier(std::string_view value, bool theme = false) {
    constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    if (value.empty() || value.size() > 128 || chars.find(value.front()) == chars.npos) {
        return false;
    }
    return std::ranges::all_of(value, [&](char ch) {
        return chars.find(ch) != chars.npos || ch == '.' || ch == '-' || ch == '_' ||
            (theme && ch == ':');
    });
}

bool color(std::string_view value) {
    return value.size() == 7 && value.front() == '#' &&
        value.substr(1).find_first_not_of("0123456789abcdefABCDEF") == value.npos;
}

// Version zero has no published schema. Future legacy transforms belong here.
std::optional<Json> migrate(Json, std::uint64_t) {
    return std::nullopt;
}

class Validator {
public:
    explicit Validator(std::vector<Issue>& issues) : issues_(issues) {}

    void issue(std::string path, bool warning = false, ErrorCode code = invalidCode) {
        // Keep reporting bounded even for a document made entirely of unknown keys.
        if (issues_.size() < 256 || (!warning && !hasError_)) {
            issues_.push_back({std::move(path), code, warning});
        }
        hasError_ |= !warning;
    }

    template<class Callback>
    void object(const Json& value, const Json::json_pointer& path, Callback member,
                bool unknownWarning = true) {
        if (!value.is_object()) {
            issue(path.to_string());
            return;
        }
        for (const auto& [key, child] : value.items()) {
            const auto pointer = path / key;
            if (!member(key, child, pointer)) {
                issue(pointer.to_string(), unknownWarning);
            }
        }
    }

    template<class Enum>
    void choice(const Json& value, const Json::json_pointer& path, Enum& out,
                std::initializer_list<std::string_view> names) {
        std::size_t index = 0;
        for (const auto name : names) {
            if (value == name) {
                out = static_cast<Enum>(index);
                return;
            }
            ++index;
        }
        issue(path.to_string());
    }

    void flag(const Json& value, const Json::json_pointer& path, bool& out) {
        if (value.is_boolean()) {
            out = value.get<bool>();
        } else {
            issue(path.to_string());
        }
    }
    template<class Number>
    void number(const Json& value, const Json::json_pointer& path, Number& out,
                int min, int max) {
        if (value.is_number()) {
            const auto number = value.get<double>();
            if (number >= min && number <= max &&
                (!std::is_integral_v<Number> || std::trunc(number) == number)) {
                out = static_cast<Number>(number);
                return;
            }
        }
        issue(path.to_string());
    }

    void edge(const Json& value, const Json::json_pointer& path, Edge& out) {
        choice(value, path, out, {"top", "bottom", "left", "right"});
    }

    template<class Item, class Parse>
    void array(const Json& value, const Json::json_pointer& path, std::vector<Item>& out,
               std::size_t limit, Parse parse) {
        if (!value.is_array() || value.size() > limit) {
            issue(path.to_string());
            return;
        }
        out.clear();
        std::set<Item> seen;
        for (std::size_t i = 0; i < value.size(); ++i) {
            auto item = parse(value[i]);
            if (item && seen.insert(*item).second) {
                out.push_back(std::move(*item));
            } else {
                issue((path / i).to_string());
            }
        }
    }

    bool unsupported(std::string_view key, const Json::json_pointer& path,
                     std::initializer_list<std::string_view> names) {
        if (std::ranges::find(names, key) == names.end()) {
            return false;
        }
        issue(path.to_string(), true);
        return true;
    }

private:
    std::vector<Issue>& issues_;
    bool hasError_ = false;
};

template<class Set>
bool barField(std::string_view key, const Json& item, const Json::json_pointer& path,
              Validator& v, Set set) {
    using Bar = ConfigSnapshot::Bar;
    constexpr std::pair<std::string_view, bool Bar::*> flags[] = {
        {"enabled", &Bar::enabled}, {"reserveSpace", &Bar::reserveSpace},
        {"showDate", &Bar::showDate}, {"showSeconds", &Bar::showSeconds},
    };
    struct Bound { std::string_view key; double Bar::* member; int min, max; };
    constexpr Bound bounds[] = {
        {"height", &Bar::height, 32, 96}, {"widthPercent", &Bar::widthPercent, 30, 100},
        {"marginX", &Bar::marginX, 0, 400}, {"edgeMargin", &Bar::edgeMargin, 0, 200},
        {"maxWidth", &Bar::maxWidth, 400, 7680}, {"radius", &Bar::radius, 0, 24},
    };
    if (const auto flag = std::ranges::find(flags, key, &std::pair<std::string_view, bool Bar::*>::first);
        flag != std::end(flags)) {
        set(flag->second, [&](auto& value) { v.flag(item, path, value); });
    } else if (const auto bound = std::ranges::find(bounds, key, &Bound::key);
               bound != std::end(bounds)) {
        set(bound->member, [&](auto& value) { v.number(item, path, value, bound->min, bound->max); });
    } else if (key == "position") {
        set(&Bar::position, [&](auto& value) { v.edge(item, path, value); });
    } else if (key == "widgetOrder") {
        set(&Bar::widgetOrder, [&](auto& value) {
            v.array(item, path, value, 12, [](const Json& entry) -> std::optional<BarWidget> {
                const auto* id = entry.get_ptr<const std::string*>();
                if (!id) {
                    return {};
                }
                const auto found = std::ranges::find(barWidgetIds, *id);
                return found == barWidgetIds.end() ? std::nullopt :
                    std::optional{static_cast<BarWidget>(found - barWidgetIds.begin())};
            });
        });
    } else {
        return v.unsupported(key, path, {"shadow", "showBranding", "showTray", "clockFormat",
                                        "dateFormat", "titleMaxChars", "showAppName"});
    }
    return true;
}

template<class Set>
bool dockField(std::string_view key, const Json& item, const Json::json_pointer& path,
               Validator& v, Set set) {
    using Dock = ConfigSnapshot::Dock;
    constexpr std::pair<std::string_view, bool Dock::*> flags[] = {
        {"enabled", &Dock::enabled}, {"autoHide", &Dock::autoHide},
        {"showRunning", &Dock::showRunning}, {"groupWindows", &Dock::groupWindows},
    };
    if (const auto flag = std::ranges::find(flags, key, &std::pair<std::string_view, bool Dock::*>::first);
        flag != std::end(flags)) {
        set(flag->second, [&](auto& value) { v.flag(item, path, value); });
    } else if (key == "position") {
        set(&Dock::position, [&](auto& value) { v.edge(item, path, value); });
    } else if (key == "iconSize") {
        set(&Dock::iconSize, [&](auto& value) { v.number(item, path, value, 24, 96); });
    } else if (key == "hideDelayMs") {
        set(&Dock::hideDelayMs, [&](auto& value) { v.number(item, path, value, 0, 5000); });
    } else if (key == "triggerSize") {
        set(&Dock::triggerSize, [&](auto& value) { v.number(item, path, value, 1, 20); });
    } else if (key == "pinnedApps") {
        set(&Dock::pinnedApps, [&](auto& value) {
            v.array(item, path, value, 128, [](const Json& entry) -> std::optional<std::string> {
                const auto* id = entry.get_ptr<const std::string*>();
                if (!id || !safeText(*id, 255) || id->find('/') != id->npos || *id == "." || *id == "..") {
                    return {};
                }
                return *id;
            });
        });
    } else {
        return false;
    }
    return true;
}

template<class Set>
bool wallpaperField(std::string_view key, const Json& item, const Json::json_pointer& path,
                    Validator& v, Set set) {
    using Wallpaper = ConfigSnapshot::Wallpaper;
    const auto* string = item.get_ptr<const std::string*>();
    if (key == "path" || key == "directory") {
        set(key == "path" ? &Wallpaper::path : &Wallpaper::directory, [&](auto& value) {
            if (item.is_null()) {
                value.reset();
            } else if (string && safeText(*string, 4096)) {
                value = *string;
            } else {
                v.issue(path.to_string());
            }
        });
    } else if (key == "intervalMinutes") {
        set(&Wallpaper::intervalMinutes, [&](auto& value) { v.number(item, path, value, 0, 1440); });
    } else if (key == "color" || key == "backgroundColor") {
        set(&Wallpaper::color, [&](auto& value) {
            if (string && color(*string)) {
                value = *string;
            } else {
                v.issue(path.to_string());
            }
        });
    } else {
        return v.unsupported(key, path, {"enabled", "shuffle", "fadeMs",
                                        "fillMode", "dynamicPalette", "collectionId"});
    }
    return true;
}

template<class Target>
bool layoutGroup(std::string_view group, const Json& value, const Json::json_pointer& path,
                 Target& out, Validator& v) {
    auto parse = [&](auto& settings, auto field) {
        v.object(value, path, [&](const auto& key, const Json& item, const auto& pointer) {
            return field(key, item, pointer, v, [&](auto member, auto read) {
                if constexpr (std::is_same_v<Target, ConfigSnapshot::MonitorOverride>) {
                    read(settings.values.*member);
                    settings.members.emplace_back(member);
                } else {
                    read(settings.*member);
                }
            });
        }, false);
    };
    if (group == "bar") {
        parse(out.bar, [](auto&&... args) { return barField(args...); });
    } else if (group == "dock") {
        parse(out.dock, [](auto&&... args) { return dockField(args...); });
    } else if (group == "wallpaper") {
        parse(out.wallpaper, [](auto&&... args) { return wallpaperField(args...); });
    } else {
        return false;
    }
    return true;
}

void fields(const Json& json, ConfigSnapshot& out, Validator& v) {
    v.object(json, Json::json_pointer{}, [&](const auto& group, const Json& value, const auto& path) {
        if (group == "schemaVersion") {
            return true;
        }
        if (layoutGroup(group, value, path, out, v)) {
            return true;
        }
        if (group == "shortcuts") {
            v.object(value, path, [&](const auto& key, const Json& item, const auto& at) {
                const auto spec = std::ranges::find(shortcutSchema, key, &ShortcutSpec::key);
                if (spec == shortcutSchema.end()) {
                    return false;
                }
                const auto* chord = item.get_ptr<const std::string*>();
                if (chord) {
                    auto normalized = normalizeShortcut(*chord);
                    if (normalized) {
                        out.shortcuts.chords[static_cast<std::size_t>(spec->action)] = std::move(*normalized);
                        return true;
                    }
                }
                v.issue(at.to_string(), false, ErrorCode::SETTINGS_002);
                return true;
            });
            if (const auto conflict = shortcutIssue(out.shortcuts)) {
                const auto& spec = shortcutSchema[static_cast<std::size_t>(conflict->action)];
                v.issue((path / std::string(spec.key)).to_string(), false, conflict->code);
            }
            return true;
        }
        if (group == "monitors") {
            if (!value.is_object() || value.size() > 64) {
                v.issue(path.to_string());
                return true;
            }
            for (const auto& [key, monitor] : value.items()) {
                const auto at = path / key;
                if (key.empty() || key.size() > 512 || key.find('\0') != key.npos) {
                    v.issue(at.to_string());
                    continue;
                }
                auto& override = out.monitors[key];
                v.object(monitor, at, [&](const auto& name, const Json& section, const auto& pointer) {
                    return layoutGroup(name, section, pointer, override, v);
                }, false);
            }
            return true;
        }
        constexpr std::string_view groups[] = {
            "general", "profiles", "graphics", "render",
            "diagnostics", "accessibility", "notifications", "launcher", "clipboard"
        };
        if (std::ranges::find(groups, group) == std::end(groups)) {
            return false;
        }
        v.object(value, path, [&](const auto& key, const Json& item, const auto& pointer) {
            const auto* string = item.get_ptr<const std::string*>();
            if (group == "general" && key == "theme") {
                if (string && identifier(*string, true)) {
                    out.theme = *string;
                } else {
                    v.issue(pointer.to_string());
                }
            } else if (group == "profiles" && (key == "graphics" || key == "energy")) {
                v.object(item, pointer, [&](const auto& member, const Json& entry, const auto& at) {
                    if (member != "mode") {
                        return false;
                    }
                    if (key == "graphics") {
                        v.choice(entry, at, out.profile, {"auto", "lite", "balanced", "ultra", "custom"});
                    } else {
                        v.choice(entry, at, out.energy, {"eco", "balanced", "performance"});
                    }
                    return true;
                });
            } else if (group == "notifications" && key == "mode") {
                v.choice(item, pointer, out.notifications.mode, {"bridge", "server", "disabled"});
            } else if (group == "notifications" && key == "toasts") {
                v.flag(item, pointer, out.notifications.popups);
            } else if (group == "notifications" && key == "doNotDisturb") {
                v.flag(item, pointer, out.notifications.doNotDisturb);
            } else if (group == "notifications" && key == "output") {
                if (item.is_null()) out.notifications.output.reset();
                else if (string && !string->empty() && safeText(*string, 255)) out.notifications.output = *string;
                else v.issue(pointer.to_string());
            } else if (group == "launcher" && key == "terminal") {
                if (item.is_null()) out.launcher.terminal.clear();
                else if (string && !string->empty() && safeText(*string, 4096)) {
                    out.launcher.terminal = {*string};
                } else if (item.is_array() && !item.empty() && item.size() <= 32) {
                    // The program must be named; later arguments may be empty.
                    std::vector<std::string> argv;
                    for (const auto& arg : item) {
                        const auto* text = arg.get_ptr<const std::string*>();
                        if (!text || !(safeText(*text, 4096) || (!argv.empty() && text->empty()))) break;
                        argv.push_back(*text);
                    }
                    if (argv.size() == item.size()) out.launcher.terminal = std::move(argv);
                    else v.issue(pointer.to_string());
                } else v.issue(pointer.to_string());
            } else if (group == "clipboard" && key == "enabled") {
                v.flag(item, pointer, out.clipboard.enabled);
            } else if (group == "clipboard" && key == "persist") {
                v.flag(item, pointer, out.clipboard.persist);
            } else if (group == "clipboard" && key == "images") {
                v.flag(item, pointer, out.clipboard.images);
            } else if (group == "graphics" && key == "softwareRendering") {
                v.choice(item, pointer, out.graphics.softwareRendering, {"notify", "refuse", "allow"});
            } else if (group == "graphics" && key == "eglVendor") {
                v.choice(item, pointer, out.graphics.eglVendor, {"auto", "system", "mesa"});
            } else if (group == "render" && key == "partialRedraw") {
                v.flag(item, pointer, out.render.partialRedraw);
            } else if (group == "diagnostics" && (key == "moduleLevels" || key == "verbosity")) {
                if (item.size() > 32) {
                    v.issue(pointer.to_string());
                } else {
                    v.object(item, pointer, [&](const auto& module, const Json& entry, const auto& at) {
                        if (identifier(module)) {
                            v.choice(entry, at, out.diagnostics.verbosity[module],
                                     {"trace", "debug", "info", "warn", "error"});
                        } else {
                            v.issue(at.to_string());
                        }
                        return true;
                    });
                }
            } else if (group == "accessibility" && (key == "reduceMotion" || key == "reducedMotion")) {
                v.flag(item, pointer, out.accessibility.reducedMotion);
            } else if (group == "accessibility" && key == "textScale") {
                const auto scale = item.is_number() ? item.get<double>() : 0.0;
                if (scale >= 0.75 && scale <= 2.0) out.accessibility.textScale = static_cast<float>(scale);
                else v.issue(pointer.to_string());
            } else if (group == "accessibility" && key == "highContrast") {
                v.flag(item, pointer, out.accessibility.highContrast);
            } else {
                return false;
            }
            return true;
        });
        return true;
    });
}

Result<std::string> timestamp() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto utc = system_clock::to_time_t(floor<seconds>(now));
    std::tm time{};
    char stamp[24]{};
    if (!::gmtime_r(&utc, &time) || !std::strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &time)) {
        return fail(ErrorCode::CONFIG_002, "Could not timestamp configuration backup");
    }
    return std::string(stamp) + "-" +
        std::to_string(duration_cast<nanoseconds>(now.time_since_epoch()).count());
}

Result<void> preserveInvalid(int directory, std::variant<std::string_view, int> source) {
    const auto suffix = timestamp();
    if (!suffix) {
        return std::unexpected(suffix.error());
    }
    // Bounded on every launch: an oversized original is kept as its first archiveCopyBytes,
    // an unchanged invalid file is not archived again, and at most archiveKeep copies remain.
    const auto archived = os::archiveInvalidAt(directory, activeName, *suffix, source,
        {.maxCopyBytes = archiveCopyBytes, .keep = archiveKeep});
    if (!archived) {
        return std::unexpected(archived.error());
    }
    return {};
}

Result<os::UniqueFd> openBackups(const fs::path& state, bool create) {
    constexpr int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
    const auto directory = os::openStorageDirectory(state);
    if (!directory) {
        return std::unexpected(directory.error());
    }
    if (create && ::mkdirat(directory->get(), "backups", 0700) != 0 && errno != EEXIST) {
        return fail(ErrorCode::CONFIG_002, "Could not create backup directory", errno);
    }
    os::UniqueFd backups(::openat(directory->get(), "backups", flags));
    if (!backups) {
        return fail(ErrorCode::CONFIG_002, "Could not open backup directory", errno);
    }
    return backups;
}

Result<std::string> readLastKnownGood(const fs::path& state) {
    const auto backups = openBackups(state, false);
    if (!backups) {
        return std::unexpected(backups.error());
    }
    return os::readFileBoundedAt(backups->get(), lkgName, maxBytes);
}

} // namespace

ConfigSnapshot::Layout ConfigSnapshot::effective(std::string_view monitorKey) const {
    Layout result{bar, dock, wallpaper};
    if (const auto found = monitors.find(monitorKey); found != monitors.end()) {
        found->second.bar.apply(result.bar);
        found->second.dock.apply(result.dock);
        found->second.wallpaper.apply(result.wallpaper);
    }
    return result;
}

bool LoadedConfig::valid() const {
    return std::ranges::none_of(issues, [](const auto& issue) { return !issue.warning; });
}

LoadedConfig validate(std::string_view document) try {
    LoadedConfig result;
    auto parsed = document.size() <= maxBytes ? core::detail::BoundedJson::parse(document, 64) : std::nullopt;
    if (!parsed || !parsed->is_object()) {
        result.issues.push_back({"", invalidCode});
        return result;
    }
    const auto version = parsed->find("schemaVersion");
    if (version == parsed->end() || !version->is_number_integer()) {
        result.issues.push_back({"/schemaVersion", invalidCode});
        return result;
    }
    if (*version != 1) {
        if (*version >= 0 && *version < 1) {
            const auto previous = version->get<std::uint64_t>();
            parsed = migrate(std::move(*parsed), previous);
        } else {
            parsed.reset();
        }
        if (!parsed) {
            result.issues.push_back({"/schemaVersion", ErrorCode::CONFIG_003});
            return result;
        }
    }
    Validator validator(result.issues);
    fields(*parsed, result.snapshot, validator);
    if (result.valid()) {
        result.source = Source::Active;
    }
    return result;
} catch (const nlohmann::json::exception&) {
    return invalidDocument();
}

Result<LoadedConfig> validateFile(const fs::path& path) {
    auto bytes = os::readFileBounded(path, maxBytes);
    if (!bytes) {
        if (bytes.error().systemError == EFBIG) {
            return invalidDocument();
        }
        return std::unexpected(bytes.error());
    }
    auto result = validate(*bytes);
    auto hash = os::hashContent(*bytes);
    if (!hash) {
        return std::unexpected(hash.error());
    }
    result.revision = *hash;
    return result;
}

fs::path ConfigStore::activePath() const {
    return paths_.path(os::XdgDir::Config) / activeName;
}

Result<LoadedConfig> ConfigStore::inspect() const { return read(false); }
Result<LoadedConfig> ConfigStore::load() const { return read(true); }

LoadedConfig ConfigStore::loadLastKnownGood() const {
    if (paths_.path(os::XdgDir::State).empty()) return {};
    if (const auto fallback = readLastKnownGood(paths_.path(os::XdgDir::State)); fallback) {
        auto validated = validate(*fallback);
        if (validated.valid()) {
            validated.source = Source::LastKnownGood;
            return validated;
        }
    }
    return {};
}

Result<ConfigDocument> ConfigStore::document() const {
    if (paths_.path(os::XdgDir::Config).empty()) {
        return fail(ErrorCode::CONFIG_002, "Config directory is unavailable");
    }
    auto bytes = os::readFileBounded(activePath(), maxBytes);
    if (!bytes) {
        if (bytes.error().systemError == ENOENT) {
            return ConfigDocument{R"({"schemaVersion":1})" "\n", {}};
        }
        return std::unexpected(bytes.error());
    }
    const auto revision = os::hashContent(*bytes);
    if (!revision) {
        return std::unexpected(revision.error());
    }
    return ConfigDocument{std::move(*bytes), *revision};
}

Result<LoadedConfig> ConfigStore::read(bool preserve) const {
    if (paths_.path(os::XdgDir::Config).empty()) {
        return fail(ErrorCode::CONFIG_002, "Config directory is unavailable");
    }
    const auto directory = os::openStorageDirectory(paths_.path(os::XdgDir::Config));
    const auto source = directory ? os::openFileForReadAt(directory->get(), activeName) :
        Result<os::UniqueFd>(std::unexpected(directory.error()));
    auto bytes = source ? os::readFileBounded(source->get(), maxBytes) :
        Result<std::string>(std::unexpected(source.error()));
    const bool missing = !source && source.error().systemError == ENOENT;
    auto result = bytes ? validate(*bytes) : missing ? LoadedConfig{} : invalidDocument();
    if (bytes) {
        auto hash = os::hashContent(*bytes);
        if (!hash) {
            return std::unexpected(hash.error());
        }
        result.revision = *hash;
    }
    if (result.source == Source::Active) {
        return result;
    }
    if (preserve && !missing) {
        const auto saved = bytes ? preserveInvalid(directory->get(), std::string_view(*bytes)) :
            source && bytes.error().systemError == EFBIG ? preserveInvalid(directory->get(), source->get()) :
            Result<void>(std::unexpected(bytes.error()));
        if (!saved) {
            result.issues.push_back({"", ErrorCode::CONFIG_002});
        }
    }
    auto fallback = loadLastKnownGood();
    result.snapshot = std::move(fallback.snapshot);
    result.source = fallback.source;
    return result;
}

Result<Revision> ConfigStore::commit(std::string_view edit, Revision base, BackupStyle backup,
                                     std::optional<core::MonoTime> lockDeadline) const {
    if (!validate(edit).valid()) {
        return fail(invalidCode, "Configuration edit failed validation");
    }
    if (auto ready = paths_.ensureDir(os::XdgDir::Config); !ready) {
        return std::unexpected(ready.error());
    }
    const auto directory = os::openStorageDirectory(paths_.path(os::XdgDir::Config));
    if (!directory) {
        return std::unexpected(directory.error());
    }
    auto lock = lockDeadline ? os::FileLock::acquireAt(directory->get(), *lockDeadline)
                             : os::FileLock::acquireAt(directory->get(), true);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    return commitLocked(directory->get(), edit, base, false, backup, lockDeadline);
}

Result<Revision> ConfigStore::commitLocked(int directory, std::string_view edit, Revision base, bool restore,
                                           BackupStyle backup,
                                           std::optional<core::MonoTime> lockDeadline) const {
    const auto source = os::openFileForReadAt(directory, activeName);
    const auto old = source ? os::readFileBounded(source->get(), maxBytes) :
        Result<std::string>(std::unexpected(source.error()));
    Revision current;
    if (old) {
        auto hash = os::hashContent(*old);
        if (!hash) {
            return std::unexpected(hash.error());
        }
        current = *hash;
    } else if (old.error().systemError != ENOENT &&
               !(restore && source && old.error().systemError == EFBIG)) {
        return std::unexpected(old.error());
    }
    if (!restore && current != base) {
        return fail(ErrorCode::CONFIG_004, "Configuration revision changed", {}, ErrorOutcome::NotApplied);
    }
    auto updated = os::hashContent(edit);
    if (!updated) {
        return std::unexpected(updated.error());
    }
    if (current == *updated) {
        return current;
    }
    if ((old && !validate(*old).valid()) || (!old && old.error().systemError == EFBIG)) {
        if (auto saved = old ? preserveInvalid(directory, std::string_view(*old)) :
            preserveInvalid(directory, source->get()); !saved) {
            return std::unexpected(saved.error());
        }
    }
    if (old && backup == BackupStyle::Timestamped) {
        const auto suffix = timestamp();
        if (!suffix) {
            return std::unexpected(suffix.error());
        }
        if (auto saved = os::atomicWriteAt(directory, "config.json.backup-" + *suffix, *old); !saved) {
            return std::unexpected(saved.error());
        }
    }
    if (old && backup == BackupStyle::Rotating) {
        if (auto ready = paths_.ensureDir(os::XdgDir::State); !ready) {
            return std::unexpected(ready.error());
        }
        const auto backups = openBackups(paths_.path(os::XdgDir::State), true);
        if (!backups) {
            return std::unexpected(backups.error());
        }
        if (auto saved = os::rotateBackupsAt(backups->get(), *old,
                [&] { return os::atomicWriteAt(directory, activeName, edit); }, lockDeadline); !saved) {
            return std::unexpected(saved.error());
        }
    } else if (auto written = os::atomicWriteAt(directory, activeName, edit); !written) {
        return std::unexpected(written.error());
    }
    return Revision{*updated};
}

Result<void> ConfigStore::markLastKnownGood(Revision appliedRevision) const {
    if (!appliedRevision) {
        return fail(ErrorCode::CONFIG_004, "No applied configuration revision");
    }
    const auto directory = os::openStorageDirectory(paths_.path(os::XdgDir::Config));
    if (!directory) {
        return std::unexpected(directory.error());
    }
    auto lock = os::FileLock::acquireAt(directory->get(), false);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    const auto contents = os::readFileBoundedAt(directory->get(), activeName, maxBytes);
    if (!contents) {
        return std::unexpected(contents.error());
    }
    auto hash = os::hashContent(*contents);
    if (!hash || appliedRevision != *hash) {
        return fail(ErrorCode::CONFIG_004, "Applied configuration revision changed");
    }
    if (!validate(*contents).valid()) {
        return fail(invalidCode, "Applied configuration failed validation");
    }
    if (auto ready = paths_.ensureDir(os::XdgDir::State); !ready) {
        return ready;
    }
    const auto backups = openBackups(paths_.path(os::XdgDir::State), true);
    if (!backups) {
        return std::unexpected(backups.error());
    }
    return os::atomicWriteAt(backups->get(), lkgName, *contents);
}

Result<void> ConfigStore::restoreLastKnownGood() const {
    if (paths_.path(os::XdgDir::State).empty()) {
        return fail(ErrorCode::CONFIG_002, "State directory is unavailable");
    }
    if (auto ready = paths_.ensureDir(os::XdgDir::Config); !ready) {
        return ready;
    }
    const auto directory = os::openStorageDirectory(paths_.path(os::XdgDir::Config));
    if (!directory) {
        return std::unexpected(directory.error());
    }
    auto lock = os::FileLock::acquireAt(directory->get(), true);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    const auto contents = readLastKnownGood(paths_.path(os::XdgDir::State));
    if (!contents) {
        return std::unexpected(contents.error());
    }
    if (!validate(*contents).valid()) {
        return fail(invalidCode, "Last-known-good configuration failed validation");
    }
    auto committed = commitLocked(directory->get(), *contents, {}, true);
    if (!committed) {
        return std::unexpected(committed.error());
    }
    return {};
}

} // namespace jgt::config
