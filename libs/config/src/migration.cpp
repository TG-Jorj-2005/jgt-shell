#include <jgt/config/migration.hpp>

#include <cmath>
#include <fcntl.h>
#include <set>

#include <jgt/core/detail/bounded_json.hpp>

#include "config_edit.hpp"

namespace jgt::config {
namespace {

using Json = nlohmann::json;
namespace fs = std::filesystem;

enum class Conversion { Copy, Milliseconds, DesktopIds };
struct Mapping {
    std::string_view from;
    std::string_view to;
    Conversion conversion = Conversion::Copy;
};

constexpr Mapping mappings[]{
    {"appearance.reduceMotion", "accessibility.reduceMotion"},
    {"bar.enabled", "bar.enabled"},
    {"bar.height", "bar.height"},
    {"bar.widthPercent", "bar.widthPercent"},
    {"bar.marginX", "bar.marginX"},
    {"bar.marginBottom", "bar.edgeMargin"},
    {"bar.maxWidth", "bar.maxWidth"},
    {"bar.radius", "bar.radius"},
    {"bar.reserveSpace", "bar.reserveSpace"},
    {"bar.showDate", "bar.showDate"},
    {"bar.showSeconds", "bar.showSeconds"},
    {"dock.enabled", "dock.enabled"},
    {"dock.autoHide", "dock.autoHide"},
    {"dock.iconSize", "dock.iconSize"},
    {"dock.hideDelay", "dock.hideDelayMs", Conversion::Milliseconds},
    {"dock.triggerHeight", "dock.triggerSize"},
    {"dock.showRunning", "dock.showRunning"},
    {"dock.favorites", "dock.pinnedApps", Conversion::DesktopIds},
    {"shortcuts.launcher", "shortcuts.launcher"},
    {"shortcuts.controlCenter", "shortcuts.controlCenter"},
    {"shortcuts.notifications", "shortcuts.notifications"},
    {"shortcuts.settings", "shortcuts.settings"},
    {"shortcuts.wallpaperNext", "shortcuts.wallpaperNext"},
};

bool containsPath(const fs::path& parent, const fs::path& child) {
    return std::ranges::mismatch(parent, child).in1 == parent.end();
}

Result<fs::path> sourcePath(const fs::path& from, const fs::path& destination) {
    std::error_code error;
    if (from.empty() || destination.empty()) {
        return fail(ErrorCode::MIGRATE_001, "Migration source or destination is unavailable");
    }
    const auto source = fs::canonical(from, error);
    if (error) {
        return fail(ErrorCode::MIGRATE_001, "Could not resolve the QML configuration directory", error.value());
    }
    const auto target = fs::weakly_canonical(destination, error);
    if (error) {
        return fail(ErrorCode::MIGRATE_003, "Could not resolve the JGT configuration directory", error.value());
    }
    if (containsPath(source, target) || containsPath(target, source) ||
        fs::equivalent(source / "config.json", target / "config.json", error)) {
        return fail(ErrorCode::MIGRATE_002, "QML and JGT configuration paths overlap");
    }
    return source;
}

std::string safeLabel(std::string_view key) {
    constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    return !key.empty() && key.size() <= 64 && key.find_first_not_of(chars) == key.npos ?
        std::string(key) : std::string("<redacted>");
}

void record(MigrationReport& report, MigrationItem item) {
    if (report.items.size() < 512) {
        report.items.push_back(std::move(item));
    } else {
        ++report.omitted;
    }
}

Result<void> importGroup(const Json& values, std::string_view group,
                         Json& candidate, MigrationReport& report,
                         std::string_view monitor = {}, std::string_view displayScope = {}) {
    if (!values.is_object()) {
        return fail(ErrorCode::MIGRATE_001, "A legacy settings section must be an object");
    }
    for (const auto& [key, value] : values.items()) {
        const auto id = std::string(group) + "." + key;
        const auto source = std::string(displayScope) + safeLabel(group) + "." + safeLabel(key);
        const auto field = std::ranges::find(mappings, id, &Mapping::from);
        if (field == std::end(mappings)) {
            const bool separateConsent = id == "shortcuts.writeNiriInclude" ||
                id == "notifications.server" || id == "notifications.shellServerApproved" ||
                group == "security" || id == "launcher.terminal" ||
                (group == "system" && key.ends_with("Command"));
            record(report, {MigrationKind::Unmapped, source, {}, MigrationChange::None,
                separateConsent ? "requires separate native selection" : "no supported native mapping"});
            continue;
        }

        auto converted = value;
        std::string_view loss;
        if (field->conversion == Conversion::Milliseconds && value.is_number()) {
            const double delay = value.get<double>();
            if (delay >= 0 && delay <= 5000 && std::round(delay) != delay) {
                converted = static_cast<int>(std::round(delay));
                loss = "rounded fractional milliseconds";
            }
        } else if (field->conversion == Conversion::DesktopIds && value.is_array()) {
            std::set<std::string_view> seen;
            converted = Json::array();
            for (const auto& entry : value) {
                const auto* text = entry.get_ptr<const std::string*>();
                if (!text || seen.insert(*text).second) {
                    converted.push_back(entry);
                } else {
                    loss = "removed duplicate desktop IDs";
                }
            }
        }

        const auto pointer = detail::settingPointer(field->to, monitor);
        const bool present = candidate.contains(pointer);
        const auto change = !present ? MigrationChange::Added :
            candidate.at(pointer) == converted ? MigrationChange::None : MigrationChange::Updated;
        detail::writeSetting(candidate, field->to, std::move(converted), monitor);
        record(report, {loss.empty() ? MigrationKind::Mapped : MigrationKind::Lossy, source,
                        std::string(displayScope) + std::string(field->to), change, loss});
    }
    return {};
}

Result<void> importMonitors(const Json& monitors, Json& candidate, MigrationReport& report) {
    if (!monitors.is_object() || monitors.size() > 64) {
        return fail(ErrorCode::MIGRATE_001, "Legacy monitor overrides are malformed or exceed the limit");
    }
    std::size_t index = 0;
    for (const auto& [monitor, value] : monitors.items()) {
        if (monitor.empty() || monitor.size() > 512 || monitor.find('\0') != monitor.npos || !value.is_object()) {
            return fail(ErrorCode::MIGRATE_001, "Legacy monitor override is malformed");
        }
        const auto scope = "monitors.<" + std::to_string(++index) + ">.";
        for (const auto& [section, settings] : value.items()) {
            if (section == "bar" || section == "dock" || section == "wallpaper") {
                if (auto result = importGroup(settings, section, candidate, report, monitor, scope); !result) {
                    return result;
                }
            } else {
                record(report, {MigrationKind::Unmapped, scope + safeLabel(section), {},
                                MigrationChange::None, "no supported monitor mapping"});
            }
        }
    }
    return {};
}

Result<void> import(const Json& legacy, Json& candidate, MigrationReport& report) {
    for (const auto& [group, value] : legacy.items()) {
        if (group == "version") {
            continue;
        }
        if (group == "monitors") {
            if (auto result = importMonitors(value, candidate, report); !result) {
                return result;
            }
        } else if (group == "appearance" || group == "bar" || group == "dock" || group == "shortcuts" ||
                   group == "launcher" || group == "controlCenter" || group == "notifications" ||
                   group == "wallpaper" || group == "media" || group == "osd" || group == "nightLight" ||
                   group == "security" || group == "system") {
            if (auto result = importGroup(value, group, candidate, report); !result) {
                return result;
            }
        } else {
            record(report, {MigrationKind::Unmapped, safeLabel(group), {}, MigrationChange::None,
                            "unrecognized legacy key"});
        }
    }
    return {};
}

} // namespace

Result<MigrationReport> migrateQml(const os::XdgPaths& paths, const fs::path& from, MigrationMode mode) try {
    const auto& destination = paths.path(os::XdgDir::Config);
    const auto source = sourcePath(from, destination);
    if (!source) {
        return std::unexpected(source.error());
    }
    const os::UniqueFd directory(::open(source->c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
    if (!directory) {
        return fail(ErrorCode::MIGRATE_001, "Could not open the QML configuration directory", errno);
    }
    const auto bytes = os::readFileBoundedAt(directory.get(), "config.json", maxBytes);
    if (!bytes) {
        return fail(ErrorCode::MIGRATE_001, "Could not read bounded QML config.json", bytes.error().systemError);
    }
    const auto legacy = core::detail::BoundedJson::parse(*bytes, 32, 16384);
    if (!legacy || !legacy->is_object()) {
        return fail(ErrorCode::MIGRATE_001, "Expected bounded QML JSON with unique keys");
    }
    if (const auto version = legacy->find("version");
        version != legacy->end() && (!version->is_number_integer() || *version != 2)) {
        return fail(ErrorCode::MIGRATE_001, "Unsupported QML configuration version");
    }

    const ConfigStore store(paths);
    const auto base = store.document();
    if (!base) {
        return std::unexpected(base.error());
    }
    if (!validate(base->bytes).valid()) {
        return fail(ErrorCode::MIGRATE_003, "Destination configuration requires validation or recovery");
    }
    auto candidate = core::detail::BoundedJson::parse(base->bytes, 64);
    if (!candidate) {
        return fail(ErrorCode::MIGRATE_003, "Could not parse the destination configuration");
    }
    const auto original = *candidate;
    MigrationReport report;
    if (auto imported = import(*legacy, *candidate, report); !imported) {
        return std::unexpected(imported.error());
    }
    const auto edit = candidate->dump() + '\n';
    if (!validate(edit).valid()) {
        return fail(ErrorCode::MIGRATE_003, "Mapped values conflict with native configuration rules");
    }
    if (mode == MigrationMode::Apply && original != *candidate) {
        const auto checkedSource = sourcePath(from, destination);
        if (!checkedSource) {
            return std::unexpected(checkedSource.error());
        }
        const auto latest = os::readFileBounded(*checkedSource / "config.json", maxBytes);
        if (*checkedSource != *source || !latest || *latest != *bytes) {
            return fail(ErrorCode::MIGRATE_003, "Migration source changed during preview");
        }
        const auto committed = store.commit(edit, base->revision, BackupStyle::Timestamped);
        if (!committed) {
            return std::unexpected(committed.error());
        }
        report.applied = true;
    }
    return report;
} catch (const Json::exception&) {
    return fail(ErrorCode::MIGRATE_001, "Could not decode the migration document");
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::MIGRATE_003, "Could not allocate the migration transaction");
}

} // namespace jgt::config
