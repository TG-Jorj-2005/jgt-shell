#include <jgt/niri/niri.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <jgt/os/unique_fd.hpp>

#include "protocol.hpp"

namespace jgt::niri {
namespace {

using namespace platform;
using core::Availability;
using core::ReadyMask;
using core::hasReady;

constexpr std::size_t readBudget = 64 * 1024;

Error transport(std::string_view message, std::optional<int> error = {}) {
    return {ErrorCode::NIRI_001, message, error};
}

struct Channel {
    explicit Channel(std::size_t cap, std::string bytes)
        : line(cap), outbound(std::move(bytes)) {}

    bool submitted() const { return sent == outbound.size(); }

    os::UniqueFd fd;
    core::WatchHandle watch;
    core::TimerHandle timer;
    protocol::LineBuffer line;
    std::string outbound;
    std::size_t sent = 0;
    bool connecting = true;
};

Result<void> connectSocket(Channel& channel, const sockaddr_un& address, socklen_t length) {
    channel.fd.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (!channel.fd) {
        return fail(ErrorCode::NIRI_001, "Could not open niri socket", errno);
    }
    if (::connect(channel.fd.get(), reinterpret_cast<const sockaddr*>(&address), length) == 0) {
        channel.connecting = false;
    } else if (errno != EINPROGRESS) {
        // AF_UNIX EAGAIN means the listen queue is full, so retry on a new socket.
        return fail(ErrorCode::NIRI_001, "Could not connect to niri", errno);
    }
    return {};
}

Result<void> sendRequest(core::EventLoop& loop, Channel& channel) {
    if (channel.connecting) {
        int error = 0;
        socklen_t size = sizeof(error);
        if (::getsockopt(channel.fd.get(), SOL_SOCKET, SO_ERROR, &error, &size) < 0) {
            error = errno;
        }
        if (error != 0) {
            return fail(ErrorCode::NIRI_001, "niri connection failed", error);
        }
        channel.connecting = false;
    }
    while (!channel.submitted()) {
        const auto count = ::send(channel.fd.get(), channel.outbound.data() + channel.sent,
                                  channel.outbound.size() - channel.sent, MSG_NOSIGNAL);
        if (count > 0) {
            channel.sent += static_cast<std::size_t>(count);
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return {};
        } else {
            return fail(ErrorCode::NIRI_001, "Could not send niri request", count < 0 ? errno : EPIPE);
        }
    }
    return loop.modify(channel.watch, ReadyMask::Read);
}

Result<void> readChannel(Channel& channel, ReadyMask ready,
                         const protocol::LineBuffer::Consume& consume, const bool* complete = nullptr) {
    std::array<char, 8192> bytes;
    for (std::size_t remaining = readBudget; remaining > 0;) {
        const auto count = ::recv(channel.fd.get(), bytes.data(), std::min(bytes.size(), remaining), 0);
        if (count > 0) {
            const auto used = static_cast<std::size_t>(count);
            if (auto result = channel.line.append({bytes.data(), used}, consume); !result) {
                return result;
            }
            if (complete && *complete) {
                return {};
            }
            remaining -= used;
        } else if (count < 0 && errno == EINTR) {
            continue;
        } else if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
                   !hasReady(ready, ReadyMask::Error) && !hasReady(ready, ReadyMask::Hangup) &&
                   !hasReady(ready, ReadyMask::PeerClosed)) {
            return {};
        } else {
            return fail(ErrorCode::NIRI_001, "niri connection closed", count < 0 ? errno : 0);
        }
    }
    return {};
}

class Session final : public std::enable_shared_from_this<Session> {
public:
    Session(core::EventLoop& loop, NiriOptions options, sockaddr_un address, socklen_t addressLength)
        : loop_(loop), options_(std::move(options)), address_(address), addressLength_(addressLength),
          socketDirectory_(options_.socketPath.parent_path()),
          socketName_(options_.socketPath.filename().native()) {
        if (socketDirectory_.empty()) {
            socketDirectory_ = ".";
        }
    }

    core::Publisher<CompositorSnapshot> snapshots;
    core::Publisher<CompositorStatus> statuses;
    core::Publisher<CompositorCapabilities> actionCapabilities;

    void start() {
        checkPublication(snapshots.publish({}, Availability::Unavailable));
        checkPublication(actionCapabilities.publish({}, Availability::Unavailable));
        connectStream();
    }

    void shutdown() {
        if (recovering_) recoveryResult(ErrorCode::NIRI_001, core::RecoveryOutcome::Deferred);
        alive_ = false;
        retryTimer_.cancel();
        directoryWatch_.cancel();
        directoryFd_.reset();
        stream_.reset();
        requests_.clear();
    }

    Result<void> execute(CompositorAction action, CompositorAdapter::Completion completion) {
        if (!published_ || !protocol::currentGeneration(action, status_.generation)) {
            return fail(ErrorCode::NIRI_001, "Compositor action generation is unavailable",
                        {}, ErrorOutcome::NotApplied);
        }
        const auto capabilities = actionCapabilities.observable().snapshot().value;
        const auto kind = std::visit([](const auto& item) { return item.kind; }, action);
        if (!capabilities || !capabilities->supports(kind)) {
            return fail(ErrorCode::NIRI_006, "Compositor action capability is unavailable",
                        {}, ErrorOutcome::NotApplied);
        }
        auto wire = protocol::encodeAction(action);
        if (!wire) {
            return std::unexpected(wire.error());
        }
        auto result = request(RequestKind::Action, std::move(*wire), std::move(completion));
        if (!result) {
            result.error().outcome = ErrorOutcome::NotApplied;
        }
        return result;
    }

    void outputsChanged() {
        ++topology_;
        if (stream_) {
            pumpMetadata();
        } else if (!retryUntil_ || status_.retriesSuspended) {
            rearm();
        }
    }

    void rearm() {
        if (!alive_ || stream_) {
            return;
        }
        retryTimer_.cancel();
        const auto now = core::monoNow();
        retryUntil_ = core::deadlineAfter(options_.retryWindow, now);
        slowRetryUsed_ = false;
        backoff_ = {};
        status_.retriesSuspended = false;
        status_.consecutiveFailures = 0;
        status_.recoveryAttempt = 0;
        // Defer so notifications can request recovery without reentering disconnect.
        schedule(now);
    }

private:
    enum class RequestKind { Version, Outputs, Action };

    struct Request {
        Request(std::size_t cap, std::string wire, RequestKind type, std::uint64_t topologyRevision,
                core::MonoTime deadlineAt, CompositorAdapter::Completion callback)
            : channel(cap, std::move(wire)), kind(type), topology(topologyRevision),
              deadline(deadlineAt), completion(std::move(callback)) {}

        Channel channel;
        RequestKind kind;
        std::uint64_t topology;
        core::MonoTime deadline;
        CompositorAdapter::Completion completion;
    };

    void notify(ErrorCode code) {
        if (alive_ && options_.report) {
            options_.report(code);
        }
    }

    void recoveryResult(ErrorCode code, core::RecoveryOutcome result) {
        status_.recovery = result;
        if (options_.recovery) options_.recovery(code, status_.recoveryAttempt, result);
    }

    void checkPublication(Result<void> result) {
        if (!result) {
            notify(result.error().code);
        }
    }

    void statusChanged() {
        if (alive_) {
            checkPublication(statuses.publish(status_));
        }
    }

    template <class Callback>
    auto weakCallback(Callback callback) {
        return [weak = weak_from_this(), callback](auto... args) {
            if (auto self = weak.lock(); self && self->alive_) {
                callback(*self, args...);
            }
        };
    }

    void connectStream() {
        retryTimer_.cancel();
        if (retryUntil_) {
            recovering_ = true;
            ++status_.recoveryAttempt;
            status_.recovery = core::RecoveryOutcome::NotAttempted;
        }
        subscriptionDeadline_ = core::deadlineAfter(options_.requestTimeout);
        if (retryUntil_) {
            subscriptionDeadline_ = std::min(subscriptionDeadline_, *retryUntil_);
        }
        armDirectory();
        status_.link = status_.consecutiveFailures == 0 ? CompositorLink::Connecting : status_.link;
        stream_.emplace(options_.maxEventLine, "\"EventStream\"\n");
        statusChanged();
        if (!alive_) {
            return;
        }
        if (auto result = connectSocket(*stream_, address_, addressLength_); !result) {
            disconnect(result.error());
            return;
        }
        auto watch = loop_.watch(stream_->fd.get(), ReadyMask::Write,
            weakCallback([](Session& self, ReadyMask ready) { self.onStream(ready); }));
        if (!watch) {
            disconnect(watch.error());
            return;
        }
        stream_->watch = std::move(*watch);
        auto timer = loop_.at(subscriptionDeadline_, weakCallback([](Session& self) {
            self.disconnect(transport("niri subscription deadline elapsed"));
        }));
        if (!timer) {
            disconnect(timer.error());
            return;
        }
        stream_->timer = std::move(*timer);
    }

    void onStream(ReadyMask ready) {
        if (!subscribed_ && core::monoNow() >= subscriptionDeadline_) {
            disconnect(transport("niri subscription deadline elapsed"));
            return;
        }
        if (!stream_->submitted()) {
            auto result = sendRequest(loop_, *stream_);
            if (result && !stream_->connecting && !model_) {
                ++status_.generation;
                model_.emplace(status_.generation);
                versionPending_ = true;
                sentTopology_.reset();
                statusChanged();
                if (!alive_) {
                    return;
                }
            }
            if (!result) {
                disconnect(result.error());
            }
            if (!alive_ || !stream_ || !stream_->submitted()) {
                return;
            }
            pumpMetadata();
            if (!alive_ || !stream_) {
                return;
            }
        }

        bool changed = false;
        const auto result = readChannel(*stream_, ready, [&](std::string_view line) -> Result<void> {
            if (!subscribed_) {
                if (core::monoNow() >= subscriptionDeadline_) {
                    return std::unexpected(transport("niri subscription deadline elapsed"));
                }
                auto reply = protocol::parseHandled(line);
                if (reply) {
                    if (core::monoNow() >= subscriptionDeadline_) {
                        return std::unexpected(transport("niri subscription deadline elapsed"));
                    }
                    subscribed_ = true;
                    stream_->timer.cancel();
                }
                return reply;
            }
            auto event = model_->apply(line);
            if (!event) {
                return std::unexpected(event.error());
            }
            changed |= *event;
            return {};
        });
        if (!result) {
            disconnect(result.error());
            return;
        }
        if (!subscribed_) {
            return;
        }
        if (model_->complete()) {
            stream_->timer.cancel();
            const bool recovered = status_.link != CompositorLink::Ready;
            status_.link = CompositorLink::Ready;
            if (recovered) {
                status_.lastError = compatibilityWarning_ ? std::optional{ErrorCode::NIRI_003} : std::nullopt;
            }
            if (changed || !published_) {
                publishSnapshot();
            }
            const bool resynced = resetRetryBudget();
            if (recovered || resynced) statusChanged();
        } else if (published_) {
            if (changed) {
                publishSnapshot();
            }
        } else if (!stream_->timer) {
            auto timer = loop_.after(options_.snapshotBarrier, weakCallback([](Session& self) {
                self.barrierExpired();
            }));
            if (timer) {
                stream_->timer = std::move(*timer);
            } else {
                disconnect(timer.error());
            }
        }
    }

    void publishSnapshot() {
        published_ = true;
        refreshCapabilities();
        if (alive_) {
            checkPublication(snapshots.publish(model_->snapshot()));
        }
    }

    void refreshCapabilities() {
        if (!published_ || status_.compositorVersion.empty()) {
            return;
        }
        const auto previous = actionCapabilities.observable().snapshot().value;
        auto next = model_->capabilities();
        if (!previous || *previous != next) {
            checkPublication(actionCapabilities.publish(std::move(next)));
        }
    }

    bool resetRetryBudget() {
        if (!model_->complete() || sentTopology_ != topology_) return false;
        status_.consecutiveFailures = 0;
        retryUntil_.reset();
        slowRetryUsed_ = false;
        status_.retriesSuspended = false;
        backoff_ = {};
        if (!std::exchange(recovering_, false)) return false;
        recoveryResult(ErrorCode::NIRI_001, core::RecoveryOutcome::Succeeded);
        return true;
    }

    void barrierExpired() {
        status_.link = CompositorLink::Degraded;
        status_.lastError = ErrorCode::NIRI_005;
        publishSnapshot();
        statusChanged();
        notify(ErrorCode::NIRI_005);
        if (recovering_ && retryUntil_ && stream_) {
            auto timer = loop_.at(*retryUntil_,
                weakCallback([](Session& self) { self.disconnect(transport("niri resync deadline elapsed")); }));
            if (timer) stream_->timer = std::move(*timer);
            else disconnect(timer.error());
        }
    }

    void disconnect(Error error) {
        const auto previous = snapshots.observable().snapshot().value;
        const bool castsInvalidated = error.code == ErrorCode::NIRI_002 &&
            model_ && model_->castsStale() && previous && !previous->castsStale;
        stream_.reset();
        model_.reset();
        subscribed_ = false;
        published_ = false;
        compatibilityWarning_ = false;
        versionPending_ = false;
        outputsInFlight_ = false;
        status_.compositorVersion.clear();
        // Detach all old-generation requests before notifying observers.
        auto canceled = std::move(requests_);
        requests_.clear();
        status_.lastError = error.code;
        if (status_.consecutiveFailures < std::numeric_limits<std::uint32_t>::max()) {
            ++status_.consecutiveFailures;
        }
        status_.link = status_.consecutiveFailures >= options_.degradedAfter
            ? CompositorLink::Degraded : CompositorLink::Recovering;

        if (std::exchange(recovering_, false)) {
            recoveryResult(error.code, core::RecoveryOutcome::Failed);
        }
        const auto now = core::monoNow();
        if (!retryUntil_) {
            retryUntil_ = core::deadlineAfter(options_.retryWindow, now);
            status_.recoveryAttempt = 0;
            recoveryResult(error.code, core::RecoveryOutcome::Failed);
        }
        if (slowRetryUsed_ || now >= *retryUntil_) {
            suspendRetries();
        } else {
            if (backoff_ == core::MonoDuration::zero()) {
                backoff_ = options_.backoffMin;
            } else {
                backoff_ += std::min(backoff_, options_.backoffMax - backoff_);
            }
            const auto factor = std::uniform_real_distribution<double>(
                1.0 - options_.jitter, 1.0 + options_.jitter)(random_);
            const auto delay = std::chrono::duration_cast<core::MonoDuration>(
                std::min(std::chrono::duration<double>(backoff_) * factor,
                         std::chrono::duration<double>(options_.backoffMax)));
            schedule(std::min(*retryUntil_, core::deadlineAfter(delay, now)));
        }

        for (auto& [id, pending] : canceled) {
            pending.channel.watch.cancel();
            pending.channel.timer.cancel();
            pending.channel.fd.reset();
        }
        if (actionCapabilities.observable().snapshot().availability != Availability::Unavailable) {
            checkPublication(actionCapabilities.publish({}, Availability::Unavailable));
        }
        if (alive_ && castsInvalidated) {
            // Withdraw the bad domain without publishing other changes from the failed read.
            auto invalidated = *previous;
            invalidated.casts.clear();
            invalidated.castsStale = true;
            checkPublication(snapshots.publish(std::move(invalidated)));
        }
        if (snapshots.observable().snapshot().availability != Availability::Unavailable) {
            checkPublication(snapshots.publish({}, Availability::Unavailable));
        }
        statusChanged();
        notify(error.code);
        for (auto& [id, pending] : canceled) {
            if (alive_ && pending.completion) {
                error.outcome = pending.channel.submitted() ? ErrorOutcome::Unspecified : ErrorOutcome::NotApplied;
                pending.completion(std::unexpected(error));
            }
        }
    }

    void suspendRetries() {
        retryTimer_.cancel();
        status_.link = CompositorLink::Degraded;
        if (!std::exchange(status_.retriesSuspended, true)) {
            status_.lastError = ErrorCode::RECOVERY_001;
            recoveryResult(ErrorCode::RECOVERY_001, core::RecoveryOutcome::Deferred);
            auto timer = loop_.after(options_.slowRetryDelay, weakCallback([](Session& self) {
                self.slowRetryUsed_ = true;
                const auto now = core::monoNow();
                self.retryUntil_ = core::deadlineAfter(self.options_.snapshotBarrier,
                    core::deadlineAfter(self.options_.requestTimeout, now));
                self.connectStream();
            }));
            if (timer) retryTimer_ = std::move(*timer);
        }
    }

    void schedule(core::MonoTime when) {
        auto timer = loop_.at(when, weakCallback([](Session& self) {
            if (self.retryUntil_ && core::monoNow() >= *self.retryUntil_) {
                self.suspendRetries();
                self.statusChanged();
                self.notify(ErrorCode::NIRI_001);
            } else {
                self.connectStream();
            }
        }));
        if (timer) {
            retryTimer_ = std::move(*timer);
        } else {
            suspendRetries();
        }
    }

    void armDirectory() {
        if (directoryWatch_) {
            return;
        }
        os::UniqueFd fd(::inotify_init1(IN_NONBLOCK | IN_CLOEXEC));
        if (!fd) {
            return;
        }
        constexpr auto appearance = IN_CREATE | IN_MOVED_TO | IN_ONLYDIR;
        // Watch the parent first so a replacement directory cannot appear
        // between a failed child watch and the parent registration.
        parentWatchId_ = -1;
        if (socketDirectory_.has_filename() && socketDirectory_ != ".") {
            auto parent = socketDirectory_.parent_path();
            if (parent.empty()) {
                parent = ".";
            }
            parentWatchId_ = ::inotify_add_watch(fd.get(), parent.c_str(), appearance);
        }
        socketWatchId_ = ::inotify_add_watch(fd.get(), socketDirectory_.c_str(),
                                            appearance | IN_MOVE_SELF | IN_DELETE_SELF | IN_MASK_ADD);
        if (socketWatchId_ < 0 && parentWatchId_ < 0) {
            return;
        }
        auto watch = loop_.watch(fd.get(), ReadyMask::Read,
            weakCallback([](Session& self, ReadyMask) { self.onDirectory(); }));
        if (watch) {
            directoryFd_ = std::move(fd);
            directoryWatch_ = std::move(*watch);
        }
    }

    void onDirectory() {
        std::array<char, 4096> bytes;
        const auto count = ::read(directoryFd_.get(), bytes.data(), bytes.size());
        for (std::size_t i = 0, end = count > 0 ? static_cast<std::size_t>(count) : 0;
             end - i >= sizeof(inotify_event);) {
            inotify_event event{};
            std::memcpy(&event, bytes.data() + i, sizeof(event));
            i += sizeof(event);
            if (event.len > end - i) {
                break;
            }
            const auto* name = bytes.data() + i;
            const std::string_view filename(name, ::strnlen(name, event.len));
            const bool appeared = (event.mask & (IN_CREATE | IN_MOVED_TO)) != 0;
            if ((event.mask & IN_Q_OVERFLOW) != 0 ||
                (event.wd == socketWatchId_ &&
                 (event.mask & (IN_IGNORED | IN_MOVE_SELF | IN_DELETE_SELF)) != 0) ||
                (event.wd == parentWatchId_ && appeared && filename == socketDirectory_.filename().native())) {
                directoryWatch_.cancel();
                directoryFd_.reset();
                armDirectory();
                std::error_code error;
                if (std::filesystem::is_socket(options_.socketPath, error)) {
                    rearm();
                }
                return;
            }
            if (event.wd == socketWatchId_ && appeared && filename == socketName_) {
                rearm();
            }
            i += event.len;
        }
    }

    Result<void> request(RequestKind kind, std::string bytes, CompositorAdapter::Completion completion = {}) {
        if (requests_.size() >= options_.maxRequestsInFlight) {
            return fail(ErrorCode::NIRI_001, "niri request limit reached");
        }
        auto deadline = core::deadlineAfter(options_.requestTimeout);
        if (kind == RequestKind::Outputs && retryUntil_) {
            deadline = std::min(deadline, *retryUntil_);
        }
        Request pending(options_.maxReply, std::move(bytes), kind, topology_, deadline, std::move(completion));
        if (auto result = connectSocket(pending.channel, address_, addressLength_); !result) {
            return result;
        }
        const auto id = nextRequest_++;
        auto watch = loop_.watch(pending.channel.fd.get(), ReadyMask::Write,
            weakCallback([id](Session& self, ReadyMask ready) { self.onRequest(id, ready); }));
        if (!watch) {
            return std::unexpected(watch.error());
        }
        pending.channel.watch = std::move(*watch);
        auto timer = loop_.at(deadline, weakCallback([id](Session& self) {
            self.finishRequest(id, std::unexpected(transport("niri request deadline elapsed")));
        }));
        if (!timer) {
            return std::unexpected(timer.error());
        }
        pending.channel.timer = std::move(*timer);
        requests_.emplace(id, std::move(pending));
        return {};
    }

    void pumpMetadata() {
        if (!alive_ || !model_ || !stream_ || !stream_->submitted()) {
            return;
        }
        if (versionPending_ && requests_.size() < options_.maxRequestsInFlight) {
            versionPending_ = false;
            if (auto result = request(RequestKind::Version, "\"Version\"\n"); !result) {
                notify(result.error().code);
            }
        }
        if (alive_ && !outputsInFlight_ && sentTopology_ != topology_ &&
            requests_.size() < options_.maxRequestsInFlight) {
            auto result = request(RequestKind::Outputs, "\"Outputs\"\n");
            outputsInFlight_ = result.has_value();
            if (!result) {
                disconnect(result.error());
            }
        }
    }

    void onRequest(std::uint64_t id, ReadyMask ready) {
        auto& request = requests_.at(id);
        if (core::monoNow() >= request.deadline) {
            finishRequest(id, std::unexpected(transport("niri request deadline elapsed")));
            return;
        }
        auto& channel = request.channel;
        if (!channel.submitted()) {
            auto result = sendRequest(loop_, channel);
            if (!result) {
                finishRequest(id, std::unexpected(result.error()));
                return;
            }
            if (!channel.submitted()) {
                return;
            }
        }
        std::string reply;
        bool received = false;
        auto result = readChannel(channel, ready, [&](std::string_view line) -> Result<void> {
            if (received) {
                return fail(ErrorCode::NIRI_002, "Unexpected extra niri reply");
            }
            reply.assign(line);
            received = true;
            return {};
        }, &received);
        if (!result) {
            finishRequest(id, std::unexpected(result.error()));
        } else if (received) {
            finishRequest(id, std::move(reply));
        }
    }

    void finishRequest(std::uint64_t id, Result<std::string> reply) {
        auto node = requests_.extract(id);
        if (!node) {
            return;
        }
        auto& pending = node.mapped();
        pending.channel.watch.cancel();
        pending.channel.timer.cancel();
        pending.channel.fd.reset();
        if (pending.kind == RequestKind::Outputs) {
            outputsInFlight_ = false;
            if (pending.topology != topology_) {
                pumpMetadata();
                return;
            }
        }

        Result<void> result;
        if (!reply) {
            result = std::unexpected(reply.error());
        } else if (pending.kind == RequestKind::Action) {
            result = protocol::parseHandled(*reply);
        } else if (pending.kind == RequestKind::Version) {
            auto version = protocol::parseVersion(*reply);
            if (version) {
                status_.compositorVersion = std::move(*version);
                compatibilityWarning_ = status_.compositorVersion != "26.04";
                refreshCapabilities();
            } else {
                result = std::unexpected(version.error());
                compatibilityWarning_ = version.error().code == ErrorCode::NIRI_002;
            }
            if (compatibilityWarning_ && status_.lastError != ErrorCode::NIRI_005) {
                status_.lastError = ErrorCode::NIRI_003;
            }
            statusChanged();
            if (compatibilityWarning_) {
                notify(ErrorCode::NIRI_003);
            }
        } else {
            auto outputs = protocol::parseOutputs(*reply);
            if (!outputs) {
                result = std::unexpected(outputs.error());
            } else {
                sentTopology_ = pending.topology;
                model_->setOutputs(std::move(*outputs));
                if (published_) {
                    publishSnapshot();
                }
                if (resetRetryBudget()) statusChanged();
            }
        }
        if (!result) {
            if (pending.kind == RequestKind::Outputs) {
                disconnect(result.error());
                return;
            }
            if (!pending.channel.submitted()) {
                result.error().outcome = ErrorOutcome::NotApplied;
            }
            notify(result.error().code);
        }
        if (alive_ && pending.completion) {
            pending.completion(std::move(result));
        }
        pumpMetadata();
    }

    core::EventLoop& loop_;
    NiriOptions options_;
    sockaddr_un address_;
    socklen_t addressLength_;
    std::filesystem::path socketDirectory_;
    std::string socketName_;
    core::MonoTime subscriptionDeadline_;
    std::optional<Channel> stream_;
    std::optional<protocol::Model> model_;
    std::map<std::uint64_t, Request> requests_;
    std::uint64_t nextRequest_ = 1;
    std::uint64_t topology_ = 0;
    std::optional<std::uint64_t> sentTopology_;
    CompositorStatus status_;
    os::UniqueFd directoryFd_;
    core::WatchHandle directoryWatch_;
    int socketWatchId_ = -1;
    int parentWatchId_ = -1;
    core::TimerHandle retryTimer_;
    std::optional<core::MonoTime> retryUntil_;
    core::MonoDuration backoff_{};
    std::mt19937 random_{std::random_device{}()};
    bool alive_ = true;
    bool subscribed_ = false;
    bool recovering_ = false;
    bool slowRetryUsed_ = false;
    bool published_ = false;
    bool versionPending_ = false;
    bool compatibilityWarning_ = false;
    bool outputsInFlight_ = false;
};

class Adapter final : public CompositorAdapter {
public:
    explicit Adapter(std::shared_ptr<Session> session) : session_(std::move(session)) {}
    ~Adapter() override { session_->shutdown(); }

    const core::Observable<CompositorSnapshot>& state() const override {
        return session_->snapshots.observable();
    }
    const core::Observable<CompositorStatus>& status() const override {
        return session_->statuses.observable();
    }
    const core::Observable<CompositorCapabilities>& capabilities() const override {
        return session_->actionCapabilities.observable();
    }
    Result<void> execute(CompositorAction action, Completion completion) override {
        return session_->execute(std::move(action), std::move(completion));
    }
    void outputsChanged() override {
        auto session = session_;
        session->outputsChanged();
    }
    void reconnectNow() override { session_->rearm(); }

private:
    std::shared_ptr<Session> session_;
};

} // namespace

Result<std::unique_ptr<CompositorAdapter>> makeNiriAdapter(core::EventLoop& loop, NiriOptions options) {
    const auto& path = options.socketPath.native();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof(address.sun_path) || path.find('\0') != std::string::npos ||
        options.maxEventLine == 0 || options.maxReply == 0 || options.maxRequestsInFlight == 0 ||
        options.backoffMin <= core::MonoDuration::zero() || options.backoffMax < options.backoffMin ||
        options.requestTimeout <= core::MonoDuration::zero() || options.snapshotBarrier < core::MonoDuration::zero() ||
        options.retryWindow <= core::MonoDuration::zero() || options.slowRetryDelay <= core::MonoDuration::zero() ||
        !std::isfinite(options.jitter) ||
        options.jitter < 0.0 || options.jitter >= 1.0 || options.degradedAfter == 0) {
        return fail(ErrorCode::NIRI_001, "Invalid niri adapter options");
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const auto length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size() + 1);
    try {
        auto session = std::make_shared<Session>(loop, std::move(options), address, length);
        auto adapter = std::make_unique<Adapter>(session);
        session->start();
        return adapter;
    } catch (const std::exception&) {
        return fail(ErrorCode::NIRI_001, "Could not initialize niri adapter");
    }
}

} // namespace jgt::niri
