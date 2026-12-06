#include <jgt/config/settings.hpp>

#include <array>
#include <cmath>

#include <jgt/core/detail/bounded_json.hpp>

#include "config_edit.hpp"

namespace jgt::config {
namespace {

using Json = nlohmann::json;
using Snapshot = ConfigSnapshot;
using Layout = Snapshot::Layout;
using Reader = SettingValue (*)(const Snapshot&, const Layout&, std::string_view);

constexpr std::array<std::string_view, 4> edges{"top", "bottom", "left", "right"};
constexpr std::array<std::string_view, 5> profiles{"auto", "lite", "balanced", "ultra", "custom"};
constexpr std::array<std::string_view, 3> energy{"eco", "balanced", "performance"};
constexpr std::array<std::string_view, 3> software{"notify", "refuse", "allow"};
constexpr std::array<std::string_view, 3> vendors{"auto", "system", "mesa"};
constexpr std::array<std::string_view, 5> levels{"trace", "debug", "info", "warn", "error"};

SettingValue settingValue(Edge value) { return std::string(edges[static_cast<std::size_t>(value)]); }
SettingValue settingValue(Profile value) { return std::string(profiles[static_cast<std::size_t>(value)]); }
SettingValue settingValue(Energy value) { return std::string(energy[static_cast<std::size_t>(value)]); }
SettingValue settingValue(SoftwareRendering value) { return std::string(software[static_cast<std::size_t>(value)]); }
SettingValue settingValue(EglVendor value) { return std::string(vendors[static_cast<std::size_t>(value)]); }

SettingValue settingValue(const std::vector<BarWidget>& widgets) {
    std::vector<std::string> ids;
    for (const auto widget : widgets) {
        ids.emplace_back(barWidgetIds[static_cast<std::size_t>(widget)]);
    }
    return ids;
}

SettingValue settingValue(const std::optional<std::string>& text) {
    if (text) {
        return *text;
    }
    return std::monostate{};
}

SettingValue settingValue(const std::map<std::string, Verbosity>& verbosity) {
    std::map<std::string, std::string> result;
    for (const auto& [module, level] : verbosity) {
        result.emplace(module, levels[static_cast<std::size_t>(level)]);
    }
    return result;
}

template<class T> SettingValue settingValue(const T& value) { return value; }

struct Definition {
    SettingSpec spec;
    Reader read;
};

const auto& definitions() {
    // Use member expressions so defaults come from ConfigSnapshot.
#define SETTING(id, type, output, expression, ...) \
    Definition{SettingSpec{id, SettingType::type, {}, "settings." id ".description", output __VA_OPT__(,) __VA_ARGS__}, \
        [](const Snapshot& s, const Layout& l, std::string_view) -> SettingValue { \
            (void)s; (void)l; return settingValue(expression); \
        }}
    static const std::array entries{
        SETTING("general.theme", Text, false, s.theme, {}, {}, {}, 128),
        SETTING("profiles.graphics.mode", Choice, false, s.profile, {}, {}, profiles),
        SETTING("profiles.energy.mode", Choice, false, s.energy, {}, {}, energy),
        SETTING("graphics.softwareRendering", Choice, false, s.graphics.softwareRendering, {}, {}, software),
        SETTING("graphics.eglVendor", Choice, false, s.graphics.eglVendor, {}, {}, vendors),
        SETTING("render.partialRedraw", Boolean, false, s.render.partialRedraw),
        SETTING("diagnostics.moduleLevels", TextMap, false, s.diagnostics.verbosity, {}, {}, levels, 128, 32),
        SETTING("accessibility.reduceMotion", Boolean, false, s.accessibility.reducedMotion),
        SETTING("accessibility.textScale", Number, false, static_cast<double>(s.accessibility.textScale), 0.75, 2.0),
        SETTING("accessibility.highContrast", Boolean, false, s.accessibility.highContrast),
        SETTING("bar.enabled", Boolean, true, l.bar.enabled),
        SETTING("bar.position", Choice, true, l.bar.position, {}, {}, edges),
        SETTING("bar.height", Number, true, l.bar.height, 32, 96),
        SETTING("bar.widthPercent", Number, true, l.bar.widthPercent, 30, 100),
        SETTING("bar.marginX", Number, true, l.bar.marginX, 0, 400),
        SETTING("bar.edgeMargin", Number, true, l.bar.edgeMargin, 0, 200),
        SETTING("bar.maxWidth", Number, true, l.bar.maxWidth, 400, 7680),
        SETTING("bar.radius", Number, true, l.bar.radius, 0, 24),
        SETTING("bar.reserveSpace", Boolean, true, l.bar.reserveSpace),
        SETTING("bar.showDate", Boolean, true, l.bar.showDate),
        SETTING("bar.showSeconds", Boolean, true, l.bar.showSeconds),
        SETTING("bar.widgetOrder", TextList, true, l.bar.widgetOrder, {}, {}, barWidgetIds, 0, 12),
        SETTING("dock.enabled", Boolean, true, l.dock.enabled),
        SETTING("dock.position", Choice, true, l.dock.position, {}, {}, edges),
        SETTING("dock.autoHide", Boolean, true, l.dock.autoHide),
        SETTING("dock.iconSize", Number, true, l.dock.iconSize, 24, 96),
        SETTING("dock.hideDelayMs", Integer, true, l.dock.hideDelayMs, 0, 5000),
        SETTING("dock.triggerSize", Number, true, l.dock.triggerSize, 1, 20),
        SETTING("dock.showRunning", Boolean, true, l.dock.showRunning),
        SETTING("dock.groupWindows", Boolean, true, l.dock.groupWindows),
        SETTING("dock.pinnedApps", TextList, true, l.dock.pinnedApps, {}, {}, {}, 255, 128),
        SETTING("wallpaper.path", NullableText, true, l.wallpaper.path, {}, {}, {}, 4096),
        SETTING("wallpaper.color", Text, true, l.wallpaper.color, {}, {}, {}, 7),
    };
#undef SETTING
    return entries;
}

bool validMonitor(std::string_view monitor) {
    return monitor.size() <= 512 && monitor.find('\0') == monitor.npos;
}

bool accepts(const SettingSpec& spec, const SettingValue& value) {
    if (value.index() != spec.defaultValue.index() &&
        !(spec.type == SettingType::NullableText && std::holds_alternative<std::string>(value)) &&
        !(spec.type == SettingType::Number && std::holds_alternative<int>(value))) {
        return false;
    }
    if (const auto* real = std::get_if<double>(&value)) {
        return std::isfinite(*real) && *real >= *spec.minimum && *real <= *spec.maximum;
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return spec.maxLength == 0 ? text->size() <= 128 : text->size() <= spec.maxLength;
    }
    if (const auto* list = std::get_if<std::vector<std::string>>(&value)) {
        return list->size() <= spec.maxItems && std::ranges::all_of(*list, [&](const auto& text) {
            return text.size() <= (spec.maxLength == 0 ? 128 : spec.maxLength);
        });
    }
    if (const auto* map = std::get_if<std::map<std::string, std::string>>(&value)) {
        return map->size() <= spec.maxItems && std::ranges::all_of(*map, [&](const auto& entry) {
            return entry.first.size() <= spec.maxLength && entry.second.size() <= 128;
        });
    }
    return true;
}

} // namespace

std::span<const SettingSpec> settingsSchema() {
    static const auto specs = [] {
        const Snapshot defaults;
        const auto layout = defaults.effective({});
        std::vector<SettingSpec> values;
        for (const auto& field : definitions()) {
            auto spec = field.spec;
            spec.defaultValue = field.read(defaults, layout, spec.id);
            values.push_back(std::move(spec));
        }
        // Own the IDs because each shortcut contributes two distinct public keys.
        static const auto shortcutIds = [] {
            std::array<std::pair<std::string, std::string>, shortcutSchema.size()> ids;
            for (std::size_t i = 0; i < ids.size(); ++i) {
                ids[i].first = "shortcuts." + std::string(shortcutSchema[i].key);
                ids[i].second = "settings." + ids[i].first + ".description";
            }
            return ids;
        }();
        for (std::size_t i = 0; i < shortcutSchema.size(); ++i) {
            const auto& spec = shortcutSchema[i];
            values.push_back({shortcutIds[i].first, SettingType::Chord, std::string(spec.defaultChord),
                              shortcutIds[i].second, false, {}, {}, {}, 128});
        }
        return values;
    }();
    return specs;
}

SettingsModel::SettingsModel(ConfigStore store, ConfigDocument document, ConfigSnapshot snapshot)
    : store_(std::move(store)), document_(std::move(document)),
      current_(std::make_shared<const ConfigSnapshot>(std::move(snapshot))) {}

Result<SettingsModel> SettingsModel::open(ConfigStore store) try {
    auto document = store.document();
    if (!document) {
        return std::unexpected(document.error());
    }
    auto loaded = validate(document->bytes);
    if (!loaded.valid()) {
        return fail(ErrorCode::SETTINGS_001, "Active settings require validation or recovery");
    }
    return SettingsModel(std::move(store), std::move(*document), std::move(loaded.snapshot));
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::SETTINGS_001, "Could not allocate the settings model");
}

Result<SettingValue> SettingsModel::get(std::string_view id, std::string_view monitor) const try {
    const auto specs = settingsSchema();
    const auto found = std::ranges::find(specs, id, &SettingSpec::id);
    if (found == specs.end() || (!monitor.empty() && (!found->perMonitor || !validMonitor(monitor)))) {
        return fail(ErrorCode::SETTINGS_001, "Setting ID or monitor scope is invalid");
    }
    const auto index = static_cast<std::size_t>(found - specs.begin());
    if (found->type == SettingType::Chord) {
        return current_->shortcuts.chord(shortcutSchema[index - definitions().size()].action);
    }
    return definitions()[index].read(*current_, current_->effective(monitor), id);
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::SETTINGS_001, "Could not allocate the setting value");
}

Result<void> SettingsModel::set(std::string_view id, SettingValue value, std::string_view monitor) try {
    const auto specs = settingsSchema();
    const auto found = std::ranges::find(specs, id, &SettingSpec::id);
    if (found == specs.end() || (!monitor.empty() && (!found->perMonitor || !validMonitor(monitor))) ||
        !accepts(*found, value)) {
        return fail(ErrorCode::SETTINGS_001, "Setting ID, value type, bounds, or monitor scope is invalid");
    }
    Json json = std::visit([](const auto& typed) -> Json {
        if constexpr (std::is_same_v<std::decay_t<decltype(typed)>, std::monostate>) {
            return nullptr;
        } else {
            return typed;
        }
    }, value);
    if (found->type == SettingType::Chord) {
        auto chord = normalizeShortcut(std::get<std::string>(value));
        if (!chord) {
            return std::unexpected(chord.error());
        }
        json = std::move(*chord);
    } else {
        Json single{{"schemaVersion", 1}};
        detail::writeSetting(single, id, json, monitor);
        if (!validate(single.dump()).valid()) {
            return fail(ErrorCode::SETTINGS_001, "Setting value failed validation");
        }
    }

    auto edit = core::detail::BoundedJson::parse(pending_ ? *pending_ : document_.bytes, 64);
    if (!edit) {
        return fail(ErrorCode::SETTINGS_001, "Could not read the staged settings document");
    }
    detail::writeSetting(*edit, id, std::move(json), monitor);
    auto bytes = edit->dump() + '\n';
    if (bytes.size() > maxBytes) {
        return fail(ErrorCode::SETTINGS_001, "Staged settings exceed the configuration size limit");
    }
    pending_ = std::move(bytes);
    return {};
} catch (const Json::exception&) {
    return fail(ErrorCode::SETTINGS_001, "Could not encode the setting");
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::SETTINGS_001, "Could not allocate the staged settings");
}

Result<void> SettingsModel::apply(std::optional<core::MonoTime> lockDeadline) try {
    if (!pending_) {
        return {};
    }
    auto loaded = validate(*pending_);
    if (!loaded.valid()) {
        const auto error = std::ranges::find_if(loaded.issues, [](const auto& issue) { return !issue.warning; });
        const auto code = error->code == ErrorCode::CONFIG_001 ? ErrorCode::SETTINGS_001 : error->code;
        return fail(code, "Staged settings failed validation");
    }
    // Allocate before committing. Publication after commit is a pointer swap.
    auto snapshot = std::make_shared<const ConfigSnapshot>(std::move(loaded.snapshot));
    const auto revision = store_.commit(*pending_, document_.revision, BackupStyle::Rotating, lockDeadline);
    if (!revision) {
        return std::unexpected(revision.error());
    }
    document_ = {std::move(*pending_), *revision};
    current_ = std::move(snapshot);
    revert();
    return {};
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::SETTINGS_001, "Could not allocate the settings transaction");
}

void SettingsModel::revert() noexcept { pending_.reset(); }

} // namespace jgt::config
