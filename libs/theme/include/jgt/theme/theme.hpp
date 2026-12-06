#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>
#include <jgt/core/observable.hpp>
#include <jgt/core/result.hpp>
#include <jgt/core/time.hpp>

namespace jgt::theme {

struct Issue {
    std::string pointer;
    ErrorCode code;
    double ratio = 0;
    double threshold = 0;
    bool whiteBackdrop = false;
};

struct Theme {
    std::string id;
    nlohmann::json tokens;
    std::vector<Issue> issues;
    nlohmann::json styles;
    nlohmann::json document;
    bool valid() const;
};

struct ThemeSnapshot {
    std::uint64_t revision;
    Theme theme;
};

enum class TokenGroup { Colours, Typography, Spacing, Radii, Motion, Opacity, Effects, Count };

struct Diff {
    bool paint = false;
    bool layout = false;
    bool motion = false;
    bool colours = false;
    bool typography = false;
    bool spacing = false;
    bool radii = false;
    bool opacity = false;
    bool effects = false;
    std::shared_ptr<const ThemeSnapshot> snapshot;
    std::optional<Error> persistenceWarning;

    bool changed(TokenGroup group) const noexcept;
};

enum class StartupPolicy { ActiveThenBackup, ReadOnlyBackup };

enum class StartupSource { Active, LastKnownGood, BuiltinDefault };

struct StartupDiagnostic {
    StartupSource source = StartupSource::BuiltinDefault;
    std::optional<Error> activeError;
    std::optional<Error> lastKnownGoodError;
};

struct ThemeAttributionSummary {
    std::string repo;
    std::string revision;
    std::string licence;
    std::size_t adjustmentCount = 0;
    std::string author;
};

struct ThemeInfo {
    std::string id;
    std::string name;
    std::string family;
    std::string variant;
    std::string appearance;
    bool builtin = false;
    ThemeAttributionSummary attribution;
};

struct InstallLimits {
    core::MonoTime lockDeadline;
    std::size_t maxThemes = 256;
    std::function<bool()> cancelled;
};

class ThemeEngine {
public:
    // Both directories are injected. A nonempty state directory must already exist for writes.
    // Dispatch, preview and publication belong to the owning thread.
    explicit ThemeEngine(std::filesystem::path userDirectory = {},
                         std::filesystem::path stateDirectory = {},
                         StartupPolicy policy = StartupPolicy::ActiveThenBackup);
    Theme resolve(std::string_view name) const;
    // Built-ins and valid user themes in ID order, capped at 256 entries.
    std::vector<ThemeInfo> catalogue() const;
    Result<Diff> switchTheme(std::string_view name);
    Result<Theme> importTheme(const std::filesystem::path& path) const;
    Result<void> installTheme(const Theme& theme, int directory, const InstallLimits& limits) const;
    Result<std::string> exportTheme(const Theme& theme) const;
    Result<Diff> preview(std::string_view name);
    Result<Diff> preview(const Theme& theme);
    Result<Diff> commitPreview();
    Result<Diff> cancelPreview();
    // Restore and consume the snapshot saved by the last effective switch.
    Result<Diff> rollback();
    const Theme& active() const noexcept { return snapshot_->theme; }
    std::shared_ptr<const ThemeSnapshot> snapshot() const noexcept { return snapshot_; }
    const StartupDiagnostic& startupDiagnostic() const noexcept { return startup_; }
    // Read snapshot() for the initial value. Callbacks receive subsequent changes for this group.
    // The callback revision is local to the group. Its value carries the engine revision.
    Result<core::Subscription> subscribe(TokenGroup group,
        core::Observable<ThemeSnapshot>::Callback callback) const;

private:
    Result<Diff> apply(const Theme& next);
    Result<Diff> showPreview(const Theme& next);
    Diff prepare(const Theme& next) const;
    void publish(const Diff& diff);
    Result<void> persist(const Theme& next, Diff& diff);

    std::filesystem::path directory_;
    std::filesystem::path stateDirectory_;
    StartupDiagnostic startup_;
    Result<std::string> stateBase_ = fail(ErrorCode::THEME_001, "Theme state unavailable");
    std::shared_ptr<const ThemeSnapshot> snapshot_;
    std::shared_ptr<const ThemeSnapshot> committed_;
    std::shared_ptr<const ThemeSnapshot> previous_;
    std::array<core::Publisher<ThemeSnapshot>, static_cast<std::size_t>(TokenGroup::Count)> groups_;
    bool publishing_ = false;
    bool previewing_ = false;
    bool stateIsValid_ = false;
};

} // namespace jgt::theme
