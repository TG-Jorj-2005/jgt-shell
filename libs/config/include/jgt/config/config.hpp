#pragma once

#include <map>
#include <vector>

#include <jgt/os/atomic_file.hpp>
#include <jgt/os/xdg.hpp>

namespace jgt::config {

enum class Profile { Auto, Lite, Balanced, Ultra, Custom };
enum class Energy { Eco, Balanced, Performance };
enum class Edge { Top, Bottom, Left, Right };
enum class SoftwareRendering { Notify, Refuse, Allow };
enum class EglVendor { Auto, System, Mesa };
enum class Verbosity { Trace, Debug, Info, Warn, Error };

struct ConfigSnapshot {
    Profile profile = Profile::Auto;
    Energy energy = Energy::Balanced;
    std::string theme = "jgt-dark";
    struct Bar {
        Edge position = Edge::Bottom;
        double height = 40;
        bool showSeconds = false;
    } bar;
    struct Dock {
        bool enabled = true;
        std::vector<std::string> pinnedApps;
    } dock;
    struct Wallpaper {
        std::optional<std::string> path;
        std::string color = "#080808";
    } wallpaper;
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
    } accessibility;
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
    Result<Revision> commit(std::string_view edit, Revision baseRevision) const;
    Result<void> markLastKnownGood(Revision appliedRevision) const;
    Result<void> restoreLastKnownGood() const;

private:
    Result<LoadedConfig> read(bool preserve) const;
    Result<Revision> commitLocked(std::string_view edit, Revision base, bool restore) const;
    std::filesystem::path activePath() const;
    std::filesystem::path backupsPath() const;
    os::XdgPaths paths_;
};

} // namespace jgt::config
