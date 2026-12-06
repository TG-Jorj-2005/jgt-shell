#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <jgt/core/module.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::recovery {

enum class Mode { Normal, Recovery, Safe, Refused };
enum class Phase { Unknown, Starting, Ready, Running, Stopped };
enum class ExitKind { Unknown, Clean, StartupFailure, Crash, Watchdog };
inline constexpr auto stableAfter = std::chrono::seconds(30);
inline constexpr auto resetAfter = std::chrono::seconds(120);

std::string_view modeName(Mode mode) noexcept;
std::string_view recoveryName(core::RecoveryOutcome result) noexcept;
std::string wallTime();

struct LastExit {
    ExitKind kind = ExitKind::Unknown;
    std::optional<int> signal;
    std::optional<int> status;
    std::string at;
};

struct StartupState {
    std::uint64_t consecutiveFailures = 0;
    Phase phase = Phase::Unknown;
    Mode mode = Mode::Normal;
    // Safe Mode selected by escalation (persisted as `safeMode`). An explicit --safe-mode start
    // runs in Safe Mode without latching it, so it lasts for that start only.
    bool safeLatched = false;
    std::string lastStart;
    std::string readyAt;
    LastExit lastExit;
};

struct CrashMarker {
    std::int64_t monotonicSeconds;
    std::int32_t monotonicNanos;
    std::int32_t signal;
};
static_assert(sizeof(CrashMarker) == 16);

Result<std::optional<CrashMarker>> readCrashMarker(int directory, std::optional<core::MonoTime> deadline = {});
Result<void> removeCrashMarker(int directory);

class CrashHandler {
public:
    // The pinned directory must outlive the handler. Install on the main thread.
    explicit CrashHandler(int directory);
    ~CrashHandler();
    CrashHandler(const CrashHandler&) = delete;
    CrashHandler& operator=(const CrashHandler&) = delete;
    bool installed() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

Result<os::UniqueFd> openStateDirectory(const std::filesystem::path&);
Result<StartupState> readStartup(int directory);
Result<void> writeStartup(int directory, const StartupState&);
StartupState beginStartup(StartupState previous, std::optional<CrashMarker> marker, bool forceSafe,
                          std::string now);
void advanceStartup(StartupState&, core::MonoDuration sinceReady, core::MonoDuration healthy) noexcept;
void finishStartup(StartupState&, bool clean, int status, std::string now);

enum class Strategy { CountStartupFailure, SelectRecovery, EnterSafeMode, RefuseStartup,
                      RecordCrash, Watchdog, AudioReconnect, NiriResync, WallpaperFallback,
                      MemoryShedding, ProviderIsolation, GraphicsRecreation };
enum class Detail { None, FatalSignal, ConfigAndThemeBackup, ConfigBackup, ThemeBackup, BuiltinDefaults, SolidColor, Applications, Calculator, Windows, Emoji, Restored };

std::string_view strategyName(Strategy strategy) noexcept;
std::string_view detailName(Detail detail) noexcept;

class RecoveryHistory {
public:
    explicit RecoveryHistory(int directory, bool inspect = false);
    struct Entry {
        std::string at;
        ErrorCode code;
        Strategy strategy;
        std::uint32_t attempt;
        core::RecoveryOutcome result;
        Detail detail;
    };
    std::vector<Entry> recent() const;
    std::size_t inspectionBytes() const;
    void record(ErrorCode, Strategy, std::uint32_t attempt, core::RecoveryOutcome, Detail = Detail::None);
    bool pending() const;
    // Call on a worker while the event loop is active. Failed writes leave the batch pending.
    Result<void> flush();

private:
    os::UniqueFd directory_;
    mutable std::mutex mutex_;
    std::mutex writer_;
    std::vector<Entry> pending_;
    std::optional<std::vector<Entry>> recent_;
};

} // namespace jgt::recovery
