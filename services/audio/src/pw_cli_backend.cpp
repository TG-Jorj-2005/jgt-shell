#include <jgt/audio/pw_cli_backend.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>
#include <map>
#ifdef JGT_FAULT_INJECTION
#include <charconv>
#endif

#include <sys/wait.h>

#include <jgt/os/process.hpp>
#include <jgt/recovery/budget.hpp>

#include "pw_protocol.hpp"

namespace jgt::audio {
namespace {

using namespace std::chrono_literals;
using os::Process;
using core::RecoveryOutcome;
using recovery::RecoveryState;

recovery::BudgetLimits reconnectLimits() noexcept {
    recovery::BudgetLimits limits{6, 5min, 1s, 16s, 1min};
#ifdef JGT_FAULT_INJECTION
    constexpr std::string_view prefix = "audio-backoff-ms=";
    if (const auto* fault = std::getenv("JGT_FAULT"); fault && std::string_view(fault).starts_with(prefix)) {
        const auto value = std::string_view(fault).substr(prefix.size());
        unsigned delay = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), delay);
        if (error == std::errc{} && end == value.data() + value.size() && delay > 0 && delay <= 1000) {
            limits.initialBackoff = std::chrono::milliseconds(delay);
            limits.maxBackoff = limits.initialBackoff * 16;
        }
    }
#endif
    return limits;
}

auto connectionError(std::string_view message) {
    return fail(ErrorCode::AUDIO_001, message);
}

auto captureError(std::string_view message) {
    return fail(ErrorCode::AUDIO_002, message);
}

struct CaptureRun {
    std::unique_ptr<Process> process;
    NodeId target;
    std::uint64_t serial;
    std::string name;
    unsigned channels;
    AudioBackend::Frames frames;
    core::Task failed;
    std::array<std::byte, 8 * sizeof(float)> partial{};
    std::size_t partialSize = 0;

    void receive(std::span<const std::byte> bytes) {
        static_assert(sizeof(float) == 4);
        std::array<float, 4096> samples;
        auto raw = std::as_writable_bytes(std::span(samples));
        const auto frameSize = channels * sizeof(float);
        while (!bytes.empty() && process) {
            const auto used = std::min(bytes.size(), raw.size() - partialSize);
            std::memcpy(raw.data(), partial.data(), partialSize);
            std::memcpy(raw.data() + partialSize, bytes.data(), used);
            const auto total = partialSize + used;
            const auto whole = total - total % frameSize;
            partialSize = total - whole;
            std::memcpy(partial.data(), raw.data() + whole, partialSize);
            bytes = bytes.subspan(used);
            if (whole != 0) {
                frames(std::span(samples.data(), whole / sizeof(float)));
            }
        }
    }

    void stop() noexcept {
        process.reset();
        partialSize = 0;
    }
};

struct Session : std::enable_shared_from_this<Session> {
    struct Action {
        std::unique_ptr<Process> process;
        core::TimerHandle timer;
        AudioBackend::Completion done;
    };

    Session(core::EventLoop& eventLoop, const PwCliOptions& settings,
            AudioBackend::StateUpdate update, AudioBackend::Fault report, recovery::RecoveryBudget& budget)
        : loop(eventLoop), options(settings), publish(std::move(update)), fault(std::move(report)),
          recoveryBudget(budget) {}

    core::EventLoop& loop;
    PwCliOptions options;
    AudioBackend::StateUpdate publish;
    AudioBackend::Fault fault;
    recovery::RecoveryBudget& recoveryBudget;
    bool running = true;
    core::TimerHandle retry;
    std::unique_ptr<Process> monitor;
    core::TimerHandle documentTimer;
    core::MonoTime documentDeadline;
    detail::JsonDocuments documents;
    detail::PwState nodes;
    AudioState last;
    std::uint64_t nextAction = 0;
    std::map<std::uint64_t, Action> actions;
    std::weak_ptr<CaptureRun> capture;

    void stop() noexcept {
        running = false;
        retry.cancel();
        if (recoveryBudget.state() == RecoveryState::Attempting) {
            reportRecovery(ErrorCode::AUDIO_001, recoveryBudget.attempts(), RecoveryOutcome::Deferred);
            recoveryBudget.finish(false);
        }
        documentTimer.cancel();
        monitor.reset();
        actions.clear();
        if (auto active = capture.lock()) {
            active->stop();
        }
        capture.reset();
    }

    bool armDocumentDeadline(core::MonoTime start) {
        documentDeadline = core::deadlineAfter(options.documentTimeout, start);
        auto timer = loop.at(documentDeadline, [weak = weak_from_this()] {
            if (auto self = weak.lock()) {
                self->lost();
            }
        });
        if (!timer) {
            return false;
        }
        documentTimer = std::move(*timer);
        return true;
    }

    void connect() noexcept {
        const auto weak = weak_from_this();
        try {
            auto process = Process::spawn(loop, {{options.pwDump, "--monitor", "--no-colors"},
                                                options.environment},
                [weak](std::span<const std::byte> bytes) {
                    if (auto self = weak.lock()) {
                        self->receive(bytes);
                    }
                },
                [weak](Result<int>) {
                    if (auto self = weak.lock()) {
                        self->lost();
                    }
                });
            if (process) {
                monitor = std::move(*process);
                if (armDocumentDeadline(core::monoNow())) {
                    return;
                }
            }
        } catch (const std::bad_alloc&) {
        }
        lost();
    }

    void receive(std::span<const std::byte> bytes) noexcept {
        try {
            const auto received = core::monoNow();
            if (documentTimer && received >= documentDeadline) {
                lost();
                return;
            }
            bool complete = false;
            bool targetLost = false;
            const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            const auto parsed = documents.push(text, [&](std::string_view document) {
                complete = true;
                auto applied = nodes.apply(document);
                if (auto active = capture.lock(); applied && active && !targetLost) {
                    const auto* bound = nodes.node(active->target);
                    targetLost = !bound || bound->name != active->name ||
                        nodes.captureSerial(active->target) != active->serial;
                }
                return applied;
            });
            if (!parsed) {
                lost();
                return;
            }
            if (complete) {
                documentTimer.cancel();
            }
            if (documents.pending() && !documentTimer && !armDocumentDeadline(received)) {
                lost();
                return;
            }
            if (!complete) {
                return;
            }
            if (targetLost) {
                if (auto active = capture.lock()) {
                    captureFailed(active);
                }
                if (!running) {
                    return;
                }
            }
            auto snapshot = nodes.snapshot();
            if (snapshot == last) {
                return;
            }
            if (recoveryBudget.state() == RecoveryState::Attempting) {
                reportRecovery(ErrorCode::AUDIO_001, recoveryBudget.attempts(), RecoveryOutcome::Succeeded);
                recoveryBudget.finish(true);
            }
            last = snapshot;
            reportState(std::move(snapshot));
        } catch (const std::bad_alloc&) {
            lost();
        }
    }

    void reportState(AudioState value) noexcept {
        try {
            publish(std::move(value));
        } catch (...) {
        }
    }

    void reportFault(ErrorCode code, unsigned attempt) noexcept {
        try {
            if (fault) {
                fault(code, attempt);
            }
        } catch (...) {
        }
    }

    void reportRecovery(ErrorCode code, unsigned attempt, RecoveryOutcome outcome) noexcept {
        try {
            if (options.recovery) options.recovery(code, attempt, outcome);
        } catch (const std::bad_alloc&) {
        }
    }

    void exhausted() noexcept {
        recoveryBudget.exhaust(core::monoNow());
        const auto attempt = recoveryBudget.attempts();
        reportRecovery(ErrorCode::RECOVERY_001, attempt, RecoveryOutcome::Failed);
        reportRecovery(ErrorCode::AUDIO_004, attempt, RecoveryOutcome::Failed);
        reportFault(ErrorCode::AUDIO_004, attempt);
    }

    void scheduleRetry() noexcept {
        const auto now = core::monoNow();
        const auto when = recoveryBudget.schedule(now);
        if (!when) {
            exhausted();
            return;
        }
        try {
            auto timer = loop.at(*when, [weak = weak_from_this()] {
                if (auto self = weak.lock(); self && self->running) {
                    if (self->recoveryBudget.begin(core::monoNow())) {
                        self->connect();
                    } else {
                        self->exhausted();
                    }
                }
            });
            if (timer) {
                retry = std::move(*timer);
                const auto attempt = recoveryBudget.attempts() + 1;
                reportRecovery(ErrorCode::AUDIO_003, attempt, RecoveryOutcome::Deferred);
                return;
            }
        } catch (const std::bad_alloc&) {
        }
        exhausted();
    }

    void start() noexcept {
        switch (recoveryBudget.state()) {
        case RecoveryState::Exhausted:
            reportFault(ErrorCode::AUDIO_004, recoveryBudget.attempts());
            break;
        case RecoveryState::Waiting:
            scheduleRetry();
            break;
        case RecoveryState::Idle:
            if (recoveryBudget.attempts() > 0) {
                scheduleRetry();
                break;
            }
            [[fallthrough]];
        case RecoveryState::Succeeded:
            connect();
            break;
        case RecoveryState::Attempting:
            std::abort();
        }
    }

    void lost() noexcept {
        if (!running) {
            return;
        }
        documentTimer.cancel();
        monitor.reset();
        documents = detail::JsonDocuments{};
        nodes = {};
        last = {};
        auto cancelled = std::move(actions);
        auto active = capture.lock();
        capture.reset();
        if (active) {
            active->stop();
        }
        reportState({});
        if (!running) {
            return;
        }
        const auto attempt = recoveryBudget.attempts();
        if (recoveryBudget.state() == RecoveryState::Attempting) {
            reportRecovery(ErrorCode::AUDIO_001, attempt, RecoveryOutcome::Failed);
            recoveryBudget.finish(false);
        } else {
            reportRecovery(ErrorCode::AUDIO_001, 0, RecoveryOutcome::Failed);
        }
        reportFault(ErrorCode::AUDIO_001, attempt);
        scheduleRetry();
        for (auto& [id, action] : cancelled) {
            action.timer.cancel();
            action.process.reset();
        }
        if (active && running) {
            reportFault(ErrorCode::AUDIO_002, 0);
            if (running) {
                notifyCaptureFailed(active);
            }
        }
        for (auto& [id, action] : cancelled) {
            if (running) {
                complete(action.done, connectionError("PipeWire disappeared during action"));
            }
        }
    }

    static void complete(AudioBackend::Completion& done, Result<void> result) noexcept {
        try {
            done(std::move(result));
        } catch (...) {
        }
    }

    void finishAction(std::uint64_t id, Result<void> result) noexcept {
        auto action = actions.extract(id);
        if (!action.empty()) {
            action.mapped().timer.cancel();
            action.mapped().process.reset();
            complete(action.mapped().done, std::move(result));
        }
    }

    Result<void> action(NodeId node, Result<std::vector<std::string>> argv,
                        AudioBackend::Completion done) {
        if (!running || !nodes.node(node) || actions.size() >= 16 || !done) {
            return connectionError("PipeWire action unavailable or action limit reached");
        }
        if (!argv) {
            return std::unexpected(argv.error());
        }
        const auto id = ++nextAction;
        const auto weak = weak_from_this();
        const auto deadline = core::deadlineAfter(2s);
        auto process = Process::spawn(loop, {std::move(*argv), options.environment}, {},
            [weak, id](Result<int> status) {
                if (auto self = weak.lock()) {
                    if (status && WIFEXITED(*status) && WEXITSTATUS(*status) == 0) {
                        self->finishAction(id, {});
                    } else {
                        self->finishAction(id, connectionError("wpctl action failed"));
                    }
                }
            });
        if (!process) {
            return connectionError("Could not start wpctl action");
        }
        auto timer = loop.at(deadline, [weak, id] {
            if (auto self = weak.lock()) {
                self->finishAction(id, connectionError("wpctl action timed out"));
            }
        });
        if (!timer) {
            return connectionError("Could not arm wpctl deadline");
        }
        actions.emplace(id, Action{std::move(*process), std::move(*timer), std::move(done)});
        return {};
    }

    void notifyCaptureFailed(const std::shared_ptr<CaptureRun>& active) noexcept {
        try {
            if (auto callback = std::exchange(active->failed, {})) {
                callback();
            }
        } catch (...) {
        }
    }

    void captureFailed(const std::shared_ptr<CaptureRun>& active) noexcept {
        if (!active->process) {
            return;
        }
        active->stop();
        capture.reset();
        reportFault(ErrorCode::AUDIO_002, 0);
        if (running) {
            notifyCaptureFailed(active);
        }
    }

    Result<AudioBackend::CaptureHandle> startCapture(NodeId id, CaptureFormat format,
                                                     AudioBackend::Frames frames, core::Task failed) {
        const auto* node = nodes.node(id);
        const auto serial = nodes.captureSerial(id);
        if (!running || !node || !serial ||
            !capture.expired() || !frames || format.rate < 8000 || format.rate > 192000 ||
            format.channels == 0 || format.channels > 8) {
            return captureError("Invalid or unavailable capture target or format");
        }
        auto active = std::make_shared<CaptureRun>(CaptureRun{
            {}, id, *serial, node->name, format.channels, std::move(frames), std::move(failed)});
        AudioBackend::CaptureHandle handle([active]() noexcept { active->stop(); });
        const auto weak = std::weak_ptr(active);
        auto process = Process::spawn(loop, {{options.pwCat, "--record", "--raw", "--format", "f32",
            "--rate", std::to_string(format.rate), "--channels", std::to_string(format.channels),
            "--target", std::to_string(active->serial), "-P",
            "{ stream.capture.sink=true node.dont-fallback=true node.dont-reconnect=true node.dont-move=true }", "-"},
            options.environment},
            [weak](std::span<const std::byte> bytes) {
                if (auto run = weak.lock()) {
                    run->receive(bytes);
                }
            },
            [self = weak_from_this(), weak](Result<int>) {
                if (auto owner = self.lock()) {
                    if (auto run = weak.lock()) {
                        owner->captureFailed(run);
                    }
                }
            });
        if (!process) {
            return captureError("Could not start pw-cat capture");
        }
        active->process = std::move(*process);
        capture = active;
        return handle;
    }

    core::ResourceUsage resources() const noexcept {
        core::ResourceUsage usage;
        if (monitor) {
            usage.fds += monitor->fdCount();
        }
        for (const auto& [id, action] : actions) {
            usage.fds += action.process->fdCount();
        }
        const auto active = capture.lock();
        if (active && active->process) {
            usage.fds += active->process->fdCount();
        }
        return usage;
    }
};

class PwCliBackend final : public AudioBackend {
public:
    PwCliBackend(core::EventLoop& loop, PwCliOptions options)
        : loop_(loop), options_(std::move(options)) {}
    ~PwCliBackend() override { stop(); }

    Result<void> start(StateUpdate update, Fault fault) override {
        if (session_ || !update) {
            return connectionError("PipeWire backend already started or missing observer");
        }
        try {
            auto session = std::make_shared<Session>(loop_, options_, std::move(update), std::move(fault), budget_);
            session_ = session;
            session->start();
            return {};
        } catch (const std::bad_alloc&) {
            return connectionError("Could not allocate PipeWire session");
        }
    }

    void stop() noexcept override {
        if (auto session = std::exchange(session_, {})) {
            session->stop();
        }
    }

    void retryConnection() noexcept override {
        const auto session = session_;
        if (!session || manualRetryUsed_ || budget_.state() != RecoveryState::Exhausted) return;
        const auto now = core::monoNow();
        if (budget_.rearm(now)) {
            manualRetryUsed_ = true;
            session->reportFault(ErrorCode::AUDIO_001, 0);
            session->scheduleRetry();
        } else if (now >= nextCooldownReport_) {
            nextCooldownReport_ = core::deadlineAfter(30s, now);
            session->reportRecovery(ErrorCode::RECOVERY_002, budget_.attempts(), RecoveryOutcome::Deferred);
        }
    }

    Result<void> setVolume(NodeId id, float volume, Completion done) override {
        if (!session_) {
            return connectionError("PipeWire backend is stopped");
        }
        try {
            return session_->action(id, detail::volumeArgv(options_.wpctl, id, volume), std::move(done));
        } catch (const std::bad_alloc&) {
            return connectionError("Could not allocate wpctl action");
        }
    }

    Result<void> setMute(NodeId id, bool mute, Completion done) override {
        return action(id, "set-mute", mute ? "1" : "0", std::move(done));
    }

    Result<void> setDefault(NodeId id, Completion done) override {
        return action(id, "set-default", {}, std::move(done));
    }

    Result<CaptureHandle> startCapture(NodeId id, CaptureFormat format, Frames frames,
                                       core::Task failed) override {
        if (!session_) {
            return captureError("PipeWire backend is stopped");
        }
        try {
            return session_->startCapture(id, format, std::move(frames), std::move(failed));
        } catch (const std::bad_alloc&) {
            return captureError("Could not allocate PipeWire capture");
        }
    }

    core::ResourceUsage resources() const noexcept override {
        return session_ ? session_->resources() : core::ResourceUsage{};
    }

private:
    Result<void> action(NodeId id, std::string_view command, std::string_view value, Completion done) {
        if (!session_) {
            return connectionError("PipeWire backend is stopped");
        }
        try {
            return session_->action(id, detail::actionArgv(options_.wpctl, command, id, value),
                                    std::move(done));
        } catch (const std::bad_alloc&) {
            return connectionError("Could not allocate wpctl action");
        }
    }

    core::EventLoop& loop_;
    PwCliOptions options_;
    recovery::RecoveryBudget budget_{reconnectLimits()};
    core::MonoTime nextCooldownReport_{};
    bool manualRetryUsed_ = false;
    std::shared_ptr<Session> session_;
};

} // namespace

Result<std::unique_ptr<AudioBackend>> makePwCliBackend(core::EventLoop& loop, PwCliOptions options) {
    try {
        return std::make_unique<PwCliBackend>(loop, std::move(options));
    } catch (const std::bad_alloc&) {
        return connectionError("Could not allocate PipeWire backend");
    }
}

} // namespace jgt::audio
