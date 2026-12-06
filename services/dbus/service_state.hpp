#pragma once

#include "service_wire.hpp"

#include <jgt/core/module.hpp>

namespace jgt::services::dbus::detail {

using namespace std::chrono_literals;
inline constexpr auto readTimeout = 3s;
inline constexpr auto actionLimit = 60s;
inline constexpr const char* properties = "org.freedesktop.DBus.Properties";

inline Result<void> pathSignal(sd_bus_message* msg) {
    if (!hasSignature(msg, "o") || !readPath(msg)) return invalidData();
    return {};
}

inline void complete(BusConnection::Completion callback, Result<void> result) noexcept {
    if (!callback) return;
    try { callback(std::move(result)); }
    catch (...) {} // Keep callbacks inside the service boundary.
}

template<class Submit>
Result<void> submitAction(Submit submit) {
    try { return submit(); }
    catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Service action resources exhausted", {}, ErrorOutcome::NotApplied);
    }
}

// Common single-owner lifecycle for the NetworkManager and BlueZ proxies.
template<class Derived, class Model, ErrorCode ActionError>
struct Daemon : std::enable_shared_from_this<Derived> {
    using Completion = BusConnection::Completion;
    explicit Daemon(BusConnection& connection, const char* provider) : bus(connection), name(provider) {}

    static auto rejected() {
        return fail(ActionError, "Service action unavailable", {}, ErrorOutcome::NotApplied);
    }

    static auto interrupted() {
        return fail(ErrorCode::DBUS_001, "D-Bus action interrupted");
    }

    Result<void> initialize() {
        if (closed) return rejected();
        initialized = true;
        return {};
    }

    Result<void> activate() {
        if (active) return {};
        if (!initialized || closed) return rejected();
        try {
            auto subscription = bus.status().subscribe([weak = this->weak_from_this()](const auto& status) {
                if (auto self = weak.lock()) self->linkChanged(status.value && status.value->ready);
            });
            if (!subscription) return std::unexpected(subscription.error());
            link = std::move(*subscription);
            active = true;
            auto status = bus.status().snapshot().value;
            linkChanged(status && status->ready);
            return {};
        } catch (const std::bad_alloc&) {
            deactivate(core::LifecycleOperation::Deactivate);
            return fail(ErrorCode::CORE_003, "Service activation resources exhausted");
        }
    }

    void deactivate(core::LifecycleOperation operation) noexcept {
        if (!active) return;
        active = connected = false;
        link.cancel();
        ownerWatch.cancel();
        auto pending = clear();
        publish(operation);
        complete(std::move(pending), interrupted());
    }

    void linkChanged(bool ready) {
        if (!active || (ready && connected)) return;
        connected = ready;
        const auto epoch = ++linkEpoch;
        ownerWatch.cancel();
        auto pending = clear();
        publish();
        complete(std::move(pending), interrupted());
        if (!active || !connected || epoch != linkEpoch) return;
        auto watch = bus.watchOwner(name, core::deadlineAfter(readTimeout),
            [weak = this->weak_from_this(), epoch](auto result) {
                if (auto self = weak.lock(); self && self->active && self->linkEpoch == epoch) {
                    self->ownerChanged(std::move(result));
                }
            });
        if (watch) ownerWatch = std::move(*watch);
        else {
            providerError = watch.error().code;
            publish();
        }
    }

    void ownerChanged(Result<std::string> result) {
        auto pending = clear();
        if (result) {
            owner = std::move(*result);
            ownerKnown = true;
        } else {
            providerError = result.error().code;
        }
        const auto epoch = generation;
        publish();
        complete(std::move(pending), interrupted());
        if (generation == epoch && !owner.empty()) derived().bind();
    }

    Completion clear() noexcept {
        ++generation;
        matches.clear();
        owner.clear();
        ownerKnown = false;
        outstandingMatches = 0;
        providerError.reset();
        action.cancel();
        derived().reset();
        return std::exchange(actionCompletion, {});
    }

    void match(const char* path, const char* interface, const char* member, Wire::Signal receive) {
        auto handle = Wire::watch(bus, owner, path, interface, member, std::move(receive),
            fenced([](Derived& self, Result<void> result) {
                --self.outstandingMatches;
                if (!result) self.providerError = result.error().code;
                if (!self.outstandingMatches && !self.providerError) self.initialRead();
                else if (self.providerError) self.publish();
            }));
        if (handle) {
            matches.push_back(std::move(*handle));
            ++outstandingMatches;
        } else providerError = handle.error().code;
    }

    template<class Callback>
    auto fenced(Callback callback) {
        return [weak = this->weak_from_this(), epoch = generation, callback = std::move(callback)]
               (auto&&... args) mutable {
            if (auto self = weak.lock(); self && self->generation == epoch) {
                callback(*self, std::forward<decltype(args)>(args)...);
            }
        };
    }

    void publish(core::LifecycleOperation operation = core::LifecycleOperation::Run) noexcept {
        const auto revision = ++publication;
        try {
            auto previous = updates.observable().snapshot().value;
            if (!previous || *previous != model) (void)updates.publish(model);
            if (publication != revision) return;
            core::HealthReport report{core::LifecycleState::Unavailable, {}, operation};
            if (active && !connected) {
                report.cause = core::HealthCause::Dependency;
                auto status = bus.status().snapshot().value;
                if (status) {
                    report.reason = status->reason;
                    report.recoveryAttempt = status->failures;
                    if (status->retrying) report.recovery = core::RecoveryOutcome::Deferred;
                }
            } else if (active) {
                report.reason = providerError ? providerError : derived().fault();
                if (report.reason) {
                    report.state = core::LifecycleState::Degraded;
                    if (report.reason == ErrorCode::CORE_003) report.cause = core::HealthCause::Failure;
                } else if (model.availability == core::Availability::Available) {
                    report.state = core::LifecycleState::Ready;
                }
                if constexpr (requires { derived().applyOptionalHealth(report); }) {
                    if (!report.reason) derived().applyOptionalHealth(report);
                }
            }
            auto old = healthUpdates.observable().snapshot().value;
            if (!old || old->state != report.state || old->reason != report.reason ||
                old->operation != report.operation || old->recovery != report.recovery ||
                old->recoveryAttempt != report.recoveryAttempt ||
                old->cause != report.cause) (void)healthUpdates.publish(report);
        } catch (const std::bad_alloc&) {
            (void)healthUpdates.publish({core::LifecycleState::Degraded, ErrorCode::CORE_003, operation,
                                         0, core::RecoveryOutcome::NotAttempted, core::HealthCause::Failure});
        }
    }

    bool canAct(core::MonoTime deadline, const Completion& callback) const noexcept {
        const auto now = core::monoNow();
        return active && connected && !owner.empty() && !providerError && callback &&
               !actionCompletion && deadline > now && deadline <= core::deadlineAfter(actionLimit, now);
    }

    auto actionReply() {
        return fenced([](Derived& self, Result<void> result) {
            self.action.cancel();
            complete(std::exchange(self.actionCompletion, {}), std::move(result));
        });
    }

    Result<void> submit(Result<core::Subscription> request, Completion callback) {
        if (!request) return std::unexpected(request.error());
        action = std::move(*request);
        actionCompletion = std::move(callback);
        return {};
    }

    core::ResourceUsage resources() const noexcept {
        return {.fds = active ? bus.fdCount() : 0,
                .subscriptions = matches.size() + (link ? 1U : 0U) + (ownerWatch ? 1U : 0U)};
    }

    static Result<void> emptyReply(sd_bus_message* msg) {
        if (!hasSignature(msg, "")) return invalidData();
        return {};
    }

    Derived& derived() { return static_cast<Derived&>(*this); }

    BusConnection& bus;
    const char* name;
    Model model;
    core::Publisher<Model> updates;
    core::Publisher<core::HealthReport> healthUpdates;
    core::Subscription link, ownerWatch, action;
    Completion actionCompletion;
    std::vector<core::Subscription> matches;
    std::string owner;
    std::optional<ErrorCode> providerError;
    std::size_t outstandingMatches = 0;
    std::uint64_t generation = 0, linkEpoch = 0, publication = 0;
    bool initialized = false, active = false, connected = false, closed = false, ownerKnown = false;
};

} // namespace jgt::services::dbus::detail
