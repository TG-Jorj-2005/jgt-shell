#include "supervision.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#ifdef JGT_FAULT_INJECTION
#include <thread>
#endif

#include <systemd/sd-daemon.h>

namespace jgt::shell {
namespace {

using namespace std::chrono;
using namespace recovery;
using core::RecoveryOutcome;
using diagnostics::ModuleId;

diagnostics::RecoveryResult logResult(RecoveryOutcome outcome) noexcept {
    switch (outcome) {
    case RecoveryOutcome::NotAttempted: return diagnostics::RecoveryResult::NotAttempted;
    case RecoveryOutcome::Succeeded: return diagnostics::RecoveryResult::Succeeded;
    case RecoveryOutcome::Failed: return diagnostics::RecoveryResult::Failed;
    case RecoveryOutcome::Deferred: return diagnostics::RecoveryResult::Deferred;
    }
    return diagnostics::RecoveryResult::NotAttempted;
}

void log(diagnostics::Logger& logger, ErrorCode code, std::uint32_t attempt = 0,
         RecoveryOutcome outcome = RecoveryOutcome::NotAttempted) {
    const auto* info = errorInfo(code);
    logger.write({.level = diagnostics::levelFor(info->severity), .module = ModuleId::Supervisor, .code = code,
                  .operation = diagnostics::Operation::Run, .fields = {}, .recoveryAttempt = attempt,
                  .recoveryResult = logResult(outcome)});
}

} // namespace

Supervision::Supervision(const os::XdgPaths& paths, diagnostics::Logger& logger, bool forceSafe, bool inspect)
    : logger_(logger) {
#ifdef JGT_FAULT_INJECTION
    if (const auto* raw = std::getenv("JGT_FAULT")) {
        const std::string_view fault(raw);
        startupAbort_ = fault == "startup-abort";
        hang_ = fault.starts_with("hang-main-loop=");
        if (hang_ || fault.starts_with("crash-after-ready=")) {
            const auto digits = fault.substr(fault.find('=') + 1);
            unsigned delay = 0;
            const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), delay);
            if (error == std::errc{} && end == digits.data() + digits.size() && delay > 0 && delay <= 60'000) {
                faultDelay_ = milliseconds(delay);
            }
        }
    }
#endif
    initialize(paths, forceSafe, inspect);
}

void Supervision::initialize(const os::XdgPaths& paths, bool forceSafe, bool inspect) {
    // An explicit Safe Mode request applies even where persistence is unavailable.
    state_ = beginStartup({}, {}, forceSafe, wallTime());
    health_.state = core::LifecycleState::Ready;
    if (!paths.ensureDir(os::XdgDir::State)) return reportStorageFailure();
    auto directory = openStateDirectory(paths.path(os::XdgDir::State));
    if (!directory) return reportStorageFailure();
    directory_ = std::move(*directory);
    auto previous = readStartup(directory_.get());
    if (!previous) return reportStorageFailure();
    // A latch or refusal read from startup.json is honoured even when the crash marker is
    // unreadable or the new state cannot be persisted: a storage fault never re-enables a
    // normal start. An unreadable marker counts as no marker; the previous phase still shows
    // an unclean exit.
    auto marker = readCrashMarker(directory_.get());
    if (!marker) reportStorageFailure();
    const auto crash = marker ? *marker : std::nullopt;
    state_ = beginStartup(*previous, crash, forceSafe, wallTime());
    if (!writeStartup(directory_.get(), state_)) return reportStorageFailure();
    stateWritable_ = true;
    history_ = std::make_shared<RecoveryHistory>(directory_.get(), inspect);

    if (state_.consecutiveFailures > previous->consecutiveFailures) {
        record(ErrorCode::SUP_001, Strategy::CountStartupFailure, RecoveryOutcome::NotAttempted);
    }
    if (crash) record(ErrorCode::SUP_005, Strategy::RecordCrash, RecoveryOutcome::Succeeded, Detail::FatalSignal);
    if (state_.mode == Mode::Safe) record(ErrorCode::SUP_003, Strategy::EnterSafeMode, RecoveryOutcome::NotAttempted);
    if (state_.mode == Mode::Refused) record(ErrorCode::SUP_004, Strategy::RefuseStartup, RecoveryOutcome::Failed);
    if (!history_->flush()) {
        reportStorageFailure();
    } else if (crash && !removeCrashMarker(directory_.get())) {
        reportStorageFailure();
    }
    crashHandler_.emplace(directory_.get());
}

void Supervision::record(ErrorCode code, Strategy strategy, RecoveryOutcome outcome, Detail detail) {
    const auto attempt = static_cast<std::uint32_t>(std::min<std::uint64_t>(state_.consecutiveFailures, UINT32_MAX));
    log(logger_, code, attempt, outcome);
    if (history_) history_->record(code, strategy, attempt, outcome, detail);
}

void Supervision::recordRuntime(ErrorCode code, Strategy strategy, std::uint32_t attempt,
                                RecoveryOutcome outcome, Detail detail) {
    if (!history_) return;
    try {
        history_->record(code, strategy, attempt, outcome, detail);
        if (onHistory_) onHistory_();
    } catch (const std::bad_alloc&) {
        reportStorageFailure();
    }
}

void Supervision::reportStorageFailure() {
    if (health_.reason == ErrorCode::SUP_007) return;
    health_ = {.state = core::LifecycleState::Degraded, .reason = ErrorCode::SUP_007,
               .operation = core::LifecycleOperation::Run, .cause = core::HealthCause::Dependency};
    log(logger_, ErrorCode::SUP_007);
}

void Supervision::recoverySelected(bool configBackup, bool themeBackup) {
    const auto detail = configBackup && themeBackup ? Detail::ConfigAndThemeBackup :
        configBackup ? Detail::ConfigBackup : themeBackup ? Detail::ThemeBackup : Detail::BuiltinDefaults;
    record(ErrorCode::SUP_002, Strategy::SelectRecovery, RecoveryOutcome::Succeeded, detail);
}

void Supervision::notify(const char* message) {
    if (std::getenv("NOTIFY_SOCKET") && sd_notify(0, message) < 0) log(logger_, ErrorCode::CORE_003);
}

void Supervision::attach(os::EventLoop& loop) {
    loop_ = &loop;
    const auto status = "STATUS=" + std::string(modeName(mode()));
    notify(status.c_str());
    std::uint64_t usec = 0;
    const auto enabled = sd_watchdog_enabled(0, &usec);
    const auto maximum = duration_cast<microseconds>(core::MonoDuration::max()).count();
    if (enabled < 0 || (enabled > 0 && (usec < 2 || usec > static_cast<std::uint64_t>(maximum)))) {
        log(logger_, ErrorCode::SUP_006);
        return;
    }
    if (enabled > 0 && std::getenv("NOTIFY_SOCKET")) {
        watchdogInterval_ = microseconds(usec / 2);
        lastHeartbeat_ = core::monoNow();
        scheduleWatchdog();
    }
}

void Supervision::scheduleWatchdog() {
    auto timer = loop_->after(watchdogInterval_, [this] {
        watchdog_.cancel();
        const auto now = core::monoNow();
        if (readySince_ && now - lastHeartbeat_ >= watchdogInterval_ * 2) {
            if (!watchdogFault_) {
                record(ErrorCode::CORE_002, Strategy::Watchdog, RecoveryOutcome::Failed);
                if (onHistory_) onHistory_();
            }
            watchdogFault_ = true;
        } else {
            watchdogFault_ = false;
        }
        lastHeartbeat_ = now;
        notify("WATCHDOG=1");
        scheduleWatchdog();
    });
    if (timer) watchdog_ = std::move(*timer);
    else log(logger_, ErrorCode::SUP_006);
}

void Supervision::save() {
    if (stateWritable_ && !writeStartup(directory_.get(), state_)) {
        stateWritable_ = false;
        reportStorageFailure();
    }
}

void Supervision::ready() {
    readySince_ = core::monoNow();
    state_.phase = Phase::Ready;
    state_.readyAt = wallTime();
    save();
    const auto status = "READY=1\nSTATUS=" + std::string(modeName(mode()));
    notify(status.c_str());
    scheduleStartupUpdate();
#ifdef JGT_FAULT_INJECTION
    if (faultDelay_ > milliseconds::zero()) {
        // Allow multiple watchdog ticks before injecting a single stall.
        auto timer = loop_->after(hang_ ? seconds(2) : faultDelay_, [this] {
            if (hang_) std::this_thread::sleep_for(faultDelay_);
            else std::abort();
        });
        if (timer) faultTimer_ = std::move(*timer);
    }
#endif
}

void Supervision::healthy(bool value) {
    if (!readySince_ || !stateWritable_ || state_.consecutiveFailures == 0) return;
    if (value == healthySince_.has_value()) return;
    if (value) healthySince_ = core::monoNow();
    else healthySince_.reset();
    scheduleStartupUpdate();
}

void Supervision::scheduleStartupUpdate() {
    startupTimer_.cancel();
    if (!stateWritable_ || !readySince_) return;
    auto due = core::MonoTime::max();
    if (state_.phase == Phase::Ready) due = *readySince_ + stableAfter;
    if (healthySince_ && state_.consecutiveFailures) due = std::min(due, *healthySince_ + resetAfter);
    if (due == core::MonoTime::max()) return;
    auto timer = loop_->at(due, [this] {
        const auto now = core::monoNow();
        const auto phase = state_.phase;
        const auto failures = state_.consecutiveFailures;
        advanceStartup(state_, now - *readySince_, healthySince_ ? now - *healthySince_ : core::MonoDuration{});
        if (state_.phase != phase || state_.consecutiveFailures != failures) save();
        scheduleStartupUpdate();
    });
    if (timer) startupTimer_ = std::move(*timer);
    else reportStorageFailure();
}

void Supervision::stopping() {
    watchdog_.cancel();
    startupTimer_.cancel();
#ifdef JGT_FAULT_INJECTION
    faultTimer_.cancel();
#endif
    if (loop_) {
        notify("STOPPING=1");
        loop_ = nullptr;
    }
}

Result<void> Supervision::finish(Result<void> result) {
    stopping();
    if (state_.mode == Mode::Refused) return fail(ErrorCode::SUP_004, "Clear Safe Mode from a TTY after repair");
    // Only an escalated Safe Mode failure latches the refusal; an explicit --safe-mode start counts as a failure.
    const bool refuse = !result && stateWritable_ && state_.mode == Mode::Safe && state_.safeLatched;
    finishStartup(state_, result.has_value(), refuse ? 78 : result ? 0 : 1, wallTime());
    save();
    if (refuse) record(ErrorCode::SUP_004, Strategy::RefuseStartup, RecoveryOutcome::Failed);
    if (history_ && !history_->flush()) reportStorageFailure();
    return refuse ? fail(ErrorCode::SUP_004, "Safe Mode failed. Clear Safe Mode from a TTY after repair") : result;
}

} // namespace jgt::shell
