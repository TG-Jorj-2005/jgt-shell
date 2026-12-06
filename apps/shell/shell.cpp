#include "shell.hpp"
#include "inspector.hpp"
#include "supervision.hpp"
#include "app_launcher.hpp"
#include "desktop_services.hpp"
#include "egl_vendor.hpp"
#include "wallpaper.hpp"
#include "desktop_panels_state.hpp"

#include <jgt/clipboard/history.hpp>
#include <jgt/desktop/launcher_view.hpp>
#include <jgt/desktop/list_panel.hpp>
#include <jgt/desktop/volume_osd.hpp>
#include <jgt/launcher/emoji.hpp>
#include <jgt/launcher/windows.hpp>

#include <algorithm>
#include <cerrno>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <type_traits>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <linux/input-event-codes.h>

#include <jgt/build_info.hpp>
#include <jgt/config/config.hpp>
#include <jgt/core/token_bucket.hpp>
#include <jgt/desktop/monitor_key.hpp>
#include <jgt/desktop/views.hpp>
#include <jgt/diagnostics/health.hpp>
#include <jgt/diagnostics/logger.hpp>
#include <jgt/gles/renderer.hpp>
#include <jgt/ipc/ipc.hpp>
#include <jgt/os/memory_pressure.hpp>
#include <jgt/recovery/isolation.hpp>
#include <jgt/niri/niri.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::shell {
namespace {

using namespace std::chrono;
using diagnostics::ModuleId;
using diagnostics::HealthState;
using diagnostics::RecoveryResult;
using namespace engine;
using platform::CompositorLink;
using WallClock = system_clock;

constexpr std::size_t mib = 1024 * 1024;
constexpr std::size_t maxOutputNameBytes = 255;
constexpr auto barKeyboardIdle = seconds(10);
constexpr auto barKeyboardCooldown = seconds(30);
constexpr int barFocusBurst = 8;
constexpr auto barFocusRefill = seconds(2);

// Resident set size from /proc/self/statm, or null when procfs is unavailable.
ipc::Json residentBytes() {
    const int fd = ::open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    std::array<char, 128> text{};
    ssize_t size = -1;
    do size = ::read(fd, text.data(), text.size() - 1); while (size < 0 && errno == EINTR);
    ::close(fd);
    if (size <= 0) return nullptr;
    const std::string_view fields(text.data(), static_cast<std::size_t>(size));
    const auto space = fields.find(' ');
    if (space == fields.npos) return nullptr;
    std::uint64_t pages = 0;
    const auto* begin = fields.data() + space + 1;
    const auto [end, error] = std::from_chars(begin, fields.data() + fields.size(), pages);
    const long page = ::sysconf(_SC_PAGESIZE);
    if (error != std::errc{} || end == begin || page <= 0 ||
        pages > std::numeric_limits<std::uint64_t>::max() / static_cast<std::uint64_t>(page)) return nullptr;
    return pages * static_cast<std::uint64_t>(page);
}

std::string_view edgeName(config::Edge edge) {
    switch (edge) {
    case config::Edge::Top: return "top";
    case config::Edge::Bottom: return "bottom";
    case config::Edge::Left: return "left";
    case config::Edge::Right: return "right";
    }
    return "bottom";
}

config::Edge barEdge(config::Edge edge) {
    // Schema v1 uses bottom as the fallback until side bars are supported.
    return edge == config::Edge::Top ? edge : config::Edge::Bottom;
}

std::string_view monitorKeyKindName(desktop::MonitorKeyKind kind) {
    switch (kind) {
    case desktop::MonitorKeyKind::Connector: return "connector";
    case desktop::MonitorKeyKind::Edid: return "edid";
    case desktop::MonitorKeyKind::EdidConnector: return "edid+connector";
    }
    return "connector";
}

std::string_view refusalName(extensions::WidgetRefusalReason reason) {
    using enum extensions::WidgetRefusalReason;
    switch (reason) {
    case UnknownWidget: return "unknown-widget";
    case ServiceUnavailable: return "service-unavailable";
    case CapabilityUnavailable: return "capability-unavailable";
    case FactoryFailed: return "factory-failed";
    }
    return "factory-failed";
}

std::string_view privacyName(desktop::PrivacyState state) {
    using enum desktop::PrivacyState;
    switch (state) {
    case Active: return "active";
    case None: return "none";
    case Unknown: return "unknown";
    }
    return "unknown";
}

std::string_view linkName(CompositorLink link) {
    switch (link) {
    case CompositorLink::Connecting: return "connecting";
    case CompositorLink::Ready: return "ready";
    case CompositorLink::Degraded: return "degraded";
    case CompositorLink::Recovering: return "recovering";
    case CompositorLink::Unavailable: return "unavailable";
    case CompositorLink::Disabled: return "disabled";
    }
    return "unavailable";
}

std::string_view healthName(HealthState state) {
    switch (state) {
    case HealthState::Starting: return "Starting";
    case HealthState::Ready: return "Ready";
    case HealthState::Degraded: return "Degraded";
    case HealthState::Unavailable: return "Unavailable";
    case HealthState::Recovering: return "Recovering";
    case HealthState::Disabled: return "Disabled";
    case HealthState::Failed: return "Failed";
    }
    return "Unavailable";
}

class FrameSamples {
public:
    void add(double microseconds) {
        max_ = std::max(max_.value_or(microseconds), microseconds);
        if (values_.size() < capacity) {
            values_.push_back(microseconds);
        } else {
            values_[next_] = microseconds;
            next_ = (next_ + 1) % capacity;
        }
    }

    std::size_t retainedBytes() const noexcept { return values_.capacity() * sizeof(double); }

    ipc::Json json(bool includeMax = false) const {
        auto sorted = values_;
        std::ranges::sort(sorted);
        const auto percentile = [&](std::size_t percent) -> ipc::Json {
            if (sorted.empty()) {
                return nullptr;
            }
            return sorted[(percent * sorted.size() + 99) / 100 - 1];
        };
        ipc::Json result{{"p50", percentile(50)}, {"p95", percentile(95)}, {"p99", percentile(99)},
                         {"samples", sorted.size()}};
        if (includeMax) {
            result["max"] = max_ ? ipc::Json(*max_) : ipc::Json(nullptr);
        }
        return result;
    }

private:
    static constexpr std::size_t capacity = 8192;
    std::vector<double> values_;
    std::size_t next_ = 0;
    std::optional<double> max_;
};

std::optional<nanoseconds> threadCpuTime() {
    timespec stamp{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &stamp) != 0) {
        return {};
    }
    return seconds(stamp.tv_sec) + nanoseconds(stamp.tv_nsec);
}

struct View {
    std::unique_ptr<wayland::Surface> surface;
    std::unique_ptr<SceneRoot> scene;
    std::optional<TargetId> target;
    std::uint64_t generation = 0;
    bool submitted = false;
    bool keyboardEntered = false;
    std::uint64_t presented = 0;
    std::optional<wayland::PresentationSample> lastPresentation;
    core::Subscription changes;

    bool mapped() const { return submitted && surface && !surface->current().closed; }
};

struct WallpaperGeometry {
    explicit WallpaperGeometry(const wayland::SurfaceState& state)
        : logical(state.logical), pixels(state.pixels), scale120(state.scale120), fractional(state.fractional) {}

    wayland::Size logical;
    wayland::Size pixels;
    std::uint32_t scale120;
    bool fractional;

    bool operator==(const WallpaperGeometry&) const = default;
};

struct Background {
    std::unique_ptr<wayland::LayerSurface> surface;
    std::unique_ptr<wayland::ShmBuffer> buffer;
    std::optional<ReservedImage> image;
    std::uint64_t settledGeneration = 0;
    std::optional<WallpaperGeometry> committedGeometry;
    std::optional<WallpaperGeometry> requestedGeometry;
    bool budgetBlocked = false;
    bool rejected = false;
    bool fallbackPending = false;
    core::HealthReport health{.state = core::LifecycleState::Ready, .reason = {}};
    os::RequestHandle decode;
    core::Subscription changes;
};

// Diagnostic state of an output's wallpaper for the status JSON. "previous" means the last
// committed backdrop was kept because a buffer for the current geometry exceeded the image ledger.
std::string_view wallpaperState(const Background& background) {
    const auto& state = background.surface->current();
    if (state.closed) {
        return "closed";
    }
    if (!state.configured || background.settledGeneration != state.generation) {
        return "pending";
    }
    if (background.budgetBlocked) {
        return "budget-blocked";
    }
    if (!background.buffer) {
        return "none";
    }
    return background.committedGeometry == WallpaperGeometry(state) ? "current" : "previous";
}

struct Output {
    wayland::Output identity;
    platform::OutputInfo monitor;
    desktop::MonitorKeyKind monitorKeyKind = desktop::MonitorKeyKind::Connector;
    config::ConfigSnapshot::Layout layout;
    desktop::DockModel dockModel;
    std::uint32_t primaryScale120 = 0;
    Background background;
    View bar;
    View dock;
    View popup;
    View controlCenter;
    View volumeOsd;
    bool closePopup = false;

    // T6c per-output surfaces and state.
    DockTrigger dockTrigger;
    View toast, notificationCenter, gallery, launcher, studio, settings;
    std::vector<services::NotificationTarget> toastTargets;
    bool closeNotificationCenter = false;
    WallpaperGalleryState wallpaperGallery;

    auto renderViews() {
        return std::array{&bar, &dock, &popup, &controlCenter, &volumeOsd, &toast, &notificationCenter, &gallery, &launcher,
                          &studio, &settings};
    }

    desktop::Bar* barNode() const {
        return bar.scene ? &static_cast<desktop::Bar&>(bar.scene->node()) : nullptr;
    }

    const View& primaryView() const { return bar.surface ? bar : dock; }

    std::array<const wayland::Surface*, 3> startupSurfaces() const {
        return {bar.surface.get(), dock.surface.get(), background.surface.get()};
    }

    Result<void> setBarKeyboardMode(wayland::KeyboardMode mode) {
        auto& surface = static_cast<wayland::LayerSurface&>(*bar.surface);
        if (auto changed = surface.setKeyboardMode(mode); !changed) {
            return changed;
        }
        // Release or acquire focus even if a redraw is waiting for a frame callback.
        return surface.commitPendingState();
    }
};

struct Stats {
    struct StartupSample {
        std::uint32_t clockId;
        std::uint64_t ns;
    };

    std::uint64_t framesRendered = 0;
    std::uint64_t drawCalls = 0;
    std::size_t textureBytes = 0;
    std::uint64_t framesSkippedIdle = 0;
    std::uint64_t wallpaperBufferReleased = 0;
    std::uint64_t wallpaperRebuilds = 0;
    std::uint64_t mallocTrimCalls = 0;
    std::uint64_t fullFrames = 0;
    std::uint64_t partialFrames = 0;
    double lastRepairedAreaFraction = 1.0;
    std::optional<core::MonoTime> lastMallocTrim;
    bool mallocTrimReleased = false;
    FrameSamples frameCpu;
    FrameSamples presentedIntervals;
    std::vector<const wayland::Surface*> startupPending; // Initial surfaces only, removed before destruction.
    std::optional<StartupSample> startupLatest;
    std::size_t startupViews = 0;
    bool startupProxy = false;

    ipc::Json startupJson() const {
        ipc::Json sample = nullptr;
        if (startupPending.empty() && startupLatest) {
            sample = {{"clock_id", startupLatest->clockId}, {"ns", startupLatest->ns},
                      {"views", startupViews}, {"proxy", startupProxy}};
        }
        return {{"first_presentation", std::move(sample)}};
    }

    void updateStartup(const wayland::Surface* removed = nullptr) {
        std::erase_if(startupPending, [&](const wayland::Surface* surface) {
            const auto& state = surface->current();
            std::optional<StartupSample> sample;
            if (startupProxy && state.firstFrameMonotonicNs) {
                sample = StartupSample{CLOCK_MONOTONIC, *state.firstFrameMonotonicNs};
            } else if (!startupProxy && state.firstPresentation) {
                const auto& first = *state.firstPresentation;
                constexpr auto nsPerSecond = 1'000'000'000;
                if (first.seconds <= (std::numeric_limits<std::uint64_t>::max() - first.nanoseconds) / nsPerSecond) {
                    sample = StartupSample{first.clockId, first.seconds * nsPerSecond + first.nanoseconds};
                }
            }
            if (!sample || (startupLatest && sample->clockId != startupLatest->clockId)) {
                return state.closed || surface == removed;
            }
            if (!startupLatest || sample->ns > startupLatest->ns) {
                startupLatest = sample;
            }
            ++startupViews;
            return true;
        });
    }

    ipc::Json json() const {
        const auto trim = lastMallocTrim ? ipc::Json{
            {"mono_us", duration_cast<microseconds>(lastMallocTrim->time_since_epoch()).count()},
            {"released", mallocTrimReleased}} : ipc::Json(nullptr);
        return {{"frames_rendered", framesRendered}, {"draw_calls", drawCalls},
                {"texture_bytes", textureBytes}, {"malloc_trim_calls", mallocTrimCalls},
                {"last_malloc_trim", trim}, {"full_frames", fullFrames}, {"partial_frames", partialFrames},
                {"last_repaired_area_fraction", lastRepairedAreaFraction}};
    }

    ipc::Json exitJson(bool hasPresentation) const {
        auto result = json();
        result["startup"] = startupJson();
        result["frame_cpu_us"] = frameCpu.json(true);
        result["frames_skipped_idle"] = framesSkippedIdle;
        result["wallpaper_buffer_released"] = wallpaperBufferReleased;
        result["wallpaper_rebuilds"] = wallpaperRebuilds;
        result["presented_interval_us"] = hasPresentation ? presentedIntervals.json()
                                                         : ipc::Json(nullptr);
        return result;
    }

    void recordPresentation(View& view, const wayland::SurfaceState& state) {
        if (state.presented == view.presented || !state.lastPresentation) {
            return;
        }
        const auto& sample = *state.lastPresentation;
        const auto& previous = view.lastPresentation;
        if (state.presented - view.presented == 1 && previous &&
            sample.clockId == previous->clockId && sample.seconds >= previous->seconds) {
            const auto interval = static_cast<double>(sample.seconds - previous->seconds) * 1e6 +
                (static_cast<double>(sample.nanoseconds) - previous->nanoseconds) / 1e3;
            if (interval > 0) {
                presentedIntervals.add(interval);
            }
        }
        view.presented = state.presented;
        view.lastPresentation = sample;
    }
};

class LauncherClipboard final : public launcher::ClipboardWriter {
public:
    explicit LauncherClipboard(platform::ClipboardPort& port) : port_(port) {}
    Result<void> writeText(std::string_view text, core::MonoTime deadline) noexcept override;

private:
    platform::ClipboardPort& port_;
};

struct LauncherState {
    enum class Index { Unscanned, Scanning, Ready, Failed };
    struct Target {
        extensions::LauncherProvider* provider;
        extensions::LauncherResultId id;
    };

    std::optional<desktop::LauncherMode> mode;
    desktop::LauncherInput input;
    std::vector<desktop::LauncherRow> rows;
    std::vector<Target> targets;
    std::string_view message;
    bool dirty = false;
    bool close = false;
    Index index = Index::Unscanned;
    std::size_t applicationsCount = 0;
    extensions::QueryId query = 0;
    std::stop_source cancellation;
    struct Provider {
        recovery::ProviderIsolation isolation;
        core::HealthReport health{.state = core::LifecycleState::Ready, .reason = {}};
        bool pending = false;
    };
    std::array<Provider, 4> providers;
    std::array<extensions::RequestHandle, 4> requests;
    extensions::RequestHandle activation;
    core::TimerHandle queryTimer, actionTimer;
    os::RequestHandle scan;
    std::uint64_t scanGeneration = 0;
    std::uint64_t windowsRevision = 0;

    std::optional<AppLauncher> process;
    std::optional<LauncherClipboard> clipboardWriter;
    std::optional<launcher::ApplicationsProvider> applications;
    std::optional<launcher::WindowsProvider> windows;
    std::optional<launcher::CalculatorProvider> calculator;
    std::optional<launcher::EmojiProvider> emoji;

    clipboard::ClipboardHistory history;
    std::shared_ptr<clipboard::ClipboardHistory> storage;
    core::Subscription selection, hintRead, payloadRead;
    os::RequestHandle load, save;
    core::TimerHandle saveNext;
    std::uint64_t loadGeneration = 0, saveGeneration = 0;
    bool saving = false;
    bool saveDirty = false;
    bool storageReady = false;
};

struct StudioState {
    struct FileAction {
        std::uint64_t request;
        std::string_view action;
        bool install;
        core::MonoTime deadline;
        std::optional<Result<std::string>> result;
        bool installTimedOut = false;

        bool installDurabilityUncertain() const {
            return install && result && !*result && result->error().outcome == ErrorOutcome::DurabilityUncertain;
        }
    };

    desktop::ListInput input;
    std::vector<theme::ThemeInfo> catalogue;
    std::string committed;
    std::optional<ErrorCode> error;
    os::RequestHandle scan, commit, fileJob;
    std::optional<FileAction> fileAction;
    std::weak_ptr<const std::string> fileInput;
    std::uint64_t scanGeneration = 0;
    std::uint64_t commitGeneration = 0;
    std::uint64_t fileGeneration = 0;
    std::uint64_t commits = 0;
    bool open = false;
    bool close = false;
    bool dirty = false;
    bool loading = false;
    bool previewing = false;
    bool saving = false;
};

struct SettingsState {
    struct Entry {
        const config::SettingSpec* spec;
        config::SettingValue value;
    };

    desktop::ListInput input;
    std::vector<Entry> entries;
    std::optional<config::SettingsModel> model;
    std::optional<config::ConfigSnapshot::Accessibility> savedAccessibility;
    std::set<std::size_t> staged;
    std::map<std::size_t, config::SettingValue> queued;
    std::optional<ErrorCode> error;
    core::MonoTime commitDue{};
    core::TimerHandle timer;
    os::RequestHandle job;
    std::uint64_t generation = 0;
    std::uint64_t commits = 0;
    bool open = false;
    bool close = false;
    bool dirty = false;
    bool loading = false;
    bool committing = false;
};

class Shell {
public:
    Shell(const Options& options, const os::XdgPaths& paths, config::ConfigSnapshot config,
          config::Revision revision, theme::ThemeEngine& themes, diagnostics::Logger& logger, os::EventLoop& loop,
          std::unique_ptr<wayland::Display> display, Supervision& supervision,
          core::HealthReport configHealth, core::HealthReport themeHealth)
        : options_(options), supervision_(supervision), configHealth_(configHealth), themeHealth_(themeHealth), paths_(paths), config_(std::move(config)), configRevision_(revision), themes_(themes),
          liveAccessibility_(config_.accessibility), style_(themes.snapshot(), accessibility(liveAccessibility_)),
          logger_(logger), loop_(loop), display_(std::move(display)),
          desktopServices_(loop_, [this] { schedule(); }, [this](ErrorCode code) { log(ModuleId::Desktop, code); },
              [this](ErrorCode code, unsigned attempt, core::RecoveryOutcome outcome) {
                  log(ModuleId::Audio, code);
                  supervision_.recordRuntime(code, recovery::Strategy::AudioReconnect, attempt, outcome);
              }),
          lite_(options.safeMode || config_.profile == config::Profile::Lite) {}

    ~Shell() { shutdown(); }
    Result<void> run();

private:
    void shutdown();
    void log(ModuleId module, ErrorCode code);
    void stop(Error error);
    void schedule();
    void pump();
    Result<void> syncOutputs();
    Result<void> addOutput(const wayland::Output&);
    Result<void> createBackground(Output&);
    Result<void> createBar(Output&);
    Result<void> createDock(Output&);
    Result<void> syncLayouts();
    void removeOutput(Output&);
    Result<void> observe(wayland::Surface&, core::Subscription&);
    void detach(View&);
    Result<void> updateDesktop();
    void tick();
    void handleInputs(std::span<const wayland::InputEvent>);
    void dispatch(View&, const wayland::InputEvent&, desktop::Bar*);
    void handleBarKey(SceneRoot&, const wayland::InputEvent&);
    Result<ipc::Json> focusBar(const ipc::Json&);
    // T6b surface registration
    Output* activeDesktopOutput();
    Result<bool> toggleControlCenter(Output*);
    void updateDesktopControls();
    void showVolumeOsd(Output&, const desktop::SinkLevel&);
    void closeVolumeOsd();
    void handleControlInput(View&, const wayland::InputEvent&);
    Result<void> armBarKeyboardTimeout();
    void expireBarKeyboard(core::MonoTime now);
    void leaveBarKeyboard();
    void intent(Output&, desktop::Intent);
    void togglePopup(Output&);
    Result<void> render(View&);
    Result<void> ensureRenderer(View&);
    void handleRenderFailure(View&, Error);
    Result<void> rebuildGraphics(View&, ErrorCode);
    void graphicsRecoveryLog(ErrorCode, RecoveryResult, diagnostics::Level);
    void createAtlas();
    void graphicsPresented();
    Result<void> wallpaper(Output&);
    void wallpaperOutcome(Background&, core::RecoveryOutcome);
    void retryBlankWallpapers();
    void requestImage(Output&, std::uint64_t generation, WallpaperGeometry, Color);
    os::WorkerProfile workerProfile() const noexcept;
    Result<void> ensureWorkers();
    Result<void> startIpc();
    ipc::Json status() const;
    ipc::Json inspectSummary() const;
    ipc::Json inspectScene() const;
    ipc::Json inspectResources() const;
    ipc::Json inspectRecovery() const;
    Result<ipc::Json> inspectWindows(const ipc::Json&) const;
    Result<ipc::Json> inspectOverlay(const ipc::Json&);
    ipc::Json diagnosticsMemory() const;
    ipc::Json graphicsStack() const;
    ipc::Json graphicsHealth() const;
    ipc::Json serviceHealth(const platform::CompositorStatus*) const;
    void flushRecoveryHistory();
    ipc::Json vendorSelection() const;
    ipc::Json lastSwapDamage(const View&) const;
    ipc::Json memoryAttribution() const;
    ipc::Json extensionProviders() const;
    ipc::Json extensionProviderHealth() const;
    void launcherProviderResult(std::size_t, core::RecoveryOutcome, std::optional<ErrorCode> = {});
    void noteMemoryBurst();
    void scheduleMemoryTrim();
#ifdef __GLIBC__
    bool memoryTrimSettled() const;
#endif
    void ready();
    bool configHealthy() const;
    void scheduleConfigPromotion();

    // T6c desktop surface registration.
    Result<void> initNotifications();
    void updateNotificationDemand();
    void syncNotifications();
    void notificationAction(services::NotificationTarget, std::string_view);
    Result<void> toggleNotifications(Output&);
    Output* actionOutput(std::optional<std::string_view> requested = {});
    Result<void> desktopPanel(Output&, View&, std::unique_ptr<Node>, std::string_view role,
                              wayland::Size, bool keyboard, bool pointer = true);
    void dispatchNotificationCenter(View&, const wayland::InputEvent&);
    void replacePanelScene(View&, std::unique_ptr<Node>);
    Result<void> createDockView(Output&);
    Result<void> syncDock(Output&);
    void dockPointer(Output&, const wayland::InputEvent&, bool trigger);
    ipc::Json::object_t desktopStatus(const Output&) const;
    Result<void> scanGallery(Output&, bool advance);
    Result<void> selectWallpaper(Output&, std::string);
    void rotateWallpaper(Output&);
    Result<void> toggleGallery(Output&);
    void requestThumbnails(Output&);
    void syncGallery(Output&);
    void releaseGalleryTextures(Output&);
    Result<ipc::Json> desktopAction(std::string_view, const ipc::Json&);
    static bool desktopActionAllowed(std::string_view, const ipc::Json&);

    Result<ipc::Json> launcherAction(desktop::LauncherMode, const ipc::Json&);
    void closeLauncher(Output&);
    void syncLauncher(Output&);
    void handleLauncherInput(Output&, const wayland::InputEvent&);
    void rescanLauncher();
    void cancelLauncherQuery();
    void queryLauncher();
    void activateLauncher();
    std::string_view launcherMessage() const;
    ipc::Json launcherStatus() const;
    void initLauncherProviders();
    void initClipboardCapture();
    bool restoreClipboardHistory(clipboard::HistoryFile);
    void startClipboardCapture();
    void clipboardOffer(const platform::ClipboardSelection*);
    void readClipboardPayload(clipboard::CapturePlan, std::optional<std::string>);
    void saveClipboardHistory();

    Result<ipc::Json> pickerAction(desktop::LauncherMode, const ipc::Json&);
    void closePanelPeers(Output&);
    Result<ipc::Json> toggleStudio();
    Result<ipc::Json> importStudioTheme(const ipc::Json&);
    Result<ipc::Json> exportStudioTheme(const ipc::Json&);
    Result<ipc::Json> startStudioFileAction(std::string_view action, std::string input, bool install);
    void closeStudio(Output&);
    void syncStudio(Output&);
    void handleStudioInput(Output&, const wayland::InputEvent&);
    void loadStudioCatalogue();
    void selectStudioTheme();
    void cancelStudioPreview();
    void persistStudioTheme();
    std::unique_ptr<Node> studioScene() const;
    ipc::Json studioStatus() const;

    Result<ipc::Json> toggleSettings();
    void closeSettings(Output&);
    void syncSettings(Output&);
    void handleSettingsInput(Output&, const wayland::InputEvent&);
    void loadSettings();
    void stageSetting(std::size_t, config::SettingValue);
    void replaySettings();
    void scheduleSettingsCommit();
    void commitSettings();
    void syncSettingsAccessibility();
    void setLiveAccessibility(config::ConfigSnapshot::Accessibility);
    std::unique_ptr<Node> settingsScene() const;
    ipc::Json settingsStatus() const;

    LauncherState launcher_;
    StudioState studio_;
    SettingsState settings_;
    NotificationsState notifications_;
    core::ResourcePolicy surfacePolicy_;
    core::Subscription memoryPolicyWatch_;
    std::unique_ptr<os::MemoryPressureMonitor> memoryPressureMonitor_;
    core::HealthReport memoryHealth_{.state = core::LifecycleState::Ready, .reason = {}};
    bool memoryReduced_ = false;
    bool memoryWarning_ = false;
    core::MonoTime nextMemoryRefusal_{};
#ifdef JGT_FAULT_INJECTION
    core::TimerHandle memoryFaultTimer_;
#endif
    void applyMemoryPolicy();
    void optionalMemoryRefused();
    bool reducedMotion() const noexcept { return liveAccessibility_.reducedMotion || memoryReduced_; }

    const Options& options_;
    Supervision& supervision_;
    core::HealthReport configHealth_, themeHealth_;
    const os::XdgPaths& paths_;
    const config::ConfigSnapshot config_;
    config::Revision configRevision_;
    bool configPromotionRetried_ = false;
    bool configPromotionDegraded_ = false; // configHealth_ reports a failed last-known-good promotion
    static desktop::Accessibility accessibility(const config::ConfigSnapshot::Accessibility& config) noexcept {
        return {config.textScale, config.highContrast};
    }
    Result<void> watchTheme();
    Result<void> buildBarScene(Output&);
    void applyTheme();
    void restyle(bool rebuild);

    // The engine outlives the shell; the shell owns presentation of its snapshots.
    theme::ThemeEngine& themes_;
    std::array<core::Subscription, static_cast<std::size_t>(theme::TokenGroup::Count)> themeWatches_;
    unsigned themeGroups_ = 0;
    std::uint64_t themeSwitches_ = 0;
    config::ConfigSnapshot::Accessibility liveAccessibility_;
    desktop::Style style_;
    diagnostics::Logger& logger_;
    os::EventLoop& loop_;
    std::unique_ptr<wayland::Display> display_;
    TextShaper shaper_;
    std::unique_ptr<gles::Renderer> renderer_;
    std::unique_ptr<GlyphAtlas> atlas_;
    std::list<Output> outputs_;
    std::unique_ptr<platform::CompositorAdapter> compositor_;
    std::unique_ptr<ipc::Server> ipc_;
    std::unique_ptr<os::WorkerPool> workers_;
    std::optional<os::MemoryLedger> decodeLedger_;
    std::unique_ptr<TextureCache> textures_;
    std::set<std::string> ambiguousMonitorBases_;
    std::shared_ptr<const platform::CompositorSnapshot> snapshot_;
    core::Subscription outputsChanged_, capabilitiesChanged_, compositorState_, compositorStatus_;
    core::TimerHandle clock_, frameExit_, textureTick_, configHealthyTimer_;
    std::optional<bool> clockSeconds_;
    core::TimerHandle barKeyboardTimer_;
    core::TokenBucket centerBudget_{8, seconds(2), core::monoNow()};
    core::TokenBucket barFocusBudget_{barFocusBurst, barFocusRefill, core::monoNow()};
    Output* keyboardBar_ = nullptr; // Borrows the active entry in outputs_.
    core::MonoTime barKeyboardDeadline_{};
    std::optional<core::MonoTime> barKeyboardCooldownUntil_;
    bool barKeyboardReceivedKey_ = false;
    // Set by the first wl_keyboard.enter of the current bar keyboard session. A leave or key
    // read before it belongs to the previous session on the same surface (the compositor sends
    // that leave after we drop to None, possibly after a new bar.focus) and must not end this one.
    bool barKeyboardEntered_ = false;
    os::RequestHandle configPromotion_, historyWrite_;
    std::vector<std::pair<config::ConfigSnapshot::Wallpaper, ErrorCode>> rejectedWallpapers_;
    std::optional<Error> failure_;
    diagnostics::HealthReport graphics_;
    std::optional<EglVendorSelection> vendorSelection_;
    Stats stats_;
#ifdef __GLIBC__
    core::TimerHandle memoryTrim_;
    bool memoryTrimPending_ = true;
#endif
    DesktopServices desktopServices_;
    std::optional<desktop::SinkLevel> lastSink_;
    core::TimerHandle osdTimer_;
    std::uint64_t osdKeyboardEnters_ = 0;
    bool closeControlCenter_ = false;
    bool hideOsd_ = false;
    const wayland::InputEvent* press_ = nullptr; // Borrows the current dispatched press.
    bool lite_;
    bool queued_ = false;
    bool topologyChanged_ = true;
    bool metadataChanged_ = false;
    bool monitorLayoutsChanged_ = false;
    bool desktopChanged_ = true;
    bool ready_ = false;
    bool damageOverlay_ = false;
    core::MonoTime inspectStarted_ = options_.inspect ? core::monoNow() : core::MonoTime{};
};

void Shell::log(ModuleId module, ErrorCode code) {
    if (const auto* info = errorInfo(code)) {
        logger_.write({.level = diagnostics::levelFor(info->severity), .module = module, .code = code,
                       .operation = diagnostics::Operation::Run, .fields = {}});
    }
}

void Shell::stop(Error error) {
    if (!failure_) {
        if (graphics_.state == HealthState::Recovering && graphics_.reason) {
            graphicsRecoveryLog(*graphics_.reason, RecoveryResult::Failed, diagnostics::Level::Error);
            graphics_.state = HealthState::Failed;
        }
        failure_ = error;
    }
    loop_.stop();
}

void Shell::schedule() {
    if (queued_ || failure_) {
        return;
    }
    queued_ = true;
    if (auto posted = loop_.post([this] {
        queued_ = false;
        if (!failure_) {
            pump();
        }
    }); !posted) {
        stop(posted.error());
    }
}

Result<void> Shell::observe(wayland::Surface& surface, core::Subscription& destination) {
    auto handle = surface.state().subscribe([this](const auto&) { schedule(); });
    if (!handle) {
        return std::unexpected(handle.error());
    }
    destination = std::move(*handle);
    return {};
}

namespace {

bool studioThemeId(std::string_view id) {
    // ThemeEngine's 80-byte limit is stricter than the IPC field limit.
    if (id.size() > 80 || !(id.starts_with("builtin:") || id.starts_with("user:"))) return false;
    const auto name = id.substr(id.find(':') + 1);
    bool needAlnum = true;
    for (const char ch : name) {
        const bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (!alnum && (needAlnum || (ch != '-' && ch != '.'))) return false;
        needAlnum = !alnum;
    }
    return !needAlnum;
}

bool studioFileActionAllowed(std::string_view method, const ipc::Json& params) {
    const bool importing = method == "studio.import";
    const auto install = params.find("install");
    if (install != params.end() && (!importing || !install->is_boolean())) return false;
    if (params.size() != (install == params.end() ? 1U : 2U)) return false;
    const auto value = params.find(importing ? "path" : "id");
    if (value == params.end() || !value->is_string()) return false;
    const auto& text = value->get_ref<const std::string&>();
    return importing ? text.starts_with('/') && text.size() <= 4096 && !text.contains('\0')
                     : studioThemeId(text);
}

} // namespace

Result<void> Shell::startIpc() {
    using ipc::Json;
    ipc::Methods methods{
        {"status", {ipc::MethodClass::Query, [this](const Json& params) -> Result<Json> {
            if (params == Json{{"refresh", true}}) {
                desktopServices_.retryAudio();
            } else if (!params.empty()) {
                return fail(ErrorCode::IPC_004, "Status accepts only an explicit refresh");
            }
            return status();
        }}},
        {"quit", {ipc::MethodClass::Action, [this](const Json&) -> Result<Json> {
            // Complete the IPC callback, including writing its response, before stopping.
            if (auto posted = loop_.post([this] { loop_.stop(); }); !posted) {
                return std::unexpected(posted.error());
            }
            return Json{{"quitting", true}};
        }}},
        {"controlCenter.toggle", {ipc::MethodClass::Action, [this](const Json&) -> Result<Json> {
            auto toggled = toggleControlCenter(activeDesktopOutput());
            if (!toggled) return std::unexpected(toggled.error());
            return Json{{"open", *toggled}};
        }}},
        // Notification and wallpaper actions; desktopActionAllowed validates their parameters.
        {"notifications.toggle", {ipc::MethodClass::Action, [this](const Json& p) { return desktopAction("notifications.toggle", p); }}},
        {"wallpaper.next", {ipc::MethodClass::Action, [this](const Json& p) { return desktopAction("wallpaper.next", p); }}},
        {"wallpaper.set", {ipc::MethodClass::Action, [this](const Json& p) { return desktopAction("wallpaper.set", p); }}},
        {"wallpaper.gallery", {ipc::MethodClass::Action, [this](const Json& p) { return desktopAction("wallpaper.gallery", p); }}},
        {"launcher.toggle", {ipc::MethodClass::Action, [this](const Json& p) { return pickerAction(desktop::LauncherMode::Universal, p); }}},
        {"clipboard.toggle", {ipc::MethodClass::Action, [this](const Json& p) { return pickerAction(desktop::LauncherMode::Clipboard, p); }}},
        {"emoji.toggle", {ipc::MethodClass::Action, [this](const Json& p) { return pickerAction(desktop::LauncherMode::Emoji, p); }}},
        {"studio.toggle", {ipc::MethodClass::Action, [this](const Json&) { return toggleStudio(); }}},
        {"studio.import", {ipc::MethodClass::Action, [this](const Json& p) { return importStudioTheme(p); }}},
        {"studio.export", {ipc::MethodClass::Action, [this](const Json& p) { return exportStudioTheme(p); }}},
        {"settings.toggle", {ipc::MethodClass::Action, [this](const Json&) { return toggleSettings(); }}},
        {"bar.focus", {ipc::MethodClass::Action, [this](const Json& params) { return focusBar(params); }}},
    };
    constexpr std::size_t inspectReplyLimit = 256 * 1024;
    std::optional<ipc::DisabledNamespace> disabled;
    if (options_.inspect) {
        const auto add = [&](const char* name, ipc::Handler handler,
                             ipc::MethodClass classification = ipc::MethodClass::Query) {
            methods.emplace(name, ipc::Method{classification, std::move(handler),
                                              inspectReplyLimit, ErrorCode::INSPECT_001});
        };
        const auto query = [this](auto get) {
            return [this, get](const Json& params) -> Result<Json> {
                if (!params.empty()) return fail(ErrorCode::INSPECT_001, "Unexpected inspector parameters");
                return (this->*get)();
            };
        };
        add("inspect.summary", query(&Shell::inspectSummary));
        add("inspect.scene", query(&Shell::inspectScene));
        add("inspect.resources", query(&Shell::inspectResources));
        add("inspect.recovery", query(&Shell::inspectRecovery));
        add("inspect.windows", [this](const Json& params) { return inspectWindows(params); });
        // This action can only affect the shell's own rendered views.
        add("inspect.overlay", [this](const Json& params) { return inspectOverlay(params); },
            ipc::MethodClass::Action);
    } else {
        disabled.emplace(ipc::DisabledNamespace{"inspect.", ErrorCode::INSPECT_001});
    }
    auto server = ipc::Server::start(loop_, paths_, std::move(methods),
        [safeMode = options_.safeMode](std::string_view method, ipc::MethodClass classification, const Json& params) {
        if (classification != ipc::MethodClass::Action || !params.is_object()) {
            return false;
        }
        if (method == "inspect.overlay") return true; // Registered only when inspection is enabled.
        if (safeMode && (method == "studio.toggle" || method == "studio.import" ||
                         method == "studio.export" || method == "settings.toggle")) {
            return false;
        }
        if (method == "quit" || method == "controlCenter.toggle" || method == "launcher.toggle" ||
            method == "clipboard.toggle" || method == "emoji.toggle" ||
            method == "studio.toggle" || method == "settings.toggle") {
            return params.empty();
        }
        if (method == "studio.import" || method == "studio.export") {
            return studioFileActionAllowed(method, params);
        }
        if (method != "bar.focus") {
            return desktopActionAllowed(method, params);
        }
        if (params.empty()) {
            return true;
        }
        const auto output = params.find("output");
        if (params.size() != 1 || output == params.end() || !output->is_string()) {
            return false;
        }
        const auto& name = output->get_ref<const std::string&>();
        return !name.empty() && name.size() <= maxOutputNameBytes && !name.contains('\0');
    }, [this](ErrorCode code) { log(ModuleId::Ipc, code); }, {}, std::move(disabled));
    if (!server) {
        return std::unexpected(server.error());
    }
    ipc_ = std::move(*server);
    return {};
}

Result<ipc::Json> Shell::focusBar(const ipc::Json& params) {
    const auto now = core::monoNow();
    if (keyboardBar_ && now >= barKeyboardDeadline_) {
        expireBarKeyboard(now);
        if (failure_) {
            return std::unexpected(*failure_);
        }
    }
    if (barKeyboardCooldownUntil_ && now < *barKeyboardCooldownUntil_) {
        return fail(ErrorCode::IPC_002, "bar.focus cooling down after an unattended session");
    }
    const auto name = params.empty() ? std::string_view{} : params["output"].get_ref<const std::string&>();
    auto output = std::ranges::find_if(outputs_, [&](const Output& candidate) {
        return candidate.bar.mapped() && (name.empty() || candidate.identity.name == name);
    });
    if (output == outputs_.end()) {
        return fail(ErrorCode::IPC_006, "No mapped bar on the requested output");
    }
    if (keyboardBar_ == &*output) {
        return ipc::Json{{"output", output->identity.name}};
    }
    auto budget = barFocusBudget_;
    if (!budget.tryConsume(now)) {
        return fail(ErrorCode::IPC_002, "bar.focus rate limit exceeded");
    }
    if (keyboardBar_) {
        leaveBarKeyboard();
        if (failure_) {
            return std::unexpected(*failure_);
        }
    } else {
        barKeyboardDeadline_ = now + barKeyboardIdle;
        barKeyboardReceivedKey_ = false;
    }
    if (auto armed = armBarKeyboardTimeout(); !armed) {
        return std::unexpected(armed.error());
    }
    if (auto changed = output->setBarKeyboardMode(wayland::KeyboardMode::Exclusive); !changed) {
        barKeyboardTimer_.cancel();
        return std::unexpected(changed.error());
    }
    keyboardBar_ = &*output;
    barKeyboardEntered_ = false;
    barFocusBudget_ = budget;
    return ipc::Json{{"output", output->identity.name}};
}

Result<void> Shell::armBarKeyboardTimeout() {
    auto timer = loop_.at(barKeyboardDeadline_, [this] { expireBarKeyboard(core::monoNow()); });
    if (!timer) {
        return std::unexpected(timer.error());
    }
    barKeyboardTimer_ = std::move(*timer);
    return {};
}

void Shell::expireBarKeyboard(core::MonoTime now) {
    if (!barKeyboardReceivedKey_) {
        barKeyboardCooldownUntil_ = now + barKeyboardCooldown;
    }
    leaveBarKeyboard();
}

void Shell::leaveBarKeyboard() {
    auto* output = std::exchange(keyboardBar_, nullptr);
    barKeyboardEntered_ = false;
    if (!output) {
        return;
    }
    barKeyboardTimer_.cancel();
    if (output->bar.mapped()) {
        if (auto changed = output->setBarKeyboardMode(wayland::KeyboardMode::None); !changed) {
            stop(changed.error());
            return;
        }
    }
    output->bar.scene->focus({});
    schedule();
}

ipc::Json Shell::status() const {
    using ipc::Json;
    auto details = Json::array();
    std::size_t retainedWallpapers = 0;
    std::size_t awaitingWallpaperRelease = 0;
    for (const auto& output : outputs_) {
        const auto* bar = output.barNode();
        const auto clock = bar ? bar->clockBounds() : LogicalRect{};
        const auto barState = output.bar.surface ? output.bar.surface->current() : wayland::SurfaceState{};
        auto widgets = Json::array();
        auto refused = Json::array();
        if (bar) {
            for (const auto id : bar->widgets()) {
                widgets.push_back(id);
            }
            for (const auto& widget : bar->refused()) {
                refused.push_back({{"id", widget.id}, {"reason", refusalName(widget.reason)}});
            }
        }
        const auto privacy = bar ? bar->privacyState() : std::nullopt;
        const bool background = output.background.buffer &&
            !output.background.surface->current().closed;
        retainedWallpapers += background;
        awaitingWallpaperRelease += background && output.background.buffer->busy();
        const auto surfaces = static_cast<int>(background) + output.bar.mapped() +
            output.dock.mapped() + output.popup.mapped() + output.controlCenter.mapped() + output.volumeOsd.mapped() +
            output.toast.mapped() + output.notificationCenter.mapped() + output.gallery.mapped() + output.launcher.mapped() +
            output.studio.mapped() + output.settings.mapped();
        const auto* wallpaper = output.background.buffer.get();
        auto& detail = details.emplace_back(Json{{"name", output.identity.name}, {"surfaces", surfaces},
            {"monitor_key_kind", monitorKeyKindName(output.monitorKeyKind)},
            {"bar_enabled", output.layout.bar.enabled},
            {"bar_position", edgeName(barEdge(output.layout.bar.position))},
            {"bar_requested_position", edgeName(output.layout.bar.position)},
            {"bar_widgets", std::move(widgets)}, {"bar_refused", std::move(refused)},
            {"bar_privacy", privacy ? Json(privacyName(*privacy)) : Json(nullptr)},
            {"bar_privacy_visible", bar && bar->privacyVisible()},
            {"bar_keyboard", keyboardBar_ == &output ? "exclusive" : "none"},
            {"wallpaper_state", wallpaperState(output.background)},
            {"wallpaper_size", wallpaper ? Json{wallpaper->size().width, wallpaper->size().height} : Json(nullptr)},
            {"control_center_open", output.controlCenter.mapped()},
            {"launcher_open", output.launcher.mapped()}, {"launcher_keyboard", output.launcher.keyboardEntered},
            {"studio_open", output.studio.mapped()}, {"studio_keyboard", output.studio.keyboardEntered},
            {"settings_open", output.settings.mapped()}, {"settings_keyboard", output.settings.keyboardEntered},
            {"control_center_keyboard", output.controlCenter.keyboardEntered},
            {"osd_visible", output.volumeOsd.mapped()},
            {"media_visible", output.bar.mapped() && bar && bar->mediaVisible()},
            {"popup_open", output.popup.mapped()}, {"workspaces", bar ? bar->workspaceCount() : 0},
            {"dock_enabled", output.layout.dock.enabled},
            {"dock_position", edgeName(output.layout.dock.position)},
            {"dock_apps", output.dock.mapped() ?
                static_cast<const desktop::Dock&>(output.dock.scene->node()).appCount() : 0},
            {"bar_frames", barState.frames}, {"bar_height", barState.logical.height},
            {"bar_logical_size", {barState.logical.width, barState.logical.height}},
            {"bar_buffer_size", {barState.pixels.width, barState.pixels.height}},
            {"bar_last_swap_damage", lastSwapDamage(output.bar)},
            {"clock_bounds", {clock.x, clock.y, clock.width, clock.height}},
            {"app_label_width", bar ? bar->appLabelWidth() : 0}});
        detail.update(desktopStatus(output));
    }
    const auto niriStatus = compositor_ ? compositor_->status().snapshot().value : nullptr;
    const auto link = niriStatus ? niriStatus->link : CompositorLink::Unavailable;
    const auto cooldown = barKeyboardCooldownUntil_
        ? std::max(milliseconds::zero(), ceil<milliseconds>(*barKeyboardCooldownUntil_ - core::monoNow()))
        : milliseconds::zero();
    const auto controls = desktopServices_.snapshots();
    const auto level = desktop::defaultSink(controls.audio);
    const auto media = desktop::mediaControls(controls.media);
    const auto* manager = controls.network && controls.network->manager ? &*controls.network->manager : nullptr;
    return {{"desktop_controls", {
        {"demanded_services", desktopServices_.activeConsumers()},
        {"wifi_enabled", manager ? Json(manager->wirelessEnabled) : Json(nullptr)},
        {"bluetooth_adapters", controls.bluetooth ? controls.bluetooth->adapters.size() : 0},
        {"power_profiles", controls.power ? controls.power->profiles.size() : 0},
        {"audio_available", level.has_value()},
        {"audio_muted", level ? Json(level->muted) : Json(nullptr)},
        {"media_play_pause", media.playPause},
        {"media_playing", media.playback == services::PlaybackStatus::Playing},
        {"osd_keyboard_enters", osdKeyboardEnters_}}},
        {"launcher", launcherStatus()}, {"studio", studioStatus()}, {"settings", settingsStatus()},
        {"ready", ready_}, {"outputs", outputs_.size()}, {"output_details", std::move(details)},
        {"startup", stats_.startupJson()}, {"bar_focus_cooldown_ms", cooldown.count()},
        {"compositor_available", static_cast<bool>(snapshot_)}, {"safe_mode", options_.safeMode},
        {"mode", recovery::modeName(supervision_.mode())},
        {"no_extensions", options_.noExtensions}, {"no_effects", options_.noEffects},
        {"revision", build::revision}, {"rss_bytes", residentBytes()},
        {"diagnostics_memory", diagnosticsMemory()},
        {"extension_providers", extensionProviders()},
        {"extension_provider_health", extensionProviderHealth()},
        {"health", serviceHealth(niriStatus.get())},
        {"theme", {{"id", themes_.active().id}, {"revision", themes_.snapshot()->revision},
                   {"switches", themeSwitches_}, {"text_scale", style_.accessibility().textScale},
                   {"high_contrast", style_.accessibility().highContrast},
                   {"reduced_motion", liveAccessibility_.reducedMotion}}},
        {"lite", lite_}, {"render", stats_.json()}, {"graphics_stack", graphicsStack()},
        {"graphics_health", graphicsHealth()}, {"egl_selection", vendorSelection()},
        {"wallpaper_buffer_released", stats_.wallpaperBufferReleased},
        {"wallpaper_rebuilds", stats_.wallpaperRebuilds},
        {"wallpaper_buffers_retained", retainedWallpapers},
        {"wallpaper_buffers_awaiting_release", awaitingWallpaperRelease},
        {"memory_attribution", memoryAttribution()}, {"niri", {{"link", linkName(link)},
            {"workspaces", snapshot_ && !snapshot_->workspacesStale ? snapshot_->workspaces.size() : 0},
            {"windows", snapshot_ && !snapshot_->windowsStale ? snapshot_->windows.size() : 0},
            {"overview_open", snapshot_ && !snapshot_->overviewStale ? Json(snapshot_->overviewOpen) : Json(nullptr)},
            {"casts_active", snapshot_ && !snapshot_->castsStale ?
                Json(std::ranges::count_if(snapshot_->casts, &platform::CastInfo::active)) : Json(nullptr)},
            {"focused_output", snapshot_ && snapshot_->focusedOutput ?
                Json(*snapshot_->focusedOutput) : Json(nullptr)}}}};
}

ipc::Json Shell::lastSwapDamage(const View& view) const {
    if (!renderer_ || !view.target) {
        return nullptr;
    }
    const auto damage = renderer_->targetStats(*view.target).lastSwapDamage;
    return damage ? ipc::Json{damage->x, damage->y, damage->width, damage->height} : ipc::Json(nullptr);
}

ipc::Json Shell::vendorSelection() const {
    return {{"policy", vendorPolicyName(config_.graphics.eglVendor)},
        {"main_device_driver", vendorSelection_ ? vendorSelection_->driver : "unknown"},
        {"vendor", vendorSelection_ ? ipc::Json(vendorSelection_->vendor()) : ipc::Json(nullptr)},
        {"reason", vendorSelection_ ? vendorSelection_->reason : "pending"}};
}

ipc::Json Shell::graphicsStack() const {
    if (!renderer_) {
        return nullptr;
    }
    const auto info = renderer_->info();
    const auto* home = std::getenv("HOME");
    const auto redacted = [home](std::string_view value) {
        return diagnostics::redactHome(value, home ? home : "");
    };
    return {{"egl_vendor", redacted(info.eglVendor)}, {"egl_version", redacted(info.eglVersion)},
            {"gl_vendor", redacted(info.glVendor)}, {"gl_renderer", redacted(info.renderer)},
            {"gl_version", redacted(info.glVersion)}, {"software", info.software}};
}

ipc::Json healthJson(HealthState state, core::HealthCause cause, std::optional<ErrorCode> reason,
                     std::uint32_t attempt, std::string_view recoveryResult) {
    using ipc::Json;
    return {{"state", healthName(state)}, {"cause", diagnostics::healthCauseName(cause)},
        {"code", reason ? Json(errorInfo(*reason)->id) : Json(nullptr)},
        {"recovery", {{"attempt", attempt}, {"result", recoveryResult}}}};
}

ipc::Json healthJson(const core::HealthReport& report) {
    return healthJson(diagnostics::toHealthState(report.state), report.cause, report.reason,
                      report.recoveryAttempt, recovery::recoveryName(report.recovery));
}

ipc::Json Shell::graphicsHealth() const {
    const auto recovery = [this] {
        switch (graphics_.recoveryResult) {
        case RecoveryResult::NotAttempted: return "not-attempted";
        case RecoveryResult::Succeeded: return "succeeded";
        case RecoveryResult::Failed: return "failed";
        case RecoveryResult::Deferred: return "deferred";
        }
        return "not-attempted";
    };
    return healthJson(graphics_.state, graphics_.cause, graphics_.reason, graphics_.recoveryAttempt, recovery());
}

ipc::Json Shell::serviceHealth(const platform::CompositorStatus* compositor) const {
    using enum core::LifecycleState;
    const auto [power, audio, network, bluetooth, media] = desktopServices_.health();
    auto profiles = power;
    if (const auto snapshot = desktopServices_.snapshots().power;
        snapshot && power.state == Ready && snapshot->profilesAvailability != core::Availability::Available) {
        profiles.state = Unavailable;
        profiles.cause = core::HealthCause::OptionalUnavailable;
    }
    const auto optional = core::HealthCause::OptionalUnavailable;
    const core::HealthReport disabled{.state = Disabled, .reason = {}, .cause = optional};
    auto notifications = disabled;
    if (notifications_.service) {
        if (const auto report = notifications_.service->health().snapshot().value) notifications = *report;
    }
    auto niri = disabled;
    if (compositor) {
        switch (compositor->link) {
        case CompositorLink::Connecting: niri.state = Starting; break;
        case CompositorLink::Ready: niri.state = Ready; break;
        case CompositorLink::Degraded: niri.state = Degraded; break;
        case CompositorLink::Recovering: niri.state = Recovering; break;
        case CompositorLink::Unavailable: niri.state = Unavailable; break;
        case CompositorLink::Disabled: niri.state = Disabled; break;
        }
        niri.reason = compositor->lastError;
        niri.cause = niri.reason ? core::HealthCause::Dependency :
            niri.state == Disabled ? optional : core::HealthCause::None;
        niri.recoveryAttempt = compositor->recoveryAttempt;
        niri.recovery = compositor->recovery;
    }
    core::HealthReport wallpaperReport{.state = Ready, .reason = {}};
    for (const auto& output : outputs_) {
        const auto& report = output.background.health;
        if (report.state == Ready) continue;
        wallpaperReport = report;
        if (report.recovery == core::RecoveryOutcome::Failed) break;
    }
    core::HealthReport extensionsReport{.state = options_.noExtensions ? Disabled : Ready, .reason = {}};
    for (const auto& provider : launcher_.providers) {
        if (provider.health.state == Degraded || provider.isolation.disabled()) {
            extensionsReport = provider.health;
            extensionsReport.state = Degraded;
            if (provider.isolation.disabled()) break;
        } else if (extensionsReport.state == Ready && provider.health.state == Ready &&
                   provider.health.recovery == core::RecoveryOutcome::Succeeded) {
            extensionsReport = provider.health;
        }
    }
    const auto caps = display_->capabilities().snapshot().value;
    const core::HealthReport wayland{.state = caps && caps->compositor && caps->layerShell && caps->shm ?
        Ready : Starting, .reason = {}};
    return {{"power", healthJson(power)}, {"profiles", healthJson(profiles)}, {"network", healthJson(network)},
        {"bluetooth", healthJson(bluetooth)}, {"media", healthJson(media)}, {"notifications", healthJson(notifications)},
        {"tray", healthJson(disabled)}, {"audio", healthJson(audio)}, {"niri", healthJson(niri)},
        {"wayland", healthJson(wayland)}, {"graphics", graphicsHealth()}, {"config", healthJson(configHealth_)},
        {"theme", healthJson(themeHealth_)}, {"memory", healthJson(memoryHealth_)}, {"extensions", healthJson(extensionsReport)}, {"wallpaper", healthJson(wallpaperReport)}, {"supervisor", healthJson(supervision_.health())}};
}

void Shell::flushRecoveryHistory() {
    const auto history = supervision_.history();
    if (!history || historyWrite_ || !history->pending()) return;
    if (auto workers = ensureWorkers(); !workers) {
        supervision_.reportHistoryFailure();
        return;
    }
    auto job = workers_->submit<void>({{0, 14}, 1}, core::deadlineAfter(seconds(5)),
        os::JobPriority::Background, 0, [history](os::CancellationToken token) -> Result<void> {
            if (token.stopRequested()) return fail(ErrorCode::SUP_007, "Recovery history write cancelled");
            return history->flush();
        }, [this](Result<void> saved) {
            historyWrite_ = {};
            if (!saved) supervision_.reportHistoryFailure();
            else flushRecoveryHistory();
        });
    if (job) historyWrite_ = std::move(*job);
    else supervision_.reportHistoryFailure();
}

ipc::Json Shell::extensionProviders() const {
    // Policy state: providers are constructed lazily when the launcher first opens.
    const bool enabled = !options_.noExtensions;
    return {{"applications", !launcher_.providers[0].isolation.disabled()},
            {"calculator", enabled && !launcher_.providers[1].isolation.disabled()},
            {"emoji", enabled && !launcher_.providers[3].isolation.disabled()},
            {"windows", enabled && compositor_ != nullptr && !launcher_.providers[2].isolation.disabled()},
            {"clipboard_history", enabled && config_.clipboard.enabled}};
}

namespace {
constexpr std::array providerNames{"applications", "calculator", "windows", "emoji"};
constexpr std::array providerDetails{recovery::Detail::Applications, recovery::Detail::Calculator,
                                     recovery::Detail::Windows, recovery::Detail::Emoji};
} // namespace

ipc::Json Shell::extensionProviderHealth() const {
    using core::LifecycleState;
    ipc::Json result = ipc::Json::object();
    for (std::size_t i = 0; i < launcher_.providers.size(); ++i) {
        auto report = launcher_.providers[i].health;
        if (i != 0 && (options_.noExtensions || (i == 2 && !compositor_))) {
            report = {.state = LifecycleState::Disabled, .reason = {},
                      .cause = core::HealthCause::OptionalUnavailable};
        }
        result[providerNames[i]] = healthJson(report);
    }
    const bool clipboard = !options_.noExtensions && config_.clipboard.enabled;
    result["clipboard_history"] = healthJson(core::HealthReport{
        .state = clipboard ? LifecycleState::Ready : LifecycleState::Disabled, .reason = {},
        .cause = clipboard ? core::HealthCause::None : core::HealthCause::OptionalUnavailable});
    return result;
}

void Shell::launcherProviderResult(std::size_t index, core::RecoveryOutcome result,
                                   std::optional<ErrorCode> code) {
    using core::HealthCause;
    using core::LifecycleState;
    using core::RecoveryOutcome;
    auto& provider = launcher_.providers[index];
    if (!std::exchange(provider.pending, false)) return;
    if (result == RecoveryOutcome::Succeeded) {
        if (provider.health.state != LifecycleState::Ready) {
            if (provider.health.reason) {
                supervision_.recordRuntime(*provider.health.reason, recovery::Strategy::ProviderIsolation,
                    provider.health.recoveryAttempt, result, providerDetails[index]);
            }
            provider.health = {.state = LifecycleState::Ready, .reason = {},
                .recoveryAttempt = provider.health.recoveryAttempt, .recovery = result};
        }
        return;
    }
    if (result == RecoveryOutcome::Deferred) {
        provider.health.state = LifecycleState::Unavailable;
        provider.health.cause = HealthCause::Dependency;
        return;
    }
    if (code == ErrorCode::CORE_003) {
        optionalMemoryRefused();
        return;
    }
    const auto attempt = provider.isolation.fail(core::monoNow());
    provider.health = {.state = LifecycleState::Degraded, .reason = code.value_or(ErrorCode::EXT_001),
        .operation = core::LifecycleOperation::Run, .recoveryAttempt = attempt,
        .recovery = result, .cause = HealthCause::Failure};
    supervision_.recordRuntime(*provider.health.reason, recovery::Strategy::ProviderIsolation, attempt,
        result, providerDetails[index]);
    if (provider.isolation.disabled()) {
        provider.health.state = LifecycleState::Disabled;
        provider.health.reason = ErrorCode::EXT_001;
        provider.health.recovery = RecoveryOutcome::Succeeded;
        log(ModuleId::Extensions, ErrorCode::EXT_001);
        supervision_.recordRuntime(ErrorCode::EXT_001, recovery::Strategy::ProviderIsolation, attempt,
            RecoveryOutcome::Succeeded, providerDetails[index]);
    }
}

ipc::Json Shell::memoryAttribution() const {
    using ipc::Json;
    Json heap = nullptr;
#if defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 33)
    const auto allocator = ::mallinfo2();
    heap = {{"arena", allocator.arena}, {"hblkhd", allocator.hblkhd},
            {"uordblks", allocator.uordblks}, {"fordblks", allocator.fordblks}};
#endif
#endif
    const auto atlas = atlas_ ? atlas_->bytes() : AtlasByteBudget{};
    auto buffers = Json::array();
    std::size_t outputIndex = 0;
    const auto estimate = [&](std::string_view role, wayland::Size pixels, unsigned count) {
        if (pixels.width > 0 && pixels.height > 0) {
            const auto bytes = static_cast<std::uint64_t>(pixels.width) *
                static_cast<std::uint64_t>(pixels.height) * 4 * count;
            buffers.push_back({{"output_index", outputIndex}, {"surface", role},
                {"width_px", pixels.width}, {"height_px", pixels.height},
                {"swap_buffers", count}, {"estimated_bytes", bytes}});
        }
    };
    for (const auto& output : outputs_) {
        const auto& background = output.background;
        if (background.buffer && !background.surface->current().closed) {
            estimate("wallpaper", background.buffer->size(), 1);
        }
        const auto addView = [&](std::string_view role, const View& view) {
            if (view.mapped()) {
                // EGL does not report the driver's swap chain length.
                estimate(role, view.surface->current().pixels, 2);
            }
        };
        addView("bar", output.bar);
        addView("dock", output.dock);
        addView("popup", output.popup);
        ++outputIndex;
    }
    return {{"glyph_atlas_r8_bytes", atlas.coverage}, {"glyph_atlas_rgba_bytes", atlas.color},
            {"texture_cache_bytes", textures_ ? textures_->bytes() : 0},
            {"gpu_texture_bytes", renderer_ ? renderer_->stats().textureBytes : 0},
            {"surface_buffers", std::move(buffers)},
            {"wallpaper_shm_bytes", display_->shmBytes()},
            {"image_ledger_used_bytes", decodeLedger_ ? decodeLedger_->used() : 0},
            {"image_ledger_peak_bytes", decodeLedger_ ? decodeLedger_->peak() : 0},
            {"image_ledger_limit_bytes", decodeLedger_ ? decodeLedger_->limit() : 0},
            {"worker_pool_threads", workers_ ? workers_->workerCount() : 0},
            {"mallinfo2_bytes", std::move(heap)}};
}

#include "inspector.inc"

Result<void> Shell::run() {
    supervision_.onHistory([this] { flushRecoveryHistory(); });
    flushRecoveryHistory();
    const auto graphics = lite_ ? core::GraphicsProfile::Lite
        : config_.profile == config::Profile::Ultra ? core::GraphicsProfile::Ultra
        : config_.profile == config::Profile::Balanced ? core::GraphicsProfile::Balanced : core::GraphicsProfile::Auto;
    core::PolicySettings settings{graphics, core::EnergyMode::Balanced};
    if (config_.energy == config::Energy::Eco) settings.energy = core::EnergyMode::Eco;
    if (config_.energy == config::Energy::Performance) settings.energy = core::EnergyMode::Performance;
    auto memoryWatch = surfacePolicy_.current().subscribe([this](const auto&) { schedule(); });
    if (memoryWatch) memoryPolicyWatch_ = std::move(*memoryWatch);
    else log(ModuleId::Core, memoryWatch.error().code);
#ifdef JGT_FAULT_INJECTION
    const auto* memoryFault = std::getenv("JGT_FAULT");
    if (!memoryFault || std::string_view(memoryFault) != "runtime-memory-pressure")
#endif
    {
        auto monitor = os::MemoryPressureMonitor::start(loop_, surfacePolicy_);
        if (monitor) memoryPressureMonitor_ = std::move(*monitor);
        else log(ModuleId::Core, monitor.error().code);
    }
    if (auto services = desktopServices_.initialize(settings); !services) {
        log(ModuleId::Desktop, services.error().code);
    }
    if (auto started = initNotifications(); !started) return started;
    if (auto watched = watchTheme(); !watched) return watched;
    if (auto started = startIpc(); !started) {
        return started;
    }
    if (const char* socket = std::getenv("NIRI_SOCKET"); socket && *socket) {
        niri::NiriOptions options;
        options.socketPath = socket;
        options.report = [this](ErrorCode code) { log(ModuleId::Niri, code); };
        options.recovery = [this](ErrorCode code, unsigned attempt, core::RecoveryOutcome outcome) {
            if (code == ErrorCode::RECOVERY_001) log(ModuleId::Niri, code);
            supervision_.recordRuntime(code, recovery::Strategy::NiriResync, attempt, outcome);
        };
        auto adapter = niri::makeNiriAdapter(loop_, std::move(options));
        if (adapter) {
            compositor_ = std::move(*adapter);
            const auto changed = [this](const auto&) {
                desktopChanged_ = true;
                schedule();
            };
            auto state = compositor_->state().subscribe(changed);
            auto status = compositor_->status().subscribe(changed);
            if (!state || !status) {
                return std::unexpected(!state ? state.error() : status.error());
            }
            compositorState_ = std::move(*state);
            compositorStatus_ = std::move(*status);
        } else {
            log(ModuleId::Niri, adapter.error().code);
        }
    }

    initClipboardCapture();
    const auto topology = [this](const auto&) {
        topologyChanged_ = true;
        schedule();
    };
    auto outputs = display_->outputs().subscribe(topology);
    auto capabilities = display_->capabilities().subscribe(topology);
    if (!outputs || !capabilities) {
        return std::unexpected(!outputs ? outputs.error() : capabilities.error());
    }
    outputsChanged_ = std::move(*outputs);
    capabilitiesChanged_ = std::move(*capabilities);
    display_->onInput([this](auto events) { handleInputs(events); });
    display_->onShmReclaimed([this] { retryBlankWallpapers(); });
    schedule();
    const auto dispatched = failure_ ? Result<void>{std::unexpected(*failure_)} : display_->run();
    if (options_.stats) {
        stats_.updateStartup();
        const auto caps = display_->capabilities().snapshot().value;
        auto stats = stats_.exitJson(caps && caps->presentation);
        stats["graphics_stack"] = graphicsStack();
        stats["egl_selection"] = vendorSelection();
        stats["memory_attribution"] = memoryAttribution();
        std::cerr << stats.dump() << '\n';
    }
    if (failure_) {
        return std::unexpected(*failure_);
    }
    return dispatched;
}

void Shell::shutdown() {
    supervision_.onHistory({});
    if (graphics_.state == HealthState::Recovering && graphics_.reason) {
        supervision_.recordRuntime(*graphics_.reason, recovery::Strategy::GraphicsRecreation,
            graphics_.recoveryAttempt, core::RecoveryOutcome::Deferred);
        graphics_.state = HealthState::Failed;
    }
    historyWrite_.cancel();
    memoryPressureMonitor_.reset();
    memoryPolicyWatch_.cancel();
#ifdef JGT_FAULT_INJECTION
    memoryFaultTimer_.cancel();
#endif
    ipc_.reset();
    cancelLauncherQuery();
    launcher_.selection.cancel();
    launcher_.hintRead.cancel();
    launcher_.payloadRead.cancel();
    launcher_.scan.cancel();
    launcher_.load.cancel();
    launcher_.save.cancel();
    launcher_.saveNext.cancel();
    launcher_.windows.reset();
    for (auto& watch : themeWatches_) watch.cancel();
    cancelStudioPreview();
    studio_.scan.cancel();
    studio_.commit.cancel();
    studio_.fileJob.cancel();
    settings_.timer.cancel();
    settings_.job.cancel();
    osdTimer_.cancel();
    desktopServices_.shutdown();
    notifications_.timer.cancel();
    notifications_.moduleTimer.cancel();
    notifications_.subscription.cancel();
    notifications_.hub.reset();
    notifications_.registry.shutdown();
    barKeyboardTimer_.cancel();
    keyboardBar_ = nullptr;
    clock_.cancel();
    frameExit_.cancel();
    configHealthyTimer_.cancel();
    configPromotion_.cancel();
    outputsChanged_.cancel();
    capabilitiesChanged_.cancel();
    compositorState_.cancel();
    compositorStatus_.cancel();
    compositor_.reset();
    display_->onInput({});
    display_->onShmReclaimed({});
    textureTick_.cancel();
#ifdef __GLIBC__
    memoryTrim_.cancel();
#endif
    textures_.reset();
    if (workers_) {
        workers_->stopAccepting();
        for (auto& output : outputs_) {
            output.background.decode.cancel();
            output.wallpaperGallery.scan.cancel();
            output.wallpaperGallery.thumbnails.cancel();
        }
        workers_.reset();
    }
    atlas_.reset();
    renderer_.reset();
    outputs_.clear();
    display_.reset();
}

Result<void> Shell::addOutput(const wayland::Output& identity) {
    auto& output = outputs_.emplace_back();
    output.identity = identity;
    output.monitor.name = identity.name;
    output.layout = config_.effective(identity.name);
    if (auto background = createBackground(output); !background) {
        return background;
    }
    if (auto bar = createBar(output); !bar) {
        return bar;
    }
    rotateWallpaper(output);
    return createDock(output);
}

Result<void> Shell::createBackground(Output& output) {
    using wayland::Edge;
    auto background = display_->createLayer({
        .output = output.identity.id, .layer = wayland::Layer::Background,
        .anchors = Edge::Top | Edge::Bottom | Edge::Left | Edge::Right, .requestedSize = {},
        .exclusiveZone = -1, .exclusiveEdge = {}, .roleNamespace = "jgt-wallpaper",
        .acceptsPointerInput = false,
    });
    if (!background) {
        return std::unexpected(background.error());
    }
    output.background.surface = std::move(*background);
    const auto rejected = std::ranges::find(rejectedWallpapers_, output.layout.wallpaper,
        &decltype(rejectedWallpapers_)::value_type::first);
    if (rejected != rejectedWallpapers_.end()) {
        output.background.rejected = true;
        output.background.fallbackPending = true;
        output.background.health = {.state = core::LifecycleState::Recovering, .reason = rejected->second,
            .operation = core::LifecycleOperation::Run, .recoveryAttempt = 1,
            .recovery = core::RecoveryOutcome::Deferred, .cause = core::HealthCause::Failure};
    }
    return observe(*output.background.surface, output.background.changes);
}

Result<void> Shell::createBar(Output& output) {
    using wayland::Edge;
    const auto& settings = output.layout.bar;
    if (!settings.enabled) {
        return {};
    }
    const auto height = static_cast<std::int32_t>(settings.height);
    const auto edge = barEdge(settings.position) == config::Edge::Top ? Edge::Top : Edge::Bottom;
    auto bar = display_->createLayer({
        .output = output.identity.id, .layer = wayland::Layer::Top,
        .anchors = edge | Edge::Left | Edge::Right, .requestedSize = {0, height},
        .exclusiveZone = settings.reserveSpace ? height : 0, .exclusiveEdge = {},
        .keyboard = wayland::KeyboardMode::None,
        .roleNamespace = "jgt-bar",
    });
    if (!bar) {
        return std::unexpected(bar.error());
    }
    output.bar.surface = std::move(*bar);
    if (auto built = buildBarScene(output); !built) {
        return built;
    }
    return observe(*output.bar.surface, output.bar.changes);
}

Result<void> Shell::buildBarScene(Output& output) {
    auto sink = [this, &output](desktop::Intent message) { intent(output, std::move(message)); };
    auto barNode = desktop::Bar::create(shaper_, style_, sink, output.layout.bar, [this](auto action) {
        desktopServices_.dispatch(action);
    });
    if (!barNode) {
        return std::unexpected(barNode.error());
    }
    (*barNode)->setTime(WallClock::now());
    output.bar.scene = std::make_unique<SceneRoot>(std::move(*barNode));
    style_.apply(*output.bar.scene, reducedMotion());
    return {};
}

Result<void> Shell::createDock(Output& output) {
    const auto& settings = output.layout.dock;
    output.dockTrigger = {};
    output.dockTrigger.visibility.configure(settings.enabled, settings.autoHide, milliseconds(settings.hideDelayMs));
    return syncDock(output);
}

Result<void> Shell::createDockView(Output& output) {
    using wayland::Edge;
    const auto& settings = output.layout.dock;
    if (!settings.enabled) {
        return {};
    }
    const auto thickness = static_cast<std::int32_t>(std::ceil(
        style_.metric("geometry", "controlMin") + 2 * style_.metric("spacing", "xs")));
    const bool vertical = settings.position == config::Edge::Left || settings.position == config::Edge::Right;
    auto dock = display_->createLayer({
        .output = output.identity.id, .layer = wayland::Layer::Top,
        .anchors = vertical
            ? (settings.position == config::Edge::Left ? Edge::Left : Edge::Right) | Edge::Top | Edge::Bottom
            : (settings.position == config::Edge::Top ? Edge::Top : Edge::Bottom) | Edge::Left | Edge::Right,
        .requestedSize = vertical ? wayland::Size{thickness, 0} : wayland::Size{0, thickness},
        .exclusiveZone = settings.autoHide ? -1 : 0, .exclusiveEdge = {}, .roleNamespace = "jgt-dock",
    });
    if (!dock) {
        return std::unexpected(dock.error());
    }
    output.dock.surface = std::move(*dock);
    auto sink = [this, &output](desktop::Intent message) { intent(output, std::move(message)); };
    output.dock.scene = std::make_unique<SceneRoot>(
        std::make_unique<desktop::Dock>(shaper_, style_, sink, vertical));
    style_.apply(*output.dock.scene, reducedMotion());
    static_cast<desktop::Dock&>(output.dock.scene->node()).update(
        output.dockModel.update(output.layout.dock.showRunning ? snapshot_.get() : nullptr,
                                output.layout.dock.pinnedApps));
    return observe(*output.dock.surface, output.dock.changes);
}

void Shell::detach(View& view) {
    if (view.target) {
        renderer_->detach(*view.target);
    }
    view = {};
}

void Shell::removeOutput(Output& output) {
    if (keyboardBar_ == &output) {
        leaveBarKeyboard();
    }
    for (const auto* surface : output.startupSurfaces()) {
        if (surface) {
            stats_.updateStartup(surface);
        }
    }
    output.background.decode.cancel();
    if (output.volumeOsd.surface) closeVolumeOsd();
    detach(output.controlCenter);
    detach(output.popup);
    detach(output.toast);
    detach(output.notificationCenter);
    releaseGalleryTextures(output);
    detach(output.gallery);
    closeLauncher(output);
    closeStudio(output);
    closeSettings(output);
    detach(output.dock);
    detach(output.bar);
}

Result<void> Shell::syncOutputs() {
    const auto capabilities = display_->capabilities().snapshot().value;
    const auto discovered = display_->outputs().snapshot().value;
    if (!capabilities || !discovered) {
        return {};
    }
    bool changed = false;
    bool removed = false;
    for (auto it = outputs_.begin(); it != outputs_.end();) {
        auto match = std::ranges::find(*discovered, it->identity.id, &wayland::Output::id);
        if (match == discovered->end()) {
            removeOutput(*it);
            it = outputs_.erase(it);
            changed = true;
            removed = true;
        } else {
            if (it->identity.name != match->name) {
                it->monitor = {};
                it->monitor.name = match->name;
            }
            const auto& previous = it->identity;
            changed |= previous.name != match->name || previous.modePixels != match->modePixels ||
                previous.refreshMilliHz != match->refreshMilliHz || previous.scale != match->scale ||
                previous.transform != match->transform || previous.x != match->x || previous.y != match->y;
            it->identity = *match;
            ++it;
        }
    }
    for (const auto& output : *discovered) {
        if (std::ranges::none_of(outputs_, [&](const auto& existing) { return existing.identity.id == output.id; })) {
            if (auto added = addOutput(output); !added) {
                return added;
            }
            changed = true;
        }
    }
    if (removed) {
        retryBlankWallpapers();
    }
    if (changed) {
        noteMemoryBurst();
        metadataChanged_ = true;
        monitorLayoutsChanged_ = true;
        desktopChanged_ = true;
        diagnostics::LogFields fields;
        fields.count = outputs_.size();
        logger_.write({.level = diagnostics::Level::Info, .module = ModuleId::Desktop,
                       .code = {}, .operation = diagnostics::Operation::Run, .fields = fields});
    }
    return {};
}

Result<void> Shell::syncLayouts() {
    bool changed = std::exchange(monitorLayoutsChanged_, false);
    if (snapshot_) {
        for (auto& output : outputs_) {
            const auto match = std::ranges::find(snapshot_->outputs, output.identity.name,
                                                 &platform::OutputInfo::name);
            if (match != snapshot_->outputs.end() &&
                (output.monitor.make != match->make || output.monitor.model != match->model ||
                 output.monitor.serial != match->serial)) {
                output.monitor = *match;
                changed = true;
            }
        }
    }
    if (!changed) {
        return {};
    }
    std::vector<platform::OutputInfo> connected;
    connected.reserve(outputs_.size());
    for (const auto& output : outputs_) {
        connected.push_back(output.monitor);
    }
    auto keys = desktop::monitorKeys(connected, std::move(ambiguousMonitorBases_));
    ambiguousMonitorBases_ = std::move(keys.ambiguousBases);

    auto key = keys.keys.begin();
    for (auto& output : outputs_) {
        const auto& monitorKey = *key++;
        output.monitorKeyKind = monitorKey.kind;
        auto next = config_.effective(monitorKey.value);
        const auto previous = std::exchange(output.layout, std::move(next));
        if (previous.bar != output.layout.bar) {
            if (keyboardBar_ == &output) {
                leaveBarKeyboard();
            }
            if (output.bar.surface) {
                stats_.updateStartup(output.bar.surface.get());
            }
            detach(output.popup);
            detach(output.controlCenter);
            if (output.volumeOsd.surface) closeVolumeOsd();
            output.closePopup = false;
            detach(output.bar);
            output.primaryScale120 = 0;
            if (auto created = createBar(output); !created) {
                return created;
            }
        }
        if (previous.dock != output.layout.dock) {
            if (output.dock.surface) {
                stats_.updateStartup(output.dock.surface.get());
            }
            detach(output.dock);
            if (auto created = createDock(output); !created) {
                return created;
            }
        }
        if (previous.wallpaper != output.layout.wallpaper) {
            stats_.updateStartup(output.background.surface.get());
            output.background.decode.cancel();
            output.background = {};
            releaseGalleryTextures(output);
            detach(output.gallery);
            output.wallpaperGallery = {};
            rotateWallpaper(output);
            if (auto created = createBackground(output); !created) {
                return created;
            }
        }
    }
    return {};
}

Result<void> Shell::updateDesktop() {
    snapshot_.reset();
    if (compositor_) {
        const auto status = compositor_->status().snapshot().value;
        if (status && (status->link == CompositorLink::Ready || status->link == CompositorLink::Degraded)) {
            snapshot_ = compositor_->state().snapshot().value;
        }
    }
    if (auto layouts = syncLayouts(); !layouts) {
        return layouts;
    }
    std::optional<bool> clockSeconds;
    for (auto& output : outputs_) {
        if (auto* bar = output.barNode()) {
            bar->update(snapshot_.get(), output.identity.name);
            if (bar->hasClock()) {
                clockSeconds = clockSeconds.value_or(false) || output.layout.bar.showSeconds;
            }
        }
        if (output.dock.scene) {
            const auto apps = output.dockModel.update(output.layout.dock.showRunning ? snapshot_.get() : nullptr,
                                                     output.layout.dock.pinnedApps);
            static_cast<desktop::Dock&>(output.dock.scene->node()).update(apps);
        }
    }
    if (clockSeconds != clockSeconds_) {
        clockSeconds_ = clockSeconds;
        tick();
    }
    return {};
}

void Shell::tick() {
    clock_.cancel();
    if (!clockSeconds_) {
        return;
    }
    const auto now = WallClock::now();
    for (auto& output : outputs_) {
        if (auto* bar = output.barNode(); bar && bar->hasClock()) {
            bar->setTime(now);
        }
        if (output.popup.scene) {
            static_cast<desktop::CalendarPopup&>(output.popup.scene->node()).setToday(desktop::localDate(now));
        }
    }
    auto timer = loop_.after(ceil<core::MonoDuration>(desktop::untilClockBoundary(now, *clockSeconds_)),
                             [this] { tick(); });
    if (!timer) {
        stop(timer.error());
        return;
    }
    clock_ = std::move(*timer);
    schedule();
}

void Shell::dispatch(View& view, const wayland::InputEvent& event, desktop::Bar* bar) {
    using Kind = wayland::InputEvent::Kind;
    const LogicalPoint position{static_cast<float>(event.x), static_cast<float>(event.y)};
    auto& scene = *view.scene;
    const bool activeBar = keyboardBar_ && &keyboardBar_->bar == &view;
    switch (event.kind) {
    case Kind::PointerEnter:
        scene.dispatch(PointerEnter{position});
        break;
    case Kind::PointerLeave:
        scene.dispatch(PointerLeave{});
        break;
    case Kind::Motion:
        scene.dispatch(PointerMotion{position});
        break;
    case Kind::Button:
        if (event.code == BTN_LEFT) {
            press_ = event.pressed ? &event : nullptr;
            if (!(press_ && bar && bar->pressClock(position))) {
                scene.dispatch(PointerButton{PointerButtonKind::Primary, event.pressed});
            }
            press_ = nullptr;
        }
        break;
    case Kind::Axis:
        // Desktop rows scroll horizontally, including with a vertical wheel.
        scene.dispatch(PointerAxis{{static_cast<float>(event.value), 0}});
        break;
    case Kind::KeyboardEnter:
        if (activeBar) {
            barKeyboardEntered_ = true;
        }
        if (!bar || activeBar) {
            scene.focus(scene.node().id());
        }
        break;
    case Kind::KeyboardLeave:
        if (activeBar && barKeyboardEntered_) {
            leaveBarKeyboard();
        } else if (!bar) {
            scene.focus({});
        }
        break;
    case Kind::Key:
        if (activeBar && barKeyboardEntered_) {
            handleBarKey(scene, event);
        } else if (!bar) {
            scene.dispatch(KeyEvent{event.keysym, event.text, {}, event.pressed, event.repeated});
        }
        break;
    default:
        break;
    }
    if (scene.needsFrame()) {
        schedule();
    }
}

void Shell::handleBarKey(SceneRoot& scene, const wayland::InputEvent& event) {
    constexpr std::uint32_t escape = 0xff1b;
    if (event.pressed && (event.keysym == escape || (event.keysym == 0 && event.code == KEY_ESC))) {
        leaveBarKeyboard();
        return;
    }
    const auto symbol = static_cast<KeySymbol>(event.keysym);
    const bool activationKey = event.pressed && !event.repeated &&
        (symbol == KeySymbol::Enter || symbol == KeySymbol::KeypadEnter || symbol == KeySymbol::Space);
    const bool handled = scene.dispatch(KeyEvent{event.keysym, event.text, {}, event.pressed, event.repeated});
    if (activationKey && handled) {
        leaveBarKeyboard();
    } else if (!event.repeated) {
        barKeyboardReceivedKey_ = true;
        barKeyboardDeadline_ = core::monoNow() + barKeyboardIdle;
        if (auto armed = armBarKeyboardTimeout(); !armed) {
            leaveBarKeyboard();
            log(ModuleId::Platform, armed.error().code);
        }
    }
}

void Shell::handleInputs(std::span<const wayland::InputEvent> events) {
    for (const auto& event : events) {
        if (keyboardBar_ && event.kind == wayland::InputEvent::Kind::Button && event.pressed) {
            const auto& surface = *keyboardBar_->bar.surface;
            const auto size = surface.current().logical;
            if (event.surface != surface.id() || event.x < 0 || event.y < 0 ||
                event.x >= size.width || event.y >= size.height) {
                leaveBarKeyboard();
            }
        }
        for (auto& output : outputs_) {
            if (output.bar.surface && output.bar.surface->id() == event.surface) {
                dispatch(output.bar, event, output.barNode());
            } else if (output.dockTrigger.surface && output.dockTrigger.surface->id() == event.surface) {
                dockPointer(output, event, true);
            } else if (output.dock.surface && output.dock.surface->id() == event.surface) {
                dockPointer(output, event, false);
                dispatch(output.dock, event, nullptr);
            } else if (output.toast.surface && output.toast.surface->id() == event.surface) {
                dispatch(output.toast, event, nullptr);
            } else if (output.notificationCenter.surface && output.notificationCenter.surface->id() == event.surface) {
                dispatchNotificationCenter(output.notificationCenter, event);
            } else if (output.launcher.surface && output.launcher.surface->id() == event.surface) {
                handleLauncherInput(output, event);
            } else if (output.studio.surface && output.studio.surface->id() == event.surface) {
                handleStudioInput(output, event);
            } else if (output.settings.surface && output.settings.surface->id() == event.surface) {
                handleSettingsInput(output, event);
            } else if (output.gallery.surface && output.gallery.surface->id() == event.surface) {
                dispatch(output.gallery, event, nullptr);
            } else if (output.popup.surface && !output.closePopup && output.popup.surface->id() == event.surface) {
                dispatch(output.popup, event, nullptr);
            } else if (output.controlCenter.surface && !closeControlCenter_ &&
                       output.controlCenter.surface->id() == event.surface) {
                handleControlInput(output.controlCenter, event);
            } else if (output.volumeOsd.surface && output.volumeOsd.surface->id() == event.surface &&
                       event.kind == wayland::InputEvent::Kind::KeyboardEnter) {
                ++osdKeyboardEnters_;
            }
        }
    }
}

void Shell::intent(Output& output, desktop::Intent message) {
    std::visit([&](auto value) {
        using T = decltype(value);
        if constexpr (std::is_same_v<T, desktop::ToggleCalendar>) {
            togglePopup(output);
        } else if constexpr (std::is_same_v<T, desktop::CloseCalendar>) {
            output.closePopup = true;
            schedule();
        } else if constexpr (std::is_same_v<T, desktop::ToggleControlCenter>) {
            if (auto toggled = toggleControlCenter(&output); !toggled) {
                log(ModuleId::Desktop, toggled.error().code);
            }
        } else if constexpr (std::is_same_v<T, desktop::ToggleNotifications>) {
            if (auto opened = toggleNotifications(output); !opened) log(ModuleId::Desktop, opened.error().code);
        } else if (compositor_ && snapshot_) {
            const auto sent = compositor_->execute(value, [this](Result<void> result) {
                if (!result) {
                    log(ModuleId::Niri, result.error().code);
                }
            });
            if (!sent) {
                log(ModuleId::Niri, sent.error().code);
            }
        }
    }, std::move(message));
}

void Shell::togglePopup(Output& output) {
    if (output.popup.surface) {
        output.closePopup = true;
        schedule();
        return;
    }
    if (!press_) {
        return;
    }
    // A grab must use the parent button press while its implicit grab is active.
    auto& bar = static_cast<wayland::LayerSurface&>(*output.bar.surface);
    const auto bounds = static_cast<desktop::Bar&>(output.bar.scene->node()).clockBounds();
    const auto size = bar.current().logical;
    if (size.width <= 0 || size.height <= 0 || bounds.width <= 0 || bounds.height <= 0) {
        return;
    }
    const auto x = std::clamp(static_cast<int>(bounds.x), 0, size.width - 1);
    const auto y = std::clamp(static_cast<int>(bounds.y), 0, size.height - 1);
    auto popup = bar.createPopup({.anchorX = x, .anchorY = y,
        .anchorSize = {std::clamp(static_cast<int>(bounds.width), 1, size.width - x),
                       std::clamp(static_cast<int>(bounds.height), 1, size.height - y)},
        .size = {336, 284}, .seat = press_->seat, .serial = press_->serial});
    if (!popup) {
        log(ModuleId::Wayland, popup.error().code);
        return;
    }
    auto node = std::make_unique<desktop::CalendarPopup>(shaper_, style_, [this, &output](auto message) {
        intent(output, std::move(message));
    }, desktop::localDate(WallClock::now()));
    output.popup.surface = std::move(*popup);
    output.popup.scene = std::make_unique<SceneRoot>(std::move(node));
    style_.apply(*output.popup.scene, reducedMotion());
    output.popup.scene->focus(output.popup.scene->node().id());
    if (auto watched = observe(*output.popup.surface, output.popup.changes); !watched) {
        log(ModuleId::Wayland, watched.error().code);
        output.closePopup = true;
        schedule();
    }
}

// T6b layer surfaces and service demand
Output* Shell::activeDesktopOutput() {
    const auto usable = [](const auto& output) {
        const auto* surface = output.background.surface.get();
        return surface && surface->current().configured && !surface->current().closed;
    };
    const auto found = std::ranges::find_if(outputs_, [&](const auto& output) {
        return usable(output) && snapshot_ && snapshot_->focusedOutput == output.identity.name;
    });
    if (found != outputs_.end()) return &*found;
    const auto mapped = std::ranges::find_if(outputs_, [&](const auto& output) {
        return usable(output) && output.bar.mapped();
    });
    if (mapped != outputs_.end()) return &*mapped;
    const auto fallback = std::ranges::find_if(outputs_, usable);
    return fallback != outputs_.end() ? &*fallback : nullptr;
}

Result<bool> Shell::toggleControlCenter(Output* output) {
    const auto current = std::ranges::find_if(outputs_, [](const auto& item) { return item.controlCenter.surface != nullptr; });
    if (current != outputs_.end()) {
        const bool wasOpen = !std::exchange(closeControlCenter_, false) && !current->controlCenter.surface->current().closed;
        detach(current->controlCenter);
        schedule();
        if (wasOpen) return false;
    }
    if (!output || !output->background.surface || !output->background.surface->current().configured ||
        output->background.surface->current().closed) {
        return fail(ErrorCode::CC_001, "No usable output for Control Center");
    }
    if (!centerBudget_.tryConsume(core::monoNow())) {
        return fail(ErrorCode::IPC_002, "Control Center rate limit exceeded");
    }
    using wayland::Edge;
    const auto& bar = output->layout.bar;
    const bool top = barEdge(bar.position) == config::Edge::Top;
    const auto available = output->background.surface->current().logical;
    const auto inset = bar.enabled ? static_cast<int>(bar.height) : 0;
    const auto margin = 8 + (bar.reserveSpace ? 0 : inset);
    std::array<std::int32_t, 4> margins{0, 8, 0, 0};
    margins[top ? 0 : 2] = margin;
    auto created = display_->createLayer({
        .output = output->identity.id, .layer = wayland::Layer::Overlay,
        .anchors = (top ? Edge::Top : Edge::Bottom) | Edge::Right,
        .requestedSize = {std::clamp(available.width - 16, 1, 352),
                          std::clamp(available.height - inset - 16, 1, 520)},
        .margins = margins, .exclusiveZone = 0, .exclusiveEdge = {},
        .keyboard = wayland::KeyboardMode::OnDemand, .roleNamespace = "jgt-control-center",
    });
    if (!created) return std::unexpected(created.error());

    View view;
    view.surface = std::move(*created);
    auto node = std::make_unique<desktop::ControlCenter>(shaper_, style_, [this](auto action) {
        desktopServices_.dispatch(action);
    });
    view.scene = std::make_unique<SceneRoot>(std::move(node));
    style_.apply(*view.scene, reducedMotion());
    if (auto observed = observe(*view.surface, view.changes); !observed) return std::unexpected(observed.error());
    leaveBarKeyboard();
    output->controlCenter = std::move(view);
    closeControlCenter_ = false;
    schedule();
    return true;
}

void Shell::handleControlInput(View& view, const wayland::InputEvent& event) {
    using Kind = wayland::InputEvent::Kind;
    if (event.kind == Kind::KeyboardEnter || event.kind == Kind::KeyboardLeave) {
        view.keyboardEntered = event.kind == Kind::KeyboardEnter;
    }
    if (event.kind == Kind::Key && event.pressed && (event.keysym == 0xff1b || event.code == KEY_ESC)) {
        closeControlCenter_ = true;
        schedule();
        return;
    }
    auto& center = static_cast<desktop::ControlCenter&>(view.scene->node());
    if (event.kind == Kind::Axis) {
        center.scroll(static_cast<float>(event.value));
        schedule();
        return;
    }
    dispatch(view, event, nullptr);
    if (event.kind == Kind::Key && event.pressed) center.revealFocus(view.scene->focused());
}

void Shell::closeVolumeOsd() {
    osdTimer_.cancel();
    for (auto& output : outputs_) detach(output.volumeOsd);
}

void Shell::showVolumeOsd(Output& output, const desktop::SinkLevel& level) {
    using wayland::Edge;
    if (!output.volumeOsd.surface) {
        closeVolumeOsd();
        const auto& bar = output.layout.bar;
        const bool top = barEdge(bar.position) == config::Edge::Top;
        const auto inset = bar.enabled && !bar.reserveSpace ? static_cast<int>(bar.height) : 0;
        std::array<std::int32_t, 4> margins{};
        margins[top ? 0 : 2] = 18 + inset;
        auto created = display_->createLayer({
            .output = output.identity.id, .layer = wayland::Layer::Overlay,
            .anchors = top ? static_cast<std::uint32_t>(Edge::Top) : static_cast<std::uint32_t>(Edge::Bottom),
            .requestedSize = {180, 44}, .margins = margins, .exclusiveZone = 0, .exclusiveEdge = {},
            .keyboard = wayland::KeyboardMode::None, .roleNamespace = "jgt-volume-osd",
            .acceptsPointerInput = false,
        });
        if (!created) return log(ModuleId::Desktop, created.error().code);
        View view;
        view.surface = std::move(*created);
        view.scene = std::make_unique<SceneRoot>(std::make_unique<desktop::VolumeOsd>(shaper_, style_));
        style_.apply(*view.scene, reducedMotion());
        if (auto observed = observe(*view.surface, view.changes); !observed) {
            return log(ModuleId::Desktop, observed.error().code);
        }
        output.volumeOsd = std::move(view);
    }
    static_cast<desktop::VolumeOsd&>(output.volumeOsd.scene->node()).update(level);
    auto timer = loop_.after(milliseconds(1500), [this] {
        hideOsd_ = true;
        schedule();
    });
    if (timer) osdTimer_ = std::move(*timer);
    else {
        closeVolumeOsd();
        log(ModuleId::Desktop, timer.error().code);
    }
}

void Shell::updateDesktopControls() {
    bool center = false;
    bool audio = false;
    bool media = false;
    for (auto& output : outputs_) {
        if (closeControlCenter_ || (output.controlCenter.surface && output.controlCenter.surface->current().closed)) {
            detach(output.controlCenter);
        }
        if (output.volumeOsd.surface && output.volumeOsd.surface->current().closed) {
            detach(output.volumeOsd);
        }
        center |= output.controlCenter.surface != nullptr;
        if (output.layout.bar.enabled && output.bar.surface && !output.bar.surface->current().closed) {
            audio |= std::ranges::contains(output.layout.bar.widgetOrder, config::BarWidget::Audio);
            media |= std::ranges::contains(output.layout.bar.widgetOrder, config::BarWidget::Media);
        }
    }
    closeControlCenter_ = false;
    desktopServices_.update(center, audio, media);
    const auto snapshots = desktopServices_.snapshots();
    const auto level = desktop::defaultSink(snapshots.audio);
    if (std::exchange(hideOsd_, false) || !level) closeVolumeOsd();
    if (level && lastSink_ && level->id == lastSink_->id && *level != *lastSink_) {
        if (auto* focused = activeDesktopOutput()) showVolumeOsd(*focused, *level);
    }
    lastSink_ = level;
    for (auto& output : outputs_) {
        if (auto* bar = output.barNode()) bar->updateControls(snapshots);
        if (output.controlCenter.scene) {
            static_cast<desktop::ControlCenter&>(output.controlCenter.scene->node()).update(
                desktop::controlRows(snapshots));
        }
    }
}

Result<void> Shell::ensureRenderer(View& view) {
    if (!renderer_) {
        const auto policy = config_.graphics.eglVendor;
        const bool first = !vendorSelection_;
        if (first) {
            vendorSelection_ = selectEglVendor(policy, display_->mainDevice());
        }
        gles::RendererOptions options{
            .shaderDiagnostic = [this](const Error& error, std::string_view detail) {
                diagnostics::LogFields fields;
                fields.shaderDiagnostic = detail;
                logger_.write({.level = diagnostics::Level::Error, .module = ModuleId::Graphics,
                    .code = error.code, .operation = diagnostics::Operation::Initialize, .fields = fields});
            }};
        if (first) {
            options.vendorLibraryFile = vendorSelection_->mesaJson;
        }
        options.partialRedraw = config_.render.partialRedraw;
        gles::VendorPinResult pinResult;
        auto created = gles::Renderer::create(*view.surface, std::move(options), &pinResult);
        if (first) {
            auto& selection = *vendorSelection_;
            if (pinResult == gles::VendorPinResult::UserOverride) {
                selection.reason = "user-environment";
                selection.mesaJson.clear();
            } else if (pinResult == gles::VendorPinResult::EnvironmentUpdateFailed) {
                selection.reason = "environment-update-failed";
                selection.mesaJson.clear();
            }
            const bool refused = policy == config::EglVendor::Mesa && selection.mesaJson.empty() &&
                selection.reason != "user-environment";
            diagnostics::LogFields fields;
            fields.vendorSelection = diagnostics::VendorSelectionFields{
                vendorPolicyName(policy), selection.driver, selection.vendor(), selection.reason};
            logger_.write({.level = refused ? diagnostics::Level::Warn : diagnostics::Level::Info,
                .module = ModuleId::Graphics,
                .code = refused ? std::optional{ErrorCode::GPU_006} : std::nullopt,
                .operation = diagnostics::Operation::Initialize, .fields = fields});
        }
        if (!created) {
            return std::unexpected(created.error());
        }
        renderer_ = std::move(*created);
        const auto info = renderer_->info();
        diagnostics::LogFields fields;
        fields.graphics = diagnostics::GraphicsFields{
            info.eglVendor, info.eglVersion, info.glVendor, info.renderer,
            info.glVersion, info.software};
        logger_.write({.level = diagnostics::Level::Info, .module = ModuleId::Graphics,
                       .code = {}, .operation = diagnostics::Operation::Initialize,
                       .fields = fields});
        if (info.software) {
            switch (config_.graphics.softwareRendering) {
            case config::SoftwareRendering::Refuse:
                return fail(ErrorCode::GPU_005, "Software rendering refused by graphics policy");
            case config::SoftwareRendering::Notify:
                lite_ = true;
                log(ModuleId::Graphics, ErrorCode::GPU_005);
                break;
            case config::SoftwareRendering::Allow:
                break;
            }
        }
        createAtlas();
        if (auto workers = ensureWorkers(); workers) {
            textures_ = std::make_unique<TextureCache>(*renderer_, *workers_, *decodeLedger_,
                TextureCache::profileBudget(workerProfile()) / (memoryReduced_ ? 2 : 1), [this] { schedule(); });
        } else {
            log(ModuleId::Desktop, workers.error().code);
        }
    }
    if (!view.target) {
        auto attached = renderer_->attach(*view.surface);
        if (!attached) {
            return std::unexpected(attached.error());
        }
        view.target = *attached;
    }
    return {};
}

void Shell::createAtlas() {
    const auto profile = lite_ ? AtlasProfile::Lite :
        config_.profile == config::Profile::Ultra ? AtlasProfile::Ultra : AtlasProfile::Balanced;
    auto budget = atlasBudget(profile);
    if (memoryReduced_) {
        budget.coverage /= 2;
        budget.color /= 2;
    }
    atlas_ = std::make_unique<GlyphAtlas>(*renderer_, budget);
}

void Shell::graphicsRecoveryLog(ErrorCode code, RecoveryResult result, diagnostics::Level level) {
    graphics_.recoveryResult = result;
    if (result != RecoveryResult::NotAttempted) {
        using core::RecoveryOutcome;
        supervision_.recordRuntime(code, recovery::Strategy::GraphicsRecreation, graphics_.recoveryAttempt,
            result == RecoveryResult::Succeeded ? RecoveryOutcome::Succeeded : RecoveryOutcome::Failed);
    }
    logger_.write({.level = level, .module = ModuleId::Graphics, .code = code,
        .operation = diagnostics::Operation::Recover, .fields = {},
        .recoveryAttempt = graphics_.recoveryAttempt, .recoveryResult = result});
}

Result<void> Shell::rebuildGraphics(View& failed, ErrorCode cause) {
    atlas_.reset();
    for (auto& output : outputs_) {
        if (output.gallery.surface) {
            output.wallpaperGallery.textures.clear();
            output.wallpaperGallery.refresh = true;
            requestThumbnails(output);
        }
    }
    if (cause == ErrorCode::GPU_003) {
        if (textures_) {
            textures_->invalidate();
        }
        auto rebuilt = renderer_->rebuild();
        if (rebuilt) {
            createAtlas();
        }
        return rebuilt;
    }

    // A swap can fail without losing the context. Recreate the renderer and its
    // EGL targets through the normal attach path while preserving Wayland surfaces.
    textureTick_.cancel();
    textures_.reset();
    for (auto& output : outputs_) {
        for (auto* view : output.renderViews()) {
            view->target.reset();
        }
    }
    renderer_.reset();
    return ensureRenderer(failed);
}

void Shell::handleRenderFailure(View& failed, Error error) {
    if (error.code != ErrorCode::GPU_003 && error.code != ErrorCode::GPU_007) {
        stop(error);
        return;
    }

    const bool exhausted = graphics_.recoveryResult == RecoveryResult::Succeeded;
    graphics_.reason = error.code;
    graphics_.cause = core::HealthCause::Failure;
    configHealthyTimer_.cancel();
    if (renderer_ && graphics_.recoveryAttempt == 0) {
        graphics_.state = HealthState::Recovering;
        ++graphics_.recoveryAttempt;
        graphicsRecoveryLog(error.code, RecoveryResult::NotAttempted, diagnostics::Level::Error);
        if (auto rebuilt = rebuildGraphics(failed, error.code); rebuilt) {
            for (auto& output : outputs_) {
                for (auto* view : output.renderViews()) {
                    if (view->scene) {
                        view->scene->redraw();
                        view->surface->requestRedraw();
                    }
                }
            }
            schedule();
            return;
        }
    }
    graphics_.state = HealthState::Failed;
    if (exhausted || graphics_.recoveryAttempt == 0) {
        log(ModuleId::Graphics, ErrorCode::RECOVERY_001);
        log(ModuleId::Graphics, error.code);
        supervision_.recordRuntime(ErrorCode::RECOVERY_001, recovery::Strategy::GraphicsRecreation,
            graphics_.recoveryAttempt, core::RecoveryOutcome::Deferred);
    } else {
        graphicsRecoveryLog(error.code, RecoveryResult::Failed, diagnostics::Level::Error);
    }
    stop(error);
}

void Shell::graphicsPresented() {
    if (graphics_.state == HealthState::Recovering) {
        graphicsRecoveryLog(*graphics_.reason, RecoveryResult::Succeeded, diagnostics::Level::Info);
    } else if (graphics_.state != HealthState::Starting) {
        return;
    }
    const bool software = renderer_->info().software &&
        config_.graphics.softwareRendering == config::SoftwareRendering::Notify;
    graphics_.state = software ? HealthState::Degraded : HealthState::Ready;
    graphics_.cause = software ? core::HealthCause::OptionalUnavailable : core::HealthCause::None;
    if (software) {
        graphics_.reason = ErrorCode::GPU_005;
    } else if (graphics_.recoveryAttempt == 0) {
        graphics_.reason.reset();
    }
}

Result<void> Shell::render(View& view) {
    if (!view.surface || view.surface->current().closed) {
        return {};
    }
    auto& surface = *view.surface;
    const auto& state = surface.current();
    if (options_.stats) {
        stats_.recordPresentation(view, state);
    }
    if (state.configureSerial) {
        if (auto accepted = surface.acceptConfigure(*state.configureSerial); !accepted) {
            return accepted;
        }
    }
    if (!state.configured) {
        return {};
    }
    auto& scene = *view.scene;
    if (view.generation != state.generation) {
        view.generation = state.generation;
        scene.redraw();
    }
    if (!scene.needsFrame()) {
        if (options_.stats) {
            ++stats_.framesSkippedIdle;
        }
        return {};
    }
    surface.requestRedraw();
    if (!surface.canSubmit()) {
        return {};
    }
    if (auto initialized = ensureRenderer(view); !initialized) {
        return initialized;
    }

    const auto now = core::monoNow();
    const LogicalSize logical{static_cast<float>(state.logical.width), static_cast<float>(state.logical.height)};
    const Scale scale{static_cast<float>(state.pixels.width) / logical.width,
                      static_cast<float>(state.pixels.height) / logical.height};
    scene.update(now);
    scene.layout(logical, scale);
    const auto damage = scene.damage();
    const auto damageHint = !damageOverlay_ && config_.render.partialRedraw && damage
        ? std::span<const LogicalRect>(&*damage, 1) : std::span<const LogicalRect>{};
    const auto cpuStart = (options_.stats || options_.inspect) ? threadCpuTime() : std::nullopt;
    auto frame = renderer_->beginFrame(*view.target, {{state.pixels.width, state.pixels.height},
        scale, damageHint, {}, state.generation, now});
    if (!frame) {
        return std::unexpected(frame.error());
    }
    const auto draw = [&]() -> Result<void> {
        if (auto glyphs = atlas_->beginFrame(); !glyphs) {
            return glyphs;
        }
        DrawList list;
        auto emitted = scene.emit(list, atlas_.get(), textures_.get());
        if (!emitted) {
            return emitted;
        }
        if (damageOverlay_ && damage) {
            list.emplace_back(FillRect{*damage, Color::fromStraight(1.0F, 0.2F, 0.1F, 0.35F)});
        }
        return renderer_->draw(*frame, list);
    }();
    if (!draw) {
        atlas_->endFrame();
        renderer_->abandon(std::move(*frame));
        if (textures_) {
            textures_->endFrame();
        }
        return draw;
    }
    const auto shown = renderer_->present(std::move(*frame));
    const auto cpuEnd = cpuStart ? threadCpuTime() : std::nullopt;
    atlas_->endFrame();
    if (textures_) {
        textures_->endFrame();
    }
    if (!shown) {
        auto error = shown.error();
        if (error.code == ErrorCode::GPU_001 || error.code == ErrorCode::GPU_003) {
            surface.cancelPresentation();
            if (error.code == ErrorCode::GPU_001) {
                error.code = ErrorCode::GPU_007;
            }
        }
        return std::unexpected(error);
    }
    if (cpuStart && cpuEnd) {
        stats_.frameCpu.add(duration<double, std::micro>(*cpuEnd - *cpuStart).count());
    }
    const auto counters = renderer_->stats();
    stats_.drawCalls += counters.drawCalls;
    stats_.fullFrames = counters.fullFrames;
    stats_.partialFrames = counters.partialFrames;
    stats_.lastRepairedAreaFraction = counters.lastRepairedAreaFraction;
    stats_.textureBytes = counters.textureBytes;
    ++stats_.framesRendered;
    view.submitted = true;
    graphicsPresented();
    return {};
}

os::WorkerProfile Shell::workerProfile() const noexcept {
    return lite_ ? os::WorkerProfile::Lite :
        config_.profile == config::Profile::Ultra ? os::WorkerProfile::Ultra : os::WorkerProfile::Balanced;
}

Result<void> Shell::ensureWorkers() {
    const auto profile = workerProfile();
    if (!decodeLedger_) {
        const auto graphics = profile == os::WorkerProfile::Lite ? core::GraphicsProfile::Lite :
            profile == os::WorkerProfile::Ultra ? core::GraphicsProfile::Ultra : core::GraphicsProfile::Balanced;
        auto policy = surfacePolicy_.evaluate({}, {.graphics = graphics, .energy = {}});
        if (!policy) return std::unexpected(policy.error());
        decodeLedger_.emplace(policy->limits.decodeBytes);
    }
    if (!workers_) {
        auto pool = os::WorkerPool::create(loop_, profile, *decodeLedger_, options_.inspect);
        if (!pool) {
            return std::unexpected(pool.error());
        }
        workers_ = std::move(*pool);
    }
    return {};
}

void Shell::wallpaperOutcome(Background& background, core::RecoveryOutcome result) {
    background.fallbackPending = false;
    background.health.state = core::LifecycleState::Degraded;
    background.health.recovery = result;
    supervision_.recordRuntime(*background.health.reason, recovery::Strategy::WallpaperFallback,
        background.health.recoveryAttempt, result, recovery::Detail::SolidColor);
}

void Shell::requestImage(Output& output, std::uint64_t generation, WallpaperGeometry geometry, Color color) {
    auto& background = output.background;
    auto& gallery = output.wallpaperGallery;
    background.requestedGeometry = geometry;
    if (auto workers = ensureWorkers(); !workers) {
        if (gallery.pending) {
            gallery.pending.reset();
            gallery.failed = true;
            background.requestedGeometry.reset();
        }
        log(ModuleId::Desktop, workers.error().code);
        return;
    }
    noteMemoryBurst();
    const auto candidate = gallery.pending ? gallery.pending : gallery.selected;
    const auto stamp = std::max(generation, gallery.decodeSequence + 1);
    gallery.decodeSequence = stamp;
    auto request = workers_->submit<ReservedImage>({{background.surface->id(), 0}, stamp},
        core::deadlineAfter(seconds(3)), os::JobPriority::Interactive, 0,
        [path = output.layout.wallpaper.path, directory = output.layout.wallpaper.directory,
         candidate, size = geometry.pixels, backgroundColor = argb(color),
         ledger = *decodeLedger_](os::CancellationToken token) -> Result<ReservedImage> {
            if (candidate) {
                auto source = desktop::openWallpaper(*directory, *candidate);
                if (!source) return std::unexpected(source.error());
                return decodeWallpaper(std::move(*source), size, backgroundColor, ledger, token);
            }
            return decodeWallpaper(std::filesystem::path(*path), size, backgroundColor, ledger, token);
        }, [this, &output, geometry, candidate](Result<ReservedImage> pixels) {
            auto& target = output.background;
            target.decode.cancel();
            noteMemoryBurst();
            const auto& state = target.surface->current();
            schedule();
            if (state.closed) return;
            if (WallpaperGeometry(state) != geometry) {
                target.requestedGeometry.reset();
                if (pixels) return;
            }
            if (pixels) {
                target.image = std::move(*pixels);
                return;
            }
            const auto code = pixels.error().code;
            auto& currentGallery = output.wallpaperGallery;
            if (currentGallery.pending) {
                currentGallery.pending.reset();
                currentGallery.failed = true;
                target.requestedGeometry.reset();
            }
            if (code == ErrorCode::IMG_001 || code == ErrorCode::IMG_002) {
                target.rejected = true;
                if (candidate) currentGallery.rejected.insert(*candidate);
                else if (std::ranges::find(rejectedWallpapers_, output.layout.wallpaper,
                    &decltype(rejectedWallpapers_)::value_type::first) == rejectedWallpapers_.end()) {
                    rejectedWallpapers_.emplace_back(output.layout.wallpaper, code);
                }
                target.fallbackPending = true;
                target.health = {.state = core::LifecycleState::Recovering, .reason = code,
                    .operation = core::LifecycleOperation::Run, .recoveryAttempt = 1,
                    .recovery = core::RecoveryOutcome::Deferred, .cause = core::HealthCause::Failure};
            }
            if (code == ErrorCode::RES_002 || code == ErrorCode::CORE_003) optionalMemoryRefused();
            log(ModuleId::Desktop, code);
        });
    if (request) {
        background.decode = std::move(*request);
    } else {
        if (gallery.pending) {
            gallery.pending.reset();
            gallery.failed = true;
            background.requestedGeometry.reset();
        }
        log(ModuleId::Desktop, request.error().code);
    }
}

void Shell::retryBlankWallpapers() {
    bool retry = false;
    for (auto& output : outputs_) {
        auto& background = output.background;
        if (background.budgetBlocked && !background.buffer && background.settledGeneration != 0) {
            background.settledGeneration = 0;
            retry = true;
        }
    }
    if (retry) {
        schedule();
    }
}

Result<void> Shell::wallpaper(Output& output) {
    auto& background = output.background;
    auto& surface = *background.surface;
    const auto& state = surface.current();
    auto& gallery = output.wallpaperGallery;
    if (state.closed || (!background.fallbackPending && !gallery.pending && background.settledGeneration == state.generation &&
                         (background.buffer || background.budgetBlocked))) {
        return {};
    }
    const WallpaperGeometry geometry(state);
    if (!background.fallbackPending && !gallery.pending && background.buffer && background.committedGeometry == geometry) {
        if (auto committed = surface.commitRetainedShm(state.generation); !committed) {
            return committed;
        }
        background.decode.cancel();
        background.image.reset();
        background.requestedGeometry.reset();
        background.settledGeneration = state.generation;
        return {};
    }
    if (state.configureSerial) {
        if (auto accepted = surface.acceptConfigure(*state.configureSerial); !accepted) {
            return accepted;
        }
    }
    if (!state.configured) {
        return {};
    }
    if (!decodeLedger_) {
        // A wallpaper-only shell never initializes EGL. For other layouts, wait
        // for EGL to resolve the graphics profile before reserving memory.
        if (std::ranges::any_of(outputs_, [](const auto& item) { return item.primaryView().surface != nullptr; })) {
            return {};
        }
        if (auto workers = ensureWorkers(); !workers) {
            log(ModuleId::Desktop, workers.error().code);
            if (!decodeLedger_) return std::unexpected(workers.error());
        }
    }

    const auto& settings = output.layout.wallpaper;
    const auto color = desktop::parseColor(settings.color).value_or(style_.color("background"));
    if ((gallery.pending || (!background.rejected && (settings.path || gallery.selected))) && !options_.safeMode) {
        if (background.requestedGeometry != geometry) {
            background.decode.cancel();
            background.image.reset();
            const bool selecting = gallery.pending.has_value();
            requestImage(output, state.generation, geometry, color);
            if (selecting && !gallery.pending) {
                schedule();
                return {};
            }
        }
        if (background.decode) {
            return {};
        }
    }

    surface.requestRedraw();
    if (!surface.canSubmit()) {
        return {};
    }
    const auto caps = display_->capabilities().snapshot().value;
    const auto solidSize = caps && caps->viewporter ? wayland::Size{1, 1} : state.pixels;
    auto buffer = display_->createShm(background.image ? state.pixels : solidSize, &*decodeLedger_);
    if (!buffer && buffer.error().code == ErrorCode::RES_002 && background.image) {
        optionalMemoryRefused();
        if (gallery.pending) {
            gallery.pending.reset();
            gallery.failed = true;
        }
        log(ModuleId::Desktop, buffer.error().code);
        background.image.reset();
        if (background.buffer && background.buffer->size() == state.pixels) {
            background.requestedGeometry.reset();
            background.settledGeneration = state.generation;
            return {};
        }
        buffer = display_->createShm(solidSize, &*decodeLedger_);
    }
    if (!buffer) {
        if (background.fallbackPending) wallpaperOutcome(background, core::RecoveryOutcome::Failed);
        if (buffer.error().code == ErrorCode::RES_002) {
            optionalMemoryRefused();
            log(ModuleId::Desktop, buffer.error().code);
            // Keep the previous backdrop if even the solid fill exceeds the budget.
            background.budgetBlocked = !background.buffer;
            background.requestedGeometry.reset();
            background.settledGeneration = state.generation;
            return {};
        }
        return std::unexpected(buffer.error());
    }
    auto pixels = (*buffer)->writablePixels();
    if (!background.image) {
        std::ranges::fill(std::span(reinterpret_cast<std::uint32_t*>(pixels.data()), pixels.size() / 4), argb(color));
    } else {
        if (pixels.size() != background.image->image.pixels.size()) std::abort();
        std::memcpy(pixels.data(), background.image->image.pixels.data(), pixels.size());
    }
    (*buffer)->onRelease([this]() noexcept { ++stats_.wallpaperBufferReleased; });
    if (auto committed = surface.commitShm(**buffer, state.generation); !committed) {
        if (background.fallbackPending) wallpaperOutcome(background, core::RecoveryOutcome::Failed);
        return committed;
    }
    if (background.fallbackPending) wallpaperOutcome(background, core::RecoveryOutcome::Succeeded);
    if (background.image) {
        background.rejected = false;
        background.health = {.state = core::LifecycleState::Ready, .reason = {}};
    }
    if (gallery.pending && background.image) {
        gallery.selected = std::exchange(gallery.pending, {});
        ++gallery.id;
    }
    const bool rebuilt = background.committedGeometry.has_value();
    background.buffer = std::move(*buffer);
    background.committedGeometry = geometry;
    background.image.reset();
    background.requestedGeometry.reset();
    background.budgetBlocked = false;
    background.settledGeneration = state.generation;
    if (rebuilt) {
        ++stats_.wallpaperRebuilds;
        retryBlankWallpapers();
    }
    ++stats_.framesRendered;
    return {};
}

void Shell::optionalMemoryRefused() {
    if (!memoryReduced_ && !memoryWarning_) {
        memoryHealth_ = {.state = core::LifecycleState::Degraded, .reason = ErrorCode::MEM_003,
            .operation = core::LifecycleOperation::Run, .recoveryAttempt = 1,
            .recovery = core::RecoveryOutcome::Deferred, .cause = core::HealthCause::Failure};
    }
    const auto now = core::monoNow();
    if (now < nextMemoryRefusal_) return;
    nextMemoryRefusal_ = core::deadlineAfter(seconds(30), now);
    log(ModuleId::Core, ErrorCode::MEM_003);
    supervision_.recordRuntime(ErrorCode::MEM_003, recovery::Strategy::MemoryShedding, 1,
        core::RecoveryOutcome::Deferred);
}

void Shell::applyMemoryPolicy() {
    using core::HealthCause;
    using core::LifecycleState;
    using core::RecoveryOutcome;
    const auto& policy = surfacePolicy_.effective();
    if (std::exchange(memoryWarning_, policy.memoryWarning) != policy.memoryWarning) {
        if (memoryWarning_) {
            log(ModuleId::Core, ErrorCode::MEM_001);
            // System memory pressure is an external condition, not a shell failure.
            memoryHealth_ = {.state = LifecycleState::Degraded, .reason = ErrorCode::MEM_001,
                .operation = core::LifecycleOperation::Run, .cause = HealthCause::Dependency};
        } else if (!memoryReduced_) {
            memoryHealth_ = {.state = LifecycleState::Ready, .reason = {}};
        }
    }
    const bool reduce = policy.pressure == core::MemoryPressure::Reduce;
    if (std::exchange(memoryReduced_, reduce) == reduce) return;

    RecoveryOutcome result = RecoveryOutcome::Succeeded;
    try {
        for (auto& output : outputs_) {
            if (output.gallery.surface) requestThumbnails(output);
        }
        if (textures_) textures_->setBudget(TextureCache::profileBudget(workerProfile()) / (reduce ? 2 : 1));
        if (atlas_) createAtlas();
        restyle(false);
        if (launcher_.mode == desktop::LauncherMode::Clipboard) queryLauncher();
    } catch (const std::bad_alloc&) {
        optionalMemoryRefused();
        result = RecoveryOutcome::Failed;
    }
    const bool failed = result == RecoveryOutcome::Failed;
    const bool degraded = reduce || failed;
    // Restored health keeps the recovery outcome but no longer reports the shedding code.
    memoryHealth_ = {.state = degraded ? LifecycleState::Degraded : LifecycleState::Ready,
        .reason = degraded ? std::optional(ErrorCode::MEM_002) : std::nullopt,
        .operation = core::LifecycleOperation::Run, .recoveryAttempt = 1, .recovery = result,
        .cause = failed ? HealthCause::Failure : reduce ? HealthCause::Dependency : HealthCause::None};
    if (reduce) log(ModuleId::Core, ErrorCode::MEM_002);
    supervision_.recordRuntime(ErrorCode::MEM_002, recovery::Strategy::MemoryShedding, 1, result,
        reduce ? recovery::Detail::None : recovery::Detail::Restored);
}

void Shell::noteMemoryBurst() {
#ifdef __GLIBC__
    memoryTrim_.cancel();
    memoryTrimPending_ = true;
#endif
}

#ifdef __GLIBC__
bool Shell::memoryTrimSettled() const {
    return ready_ && !topologyChanged_ && std::ranges::all_of(outputs_, [](const auto& output) {
        const auto& background = output.background;
        const auto& state = background.surface->current();
        const auto* surface = output.primaryView().surface.get();
        return state.closed || (!background.decode && background.settledGeneration == state.generation &&
            (!surface || surface->current().frames != 0));
    });
}
#endif

void Shell::scheduleMemoryTrim() {
#ifdef __GLIBC__
    if (!memoryTrimPending_ || memoryTrim_ || !memoryTrimSettled()) {
        return;
    }
    auto timer = loop_.after(milliseconds(200), [this] {
        memoryTrim_.cancel();
        if (!memoryTrimSettled()) {
            return;
        }
        memoryTrimPending_ = false;
        stats_.mallocTrimReleased = ::malloc_trim(0) != 0;
        stats_.lastMallocTrim = core::monoNow();
        ++stats_.mallocTrimCalls;
    });
    if (timer) {
        memoryTrim_ = std::move(*timer);
    } else {
        memoryTrimPending_ = false;
        log(ModuleId::Core, timer.error().code);
    }
#endif
}

void Shell::ready() {
    if (ready_ || outputs_.empty() || !ipc_) {
        return;
    }
    ready_ = std::ranges::all_of(outputs_, [](const auto& output) {
        const auto& primary = output.primaryView();
        return (!primary.surface || primary.submitted) &&
               (output.background.settledGeneration != 0 || output.background.budgetBlocked);
    });
    if (!ready_) {
        return;
    }
    const auto caps = display_->capabilities().snapshot().value;
    stats_.startupProxy = !caps || !caps->presentation;
    for (const auto& output : outputs_) {
        for (const auto* surface : output.startupSurfaces()) {
            if (surface) {
                stats_.startupPending.push_back(surface);
            }
        }
    }
    supervision_.ready();
#ifdef JGT_FAULT_INJECTION
    if (const auto* fault = std::getenv("JGT_FAULT"); fault && std::string_view(fault) == "runtime-memory-pressure") {
        auto timer = loop_.after(seconds(1), [this] {
            (void)surfacePolicy_.sampleMemAvailable(9, 100);
            auto restore = loop_.after(seconds(3), [this] {
                (void)surfacePolicy_.sampleMemAvailable(16, 100);
            });
            if (restore) memoryFaultTimer_ = std::move(*restore);
        });
        if (timer) memoryFaultTimer_ = std::move(*timer);
    }
#endif
}

bool Shell::configHealthy() const {
    const auto wallpaperOnly = std::ranges::none_of(outputs_, [](const auto& output) {
        return output.primaryView().surface != nullptr;
    });
    return ready_ && !failure_ && !outputs_.empty() &&
        (wallpaperOnly || graphics_.state == HealthState::Ready || graphics_.state == HealthState::Degraded) &&
        std::ranges::all_of(outputs_, [](const auto& output) {
            const auto& primary = output.primaryView();
            return (!primary.surface || primary.mapped()) && output.background.buffer &&
                   !output.background.surface->current().closed;
        });
}

void Shell::scheduleConfigPromotion() {
    if (!configHealthy()) {
        configHealthyTimer_.cancel();
        return;
    }
    if (!configRevision_ || configHealthyTimer_) {
        return;
    }
    auto timer = loop_.after(seconds(10), [this] {
        configHealthyTimer_.cancel();
        if (!configHealthy()) {
            return;
        }
        const auto revision = std::exchange(configRevision_, {});
        if (auto workers = ensureWorkers(); !workers) {
            log(ModuleId::Config, workers.error().code);
            return;
        }
        auto promoted = workers_->submit<void>({{0, 0}, 1}, core::deadlineAfter(seconds(3)),
            os::JobPriority::Interactive, 0, [paths = paths_, revision](os::CancellationToken token) -> Result<void> {
                if (token.stopRequested()) {
                    return fail(ErrorCode::CONFIG_002, "Configuration promotion was cancelled");
                }
                return config::ConfigStore(paths).markLastKnownGood(revision);
            }, [this, revision](Result<void> result) {
                // Promotion owns config health only while it is Ready or reports a promotion
                // failure; a degraded load reason is never replaced.
                if (result) {
                    if (std::exchange(configPromotionDegraded_, false)) {
                        configHealth_ = {.state = core::LifecycleState::Ready, .reason = {},
                                         .operation = core::LifecycleOperation::Run};
                    }
                    return;
                }
                const auto code = result.error().code;
                log(ModuleId::Config, code);
                if (code != ErrorCode::CONFIG_002) {
                    return;
                }
                if (configPromotionDegraded_ || configHealth_.state == core::LifecycleState::Ready) {
                    configPromotionDegraded_ = true;
                    configHealth_ = {.state = core::LifecycleState::Degraded, .reason = code,
                                     .operation = core::LifecycleOperation::Run,
                                     .cause = core::HealthCause::Dependency};
                }
                if (!std::exchange(configPromotionRetried_, true)) {
                    configRevision_ = revision;
                    scheduleConfigPromotion();
                }
            });
        if (promoted) {
            configPromotion_ = std::move(*promoted);
        } else {
            log(ModuleId::Config, promoted.error().code);
        }
    });
    if (timer) {
        configHealthyTimer_ = std::move(*timer);
    } else {
        configRevision_.reset();
        log(ModuleId::Config, timer.error().code);
    }
}

void Shell::pump() {
    applyMemoryPolicy();
    logger_.drainRealtime();
    if (textures_ && !textureTick_ && textures_->hasPendingUploads()) {
        textures_->uploadFrame(mib);
        // Keep upload work bounded even when unrelated events trigger extra pumps.
        auto timer = loop_.after(milliseconds(16), [this] {
            textureTick_.cancel();
            if (textures_ && textures_->hasPendingUploads()) {
                schedule();
            }
        });
        if (!timer) {
            stop(timer.error());
            return;
        }
        textureTick_ = std::move(*timer);
    }
    if (std::exchange(topologyChanged_, false)) {
        if (auto synced = syncOutputs(); !synced) {
            stop(synced.error());
            return;
        }
    }
    for (auto& output : outputs_) {
        const auto& primary = output.primaryView();
        const auto scale = (primary.surface ? *primary.surface : *output.background.surface).current().scale120;
        const auto previous = std::exchange(output.primaryScale120, scale);
        metadataChanged_ |= previous != 0 && scale != previous;
    }
    if (std::exchange(metadataChanged_, false) && compositor_) {
        compositor_->outputsChanged();
    }
    applyTheme();
    if (std::exchange(desktopChanged_, false)) {
        if (auto updated = updateDesktop(); !updated) {
            stop(updated.error());
            return;
        }
    }

    updateDesktopControls();
    syncNotifications();
    for (auto& output : outputs_) {
        if (auto dock = syncDock(output); !dock) {
            stop(dock.error());
            return;
        }
        syncGallery(output);
        syncLauncher(output);
        syncStudio(output);
        syncSettings(output);
        if (keyboardBar_ == &output && output.bar.surface->current().closed) {
            leaveBarKeyboard();
        }
        if (output.closePopup || (output.popup.surface && output.popup.surface->current().closed)) {
            detach(output.popup);
            output.closePopup = false;
        }
        if ((output.bar.surface && output.bar.surface->current().closed) ||
            output.background.surface->current().closed) {
            // Output removal can close the role before the registry event arrives.
            continue;
        }
        if (auto bar = render(output.bar); !bar) {
            handleRenderFailure(output.bar, bar.error());
            return;
        }
        if (auto background = wallpaper(output); !background) {
            stop(background.error());
            return;
        }
        for (auto* view : {&output.dock, &output.popup, &output.controlCenter, &output.volumeOsd,
                           &output.toast, &output.notificationCenter, &output.gallery, &output.launcher,
                           &output.studio, &output.settings}) {
            if (auto result = render(*view); !result) {
                handleRenderFailure(*view, result.error());
                return;
            }
        }
    }
    ready();
    stats_.updateStartup();
    scheduleMemoryTrim();
    scheduleConfigPromotion();
    supervision_.healthy(configHealthy());
    if (options_.frameLimit && stats_.framesRendered >= *options_.frameLimit && !frameExit_) {
        auto timer = loop_.after(milliseconds(1), [this] { loop_.stop(); });
        if (!timer) {
            stop(timer.error());
            return;
        }
        frameExit_ = std::move(*timer);
    }
}

#include "desktop_panels.inc"
#include "launcher_panel.inc"
#include "studio_panel.inc"
#include "settings_panel.inc"
#include "theme_runtime.inc"

} // namespace

Result<void> run(const Options& requested) {
    const auto paths = os::XdgPaths::fromEnvironment();
    if (!paths) return std::unexpected(paths.error());

    const bool journal = diagnostics::stderrIsJournal();
    diagnostics::Logger logger({.stderrSink = !journal, .journalSink = journal, .stateFileFallback = true});
    Supervision supervision(*paths, logger, requested.safeMode, requested.inspect);
    if (supervision.mode() == recovery::Mode::Refused) return supervision.finish({});

    auto options = requested;
    options.safeMode = supervision.mode() == recovery::Mode::Safe;
    options.noExtensions |= options.safeMode;
    options.noEffects |= options.safeMode;
    const bool recovering = supervision.mode() == recovery::Mode::Recovery;

    const auto start = [&]() -> Result<void> {
#ifdef JGT_FAULT_INJECTION
        if (supervision.abortStartup()) {
            if (options.safeMode) return fail(ErrorCode::CORE_001, "Injected Safe Mode startup failure");
            std::abort();
        }
#endif
        config::ConfigSnapshot config;
        config::Revision revision;
        bool configBackup = false;
        core::HealthReport configHealth{.state = core::LifecycleState::Ready, .reason = {}};
        core::HealthReport themeHealth = configHealth;
        std::filesystem::path themeState;
        if (!options.safeMode) {
            const config::ConfigStore store(*paths);
            auto loaded = recovering ? Result<config::LoadedConfig>(store.loadLastKnownGood()) :
                options.config ? config::validateFile(*options.config) : store.load();
            if (!loaded) return std::unexpected(loaded.error());
            if (!recovering && options.config && !loaded->valid()) {
                return fail(ErrorCode::CONFIG_001, "Explicit shell config failed validation");
            }
            config = std::move(loaded->snapshot);
            configBackup = loaded->source == config::Source::LastKnownGood;
            if (!recovering && !options.config && loaded->source == config::Source::Active) {
                revision = loaded->revision;
            }
            constexpr std::array levels{diagnostics::Level::Trace, diagnostics::Level::Debug,
                diagnostics::Level::Info, diagnostics::Level::Warn, diagnostics::Level::Error};
            for (const auto& [name, level] : config.diagnostics.verbosity) {
                if (const auto module = diagnostics::moduleId(name)) {
                    logger.setVerbosity(*module, levels[static_cast<std::size_t>(level)]);
                }
            }
            for (const auto& issue : loaded->issues) {
                logger.write({.level = issue.warning ? diagnostics::Level::Warn : diagnostics::Level::Error,
                              .module = ModuleId::Config, .code = issue.code,
                              .operation = diagnostics::Operation::Read, .fields = {}});
                if (!issue.warning && !configHealth.reason) {
                    configHealth.state = core::LifecycleState::Degraded;
                    configHealth.reason = issue.code;
                    configHealth.cause = core::HealthCause::Failure;
                }
            }
            // Recovery selects an existing theme backup without creating or changing theme state.
            if (recovering) {
                themeState = paths->path(os::XdgDir::State) / "theme";
            } else if (paths->ensureDir(os::XdgDir::State)) {
                const auto directory = paths->path(os::XdgDir::State) / "theme";
                if (::mkdir(directory.c_str(), 0700) == 0 || errno == EEXIST) themeState = directory;
            }
            if (themeState.empty()) {
                logger.write({.level = diagnostics::Level::Warn, .module = ModuleId::Theme, .code = ErrorCode::THEME_001,
                              .operation = diagnostics::Operation::Write, .fields = {}});
                themeHealth = {.state = core::LifecycleState::Degraded, .reason = ErrorCode::THEME_001,
                               .cause = core::HealthCause::Dependency};
            }
        }
        if (options.safeMode) config.profile = config::Profile::Lite;
        if (options.noEffects) config.accessibility.reducedMotion = true;
        auto themes = options.safeMode ? theme::ThemeEngine{} : theme::ThemeEngine(userThemeDirectory(*paths),
            themeState, recovering ? theme::StartupPolicy::ReadOnlyBackup : theme::StartupPolicy::ActiveThenBackup);
        if (recovering) {
            const bool themeBackup = themes.startupDiagnostic().source == theme::StartupSource::LastKnownGood;
            supervision.recoverySelected(configBackup, themeBackup);
        } else if (auto themed = themes.switchTheme(config.theme); !themed) {
            revision.reset();
            themeHealth = {.state = core::LifecycleState::Degraded, .reason = themed.error().code,
                           .cause = core::HealthCause::Failure};
            logger.write({.level = diagnostics::Level::Info, .module = ModuleId::Theme, .code = themed.error().code,
                          .operation = diagnostics::Operation::Read, .fields = {}});
        }
        auto loop = os::EventLoop::create(options.inspect);
        if (!loop) return std::unexpected(loop.error());
        supervision.attach(**loop);
        auto display = wayland::Display::connect(**loop, logger, *paths);
        if (!display) return std::unexpected(display.error());
        Shell shell(options, *paths, std::move(config), revision, themes, logger, **loop, std::move(*display),
                    supervision, configHealth, themeHealth);
        auto result = shell.run();
        supervision.stopping();
        return result;
    };
    try {
        return supervision.finish(start());
    } catch (const std::exception&) {
        return supervision.finish(fail(ErrorCode::CORE_001, "Shell initialization failed"));
    }
}

} // namespace jgt::shell
