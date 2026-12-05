#include <jgt/config/config.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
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

    void issue(std::string path, bool warning = false) {
        // Keep reporting bounded even for a document made entirely of unknown keys.
        if (issues_.size() < 256 || (!warning && !hasError_)) {
            issues_.push_back({std::move(path), invalidCode, warning});
        }
        hasError_ |= !warning;
    }

    template<class Callback>
    void object(const Json& value, const Json::json_pointer& path, Callback member) {
        if (!value.is_object()) {
            issue(path.to_string());
            return;
        }
        for (const auto& [key, child] : value.items()) {
            const auto pointer = path / key;
            if (!member(key, child, pointer)) {
                issue(pointer.to_string(), true);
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
private:
    std::vector<Issue>& issues_;
    bool hasError_ = false;
};

void fields(const Json& json, ConfigSnapshot& out, Validator& v) {
    v.object(json, Json::json_pointer{}, [&](const auto& group, const Json& value, const auto& path) {
        if (group == "schemaVersion") {
            return true;
        }
        constexpr std::string_view groups[] = {
            "general", "profiles", "bar", "dock", "wallpaper", "graphics", "render",
            "diagnostics", "accessibility"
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
            } else if (group == "bar" && key == "position") {
                v.choice(item, pointer, out.bar.position, {"top", "bottom", "left", "right"});
            } else if (group == "bar" && key == "height") {
                if (item.is_number() && item >= 32 && item <= 96) {
                    out.bar.height = item.get<double>();
                } else {
                    v.issue(pointer.to_string());
                }
            } else if (group == "bar" && key == "showSeconds") {
                v.flag(item, pointer, out.bar.showSeconds);
            } else if (group == "dock" && key == "enabled") {
                v.flag(item, pointer, out.dock.enabled);
            } else if (group == "dock" && key == "pinnedApps") {
                if (!item.is_array() || item.size() > 128) {
                    v.issue(pointer.to_string());
                } else {
                    std::set<std::string> seen;
                    for (std::size_t i = 0; i < item.size(); ++i) {
                        const auto* id = item[i].get_ptr<const std::string*>();
                        if (!id || !safeText(*id, 255) || id->find('/') != id->npos ||
                            *id == "." || *id == ".." || !seen.insert(*id).second) {
                            v.issue((pointer / i).to_string());
                        } else {
                            out.dock.pinnedApps.push_back(*id);
                        }
                    }
                }
            } else if (group == "wallpaper" && (key == "path" || key == "directory")) {
                if (item.is_null()) {
                    out.wallpaper.path.reset();
                } else if (string && safeText(*string, 4096)) {
                    out.wallpaper.path = *string;
                } else {
                    v.issue(pointer.to_string());
                }
            } else if (group == "wallpaper" && (key == "color" || key == "backgroundColor")) {
                if (string && color(*string)) {
                    out.wallpaper.color = *string;
                } else {
                    v.issue(pointer.to_string());
                }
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
            } else {
                return false;
            }
            return true;
        });
        return true;
    });
}

Result<void> preserveInvalid(const fs::path& path, std::variant<std::string_view, int> source) {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto utc = system_clock::to_time_t(floor<seconds>(now));
    std::tm time{};
    char stamp[24]{};
    if (!::gmtime_r(&utc, &time) || !std::strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &time)) {
        return fail(ErrorCode::CONFIG_002, "Could not timestamp invalid configuration");
    }
    const auto suffix = std::string(stamp) + "-" +
        std::to_string(duration_cast<nanoseconds>(now.time_since_epoch()).count());
    // Bounded on every launch: an oversized original is kept as its first archiveCopyBytes,
    // an unchanged invalid file is not archived again, and at most archiveKeep copies remain.
    const auto archived = os::archiveInvalid(path, suffix, source,
        {.maxCopyBytes = archiveCopyBytes, .keep = archiveKeep});
    if (!archived) {
        return std::unexpected(archived.error());
    }
    return {};
}

Result<std::string> readLastKnownGood(const fs::path& state) {
    constexpr int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
    os::UniqueFd directory(::open(state.c_str(), flags));
    if (!directory) {
        return fail(ErrorCode::CONFIG_002, "Could not open application state directory", errno);
    }
    os::UniqueFd backups(::openat(directory.get(), "backups", flags));
    if (!backups) {
        return fail(ErrorCode::CONFIG_002, "Could not open backup directory", errno);
    }
    return os::readFileBoundedAt(backups.get(), lkgName, maxBytes);
}

} // namespace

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
    return paths_.path(os::XdgDir::Config) / "config.json";
}

fs::path ConfigStore::backupsPath() const {
    return paths_.path(os::XdgDir::State) / "backups";
}

Result<LoadedConfig> ConfigStore::inspect() const { return read(false); }
Result<LoadedConfig> ConfigStore::load() const { return read(true); }

Result<LoadedConfig> ConfigStore::read(bool preserve) const {
    if (paths_.path(os::XdgDir::Config).empty()) {
        return fail(ErrorCode::CONFIG_002, "Config directory is unavailable");
    }
    const auto path = activePath();
    const auto source = os::openFileForRead(path);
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
        const auto saved = bytes ? preserveInvalid(path, std::string_view(*bytes)) :
            source && bytes.error().systemError == EFBIG ? preserveInvalid(path, source->get()) :
            Result<void>(std::unexpected(bytes.error()));
        if (!saved) {
            result.issues.push_back({"", ErrorCode::CONFIG_002});
        }
    }
    result.snapshot = {};
    if (!paths_.path(os::XdgDir::State).empty()) {
        if (const auto fallback = readLastKnownGood(paths_.path(os::XdgDir::State)); fallback) {
            auto validated = validate(*fallback);
            if (validated.valid()) {
                result.snapshot = std::move(validated.snapshot);
                result.source = Source::LastKnownGood;
            }
        }
    }
    return result;
}

Result<Revision> ConfigStore::commit(std::string_view edit, Revision base) const {
    if (!validate(edit).valid()) {
        return fail(invalidCode, "Configuration edit failed validation");
    }
    if (auto ready = paths_.ensureDir(os::XdgDir::Config); !ready) {
        return std::unexpected(ready.error());
    }
    auto lock = os::FileLock::acquire(paths_.path(os::XdgDir::Config));
    if (!lock) {
        return std::unexpected(lock.error());
    }
    return commitLocked(edit, base, false);
}

Result<Revision> ConfigStore::commitLocked(std::string_view edit, Revision base, bool restore) const {
    const auto path = activePath();
    const auto source = os::openFileForRead(path);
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
        if (auto saved = old ? preserveInvalid(path, std::string_view(*old)) :
            preserveInvalid(path, source->get()); !saved) {
            return std::unexpected(saved.error());
        }
    }
    if (old) {
        if (auto ready = paths_.ensureDir(os::XdgDir::State); !ready) {
            return std::unexpected(ready.error());
        }
        if (::mkdir(backupsPath().c_str(), 0700) != 0 && errno != EEXIST) {
            return fail(ErrorCode::CONFIG_002, "Could not create backup directory", errno);
        }
        if (auto saved = os::rotateBackups(backupsPath(), *old,
                [&] { return os::atomicWrite(path, edit); }); !saved) {
            return std::unexpected(saved.error());
        }
    } else if (auto written = os::atomicWrite(path, edit); !written) {
        return std::unexpected(written.error());
    }
    return Revision{*updated};
}

Result<void> ConfigStore::markLastKnownGood(Revision appliedRevision) const {
    if (!appliedRevision) {
        return fail(ErrorCode::CONFIG_004, "No applied configuration revision");
    }
    auto lock = os::FileLock::acquire(paths_.path(os::XdgDir::Config), false);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    const auto contents = os::readFileBounded(activePath(), maxBytes);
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
    if (::mkdir(backupsPath().c_str(), 0700) != 0 && errno != EEXIST) {
        return fail(ErrorCode::CONFIG_002, "Could not create backup directory", errno);
    }
    return os::atomicWrite(backupsPath() / lkgName, *contents);
}

Result<void> ConfigStore::restoreLastKnownGood() const {
    if (paths_.path(os::XdgDir::State).empty()) {
        return fail(ErrorCode::CONFIG_002, "State directory is unavailable");
    }
    if (auto ready = paths_.ensureDir(os::XdgDir::Config); !ready) {
        return ready;
    }
    auto lock = os::FileLock::acquire(paths_.path(os::XdgDir::Config));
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
    auto committed = commitLocked(*contents, {}, true);
    if (!committed) {
        return std::unexpected(committed.error());
    }
    return {};
}

} // namespace jgt::config
