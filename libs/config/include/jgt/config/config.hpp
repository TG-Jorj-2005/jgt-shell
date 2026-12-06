#pragma once

#include <array>
#include <map>
#include <variant>
#include <vector>

#include <jgt/config/shortcuts.hpp>
#include <jgt/os/atomic_file.hpp>
#include <jgt/os/xdg.hpp>

namespace jgt::config {

enum class Profile { Auto, Lite, Balanced, Ultra, Custom };
enum class Energy { Eco, Balanced, Performance };
enum class Edge { Top, Bottom, Left, Right };
enum class SoftwareRendering { Notify, Refuse, Allow };
enum class EglVendor { Auto, System, Mesa };
enum class Verbosity { Trace, Debug, Info, Warn, Error };

enum class BarWidget {
    Branding, Workspaces, FocusedApp, Media, Tray, Network, Bluetooth,
    Audio, Battery, Clock, Notifications, Power, Privacy,
};
inline constexpr std::array<std::string_view, 13> barWidgetIds{
    "branding", "workspaces", "focusedApp", "media", "tray", "network", "bluetooth",
    "audio", "battery", "clock", "notifications", "power", "privacy",
};

namespace detail {

// Keep the values and the exact members present in the document together.
template<class Settings, class... Types>
struct SettingsOverride {
    Settings values;
    std::vector<std::variant<Types Settings::*...>> members;

    void apply(Settings& base) const {
        for (const auto& member : members) {
            std::visit([&](auto field) { base.*field = values.*field; }, member);
        }
    }
};

} // namespace detail

struct ConfigSnapshot {
    Profile profile = Profile::Auto;
    Energy energy = Energy::Balanced;
    std::string theme = "jgt-dark";
    struct Bar {
        bool enabled = true;
        Edge position = Edge::Bottom;
        double height = 40;
        double widthPercent = 92;
        double marginX = 24;
        double edgeMargin = 12;
        double maxWidth = 1760;
        double radius = 9;
        bool reserveSpace = true;
        bool showDate = true;
        bool showSeconds = false;
        std::vector<BarWidget> widgetOrder{
            BarWidget::Branding, BarWidget::Workspaces, BarWidget::FocusedApp, BarWidget::Media,
            BarWidget::Tray, BarWidget::Network, BarWidget::Bluetooth, BarWidget::Audio,
            BarWidget::Battery, BarWidget::Clock, BarWidget::Notifications, BarWidget::Power,
        };
        bool operator==(const Bar&) const = default;
    } bar;
    struct Dock {
        bool enabled = true;
        Edge position = Edge::Bottom;
        bool autoHide = true;
        double iconSize = 40;
        int hideDelayMs = 350;
        double triggerSize = 2;
        bool showRunning = true;
        bool groupWindows = true;
        std::vector<std::string> pinnedApps;
        bool operator==(const Dock&) const = default;
    } dock;
    struct Wallpaper {
        std::optional<std::string> path;
        std::string color = "#080808";
        std::optional<std::string> directory;
        int intervalMinutes = 0;
        bool operator==(const Wallpaper&) const = default;
    } wallpaper;
    struct Layout {
        Bar bar;
        Dock dock;
        Wallpaper wallpaper;
        bool operator==(const Layout&) const = default;
    };
    struct MonitorOverride {
        detail::SettingsOverride<Bar, bool, Edge, double, std::vector<BarWidget>> bar;
        detail::SettingsOverride<Dock, bool, Edge, double, int, std::vector<std::string>> dock;
        detail::SettingsOverride<Wallpaper, std::optional<std::string>, std::string, int> wallpaper;
    };
    std::map<std::string, MonitorOverride, std::less<>> monitors;
    Layout effective(std::string_view monitorKey) const;
    struct Notifications {
        enum class Mode { Bridge, Server, Disabled };
        Mode mode = Mode::Bridge;
        bool popups = true;
        bool doNotDisturb = false;
        std::optional<std::string> output;
    } notifications;
    struct Graphics {
        SoftwareRendering softwareRendering = SoftwareRendering::Notify;
        EglVendor eglVendor = EglVendor::Auto;
    } graphics;
    struct Render {
        bool partialRedraw = false;
    } render;
    struct Diagnostics {
        std::map<std::string, Verbosity> verbosity;
    } diagnostics;
    struct Accessibility {
        bool reducedMotion = false;
        float textScale = 1.0F; // 0.75 to 2.0
        bool highContrast = false;
    } accessibility;
    struct Launcher {
        std::vector<std::string> terminal;
    } launcher;
    struct Clipboard {
        bool enabled = false;
        bool persist = false;
        bool images = false;
    } clipboard;
    Shortcuts shortcuts;
};

struct Issue {
    std::string pointer;
    ErrorCode code;
    bool warning = false;
};

using Revision = std::optional<os::ContentHash>;
inline constexpr std::size_t maxBytes = 1024 * 1024;
// Invalid-config archives: the largest copy, and how many of the newest archives are kept.
inline constexpr std::size_t archiveCopyBytes = 4 * maxBytes;
inline constexpr std::size_t archiveKeep = 8;

enum class Source { Active, LastKnownGood, Defaults };
enum class BackupStyle { Rotating, Timestamped };

struct ConfigDocument {
    std::string bytes;
    Revision revision;
};

struct LoadedConfig {
    ConfigSnapshot snapshot;
    Revision revision; // Revision of the active file, including readable invalid files.
    Source source = Source::Defaults;
    std::vector<Issue> issues;
    bool valid() const;
};

LoadedConfig validate(std::string_view document);
Result<LoadedConfig> validateFile(const std::filesystem::path& path);

class ConfigStore {
public:
    explicit ConfigStore(os::XdgPaths paths) : paths_(std::move(paths)) {}
    // Inspect is read-only. Load also preserves invalid originals.
    Result<LoadedConfig> inspect() const;
    Result<LoadedConfig> load() const;
    LoadedConfig loadLastKnownGood() const;
    // Read the active document and its revision from the same bytes. Missing means defaults.
    Result<ConfigDocument> document() const;
    // A deadline bounds acquisition of both the store and rotating backup locks.
    Result<Revision> commit(std::string_view edit, Revision baseRevision,
                            BackupStyle backup = BackupStyle::Rotating,
                            std::optional<core::MonoTime> lockDeadline = {}) const;
    Result<void> markLastKnownGood(Revision appliedRevision) const;
    Result<void> restoreLastKnownGood() const;

private:
    Result<LoadedConfig> read(bool preserve) const;
    Result<Revision> commitLocked(int directory, std::string_view edit, Revision base, bool restore,
                                  BackupStyle backup = BackupStyle::Rotating,
                                  std::optional<core::MonoTime> lockDeadline = {}) const;
    std::filesystem::path activePath() const;
    os::XdgPaths paths_;
};

} // namespace jgt::config
