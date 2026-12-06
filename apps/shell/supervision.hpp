#pragma once

#include <jgt/diagnostics/health.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/xdg.hpp>
#include <jgt/recovery/recovery.hpp>

namespace jgt::shell {

class Supervision {
public:
    Supervision(const os::XdgPaths&, diagnostics::Logger&, bool forceSafe, bool inspect);

    recovery::Mode mode() const noexcept { return state_.mode; }
    const core::HealthReport& health() const noexcept { return health_; }
    std::shared_ptr<recovery::RecoveryHistory> history() const { return history_; }
    void recordRuntime(ErrorCode, recovery::Strategy, std::uint32_t, core::RecoveryOutcome,
                       recovery::Detail = recovery::Detail::None);
    void recoverySelected(bool configBackup, bool themeBackup);
    void attach(os::EventLoop&);
    void onHistory(core::Task callback) { onHistory_ = std::move(callback); }
    void ready();
    void healthy(bool value);
    void reportHistoryFailure() { reportStorageFailure(); }
    void stopping();
    Result<void> finish(Result<void> result);
#ifdef JGT_FAULT_INJECTION
    bool abortStartup() const noexcept { return startupAbort_; }
#endif

private:
    void initialize(const os::XdgPaths&, bool forceSafe, bool inspect);
    void reportStorageFailure();
    void save();
    void notify(const char* message);
    void scheduleWatchdog();
    void scheduleStartupUpdate();
    void record(ErrorCode, recovery::Strategy, core::RecoveryOutcome,
                recovery::Detail = recovery::Detail::None);

    diagnostics::Logger& logger_;
    os::UniqueFd directory_;
    std::optional<recovery::CrashHandler> crashHandler_;
    std::shared_ptr<recovery::RecoveryHistory> history_;
    recovery::StartupState state_;
    core::HealthReport health_;
    core::Task onHistory_;
    os::EventLoop* loop_ = nullptr;
    core::TimerHandle watchdog_, startupTimer_;
    core::MonoDuration watchdogInterval_{};
    core::MonoTime lastHeartbeat_{};
    std::optional<core::MonoTime> readySince_, healthySince_;
    bool stateWritable_ = false;
    bool watchdogFault_ = false;
#ifdef JGT_FAULT_INJECTION
    core::TimerHandle faultTimer_;
    std::chrono::milliseconds faultDelay_{};
    bool startupAbort_ = false;
    bool hang_ = false;
#endif
};

} // namespace jgt::shell
