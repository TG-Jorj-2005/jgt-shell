#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jgt/core/error_codes.hpp>

namespace jgt::diagnostics {

enum class Level { Trace, Debug, Info, Warn, Error, Fatal };
enum class ModuleId {
    Core, Diagnostics, Platform, Wayland, Graphics, Engine, Config, Theme, Ipc,
    Niri, Desktop, Control, Services, Extensions, Audio, Network, Bluetooth, Media,
    Notifications, Clipboard, Launcher, Wallpaper, Recovery, Supervisor, Count
};
enum class Operation { Initialize, Start, Run, Stop, Read, Write, Dispatch, Render, Recover };
enum class RecoveryResult { NotAttempted, Succeeded, Failed, Deferred };

struct GraphicsFields {
    std::string_view eglVendor;
    std::string_view eglVersion;
    std::string_view glVendor;
    std::string_view glRenderer;
    std::string_view glVersion;
    bool software = false;
};

struct VendorSelectionFields {
    std::string_view policy;
    std::string_view mainDeviceDriver;
    std::string_view vendor;
    std::string_view reason;
};

struct LogFields {
    std::optional<std::uint64_t> id;
    std::optional<std::uint64_t> count;
    std::optional<std::uint64_t> durationMicroseconds;
    std::optional<int> systemError;
    std::optional<std::string_view> appId;
    std::optional<GraphicsFields> graphics{};
    std::optional<std::string_view> shaderDiagnostic{};
    std::optional<VendorSelectionFields> vendorSelection{};
};

struct LogRecord {
    Level level = Level::Info;
    ModuleId module = ModuleId::Core;
    std::optional<ErrorCode> code;
    Operation operation = Operation::Run;
    LogFields fields;
    std::uint32_t recoveryAttempt = 0;
    RecoveryResult recoveryResult = RecoveryResult::NotAttempted;
    std::optional<std::uint64_t> opId{};
};

struct LoggerOptions {
    bool stderrSink = true;
    bool journalSink = false;
    Level minimumLevel = Level::Info;
    std::uint32_t burst = 8;
    std::chrono::milliseconds refillInterval{1000};
    bool stateFileFallback = false;
    std::chrono::milliseconds repeatWindow{10000};
    // Identical records written before aggregation holds the rest back (at least 1).
    std::uint32_t repeatThreshold = 3;
};

std::string redactHome(std::string_view text, std::string_view home);
// True when stderr is the journal stream named by JOURNAL_STREAM ("dev:inode"), as
// under a systemd unit. Only then should records go to journald, so a shell started
// from a terminal, the compositor or a test harness never writes to the user journal.
bool stderrIsJournal() noexcept;
std::optional<ModuleId> moduleId(std::string_view name) noexcept;
Level levelFor(Severity severity) noexcept;
std::uint64_t nextOperationId() noexcept;

class Logger {
public:
    static constexpr std::size_t ringCapacity = 512 * 1024;

    explicit Logger(LoggerOptions options = {});
    ~Logger();

    void setVerbosity(ModuleId module, Level minimum) noexcept;
    // Records accept only diagnostic fields. Message text comes from fixed templates.
    void write(const LogRecord& record) noexcept;
    // The only logging API allowed in real-time audio or PipeWire callbacks.
    void noteRealtime(ModuleId module, ErrorCode code) noexcept;
    // Drive on the main loop to publish callback counts and close expired windows.
    void drainRealtime() noexcept;
    void flush() noexcept;
    void shutdown() noexcept;
    std::uint64_t droppedAfterShutdown() const noexcept;
    std::vector<std::string> recent() const;
    std::size_t ringBytes() const noexcept;
    std::size_t retainedBytes() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace jgt::diagnostics
