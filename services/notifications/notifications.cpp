#include "wire.hpp"

#include <cerrno>

namespace jgt::services {
namespace {

using namespace std::chrono_literals;
using namespace notifications;
using core::Availability;
using core::LifecycleState;

constexpr char service[] = "org.freedesktop.Notifications";
constexpr char path[] = "/org/freedesktop/Notifications";
constexpr char makoInterface[] = "fr.emersion.Mako";
constexpr char makoPath[] = "/fr/emersion/Mako";
constexpr char invalidPayload[] = "org.freedesktop.DBus.Error.InvalidArgs";
constexpr auto callTimeout = 2s;
constexpr std::size_t maxModes = 32;

using Slot = std::unique_ptr<sd_bus_slot, decltype(&sd_bus_slot_unref)>;
using Message = std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)>;

auto unavailableAction() noexcept {
    return fail(ErrorCode::NOTIF_002, "Notification action is unavailable");
}

int reject(sd_bus_message* message, ErrorCode code) {
    switch (code) {
    case ErrorCode::DBUS_003:
        return sd_bus_reply_method_errorf(message, invalidPayload, "JGT-DBUS-003");
    case ErrorCode::NOTIF_001:
        return sd_bus_reply_method_errorf(message, "org.freedesktop.DBus.Error.LimitsExceeded", "JGT-NOTIF-001");
    case ErrorCode::CORE_003:
        return sd_bus_reply_method_errorf(message, "org.freedesktop.DBus.Error.LimitsExceeded", "JGT-CORE-003");
    case ErrorCode::NOTIF_002:
        return sd_bus_reply_method_errorf(message, "org.freedesktop.DBus.Error.Failed", "JGT-NOTIF-002");
    default:
        return sd_bus_reply_method_errorf(message, "org.freedesktop.DBus.Error.Failed", "JGT-DBUS-004");
    }
}

} // namespace

struct NotificationService::State : std::enable_shared_from_this<State> {
    enum class BridgeCall { Probe, ReadForToggle, SetModes, DismissAll };

    State(core::EventLoop& eventLoop, NotificationMode selected, std::optional<std::string> address,
          core::MonotonicNow clock, bool initialDnd)
        : loop(eventLoop), mode(selected), now(std::move(clock)),
          bus(loop, {dbus::BusKind::Session, std::move(address)}),
          model([this] noexcept { return now(); }) { model.dnd = initialDnd; }

    void publish(std::optional<ErrorCode> reason = {},
                 core::LifecycleOperation operation = core::LifecycleOperation::Run) noexcept {
        const auto generation = ++publication;
        try {
            (void)updates.publish(model.snapshot(mode, available));
            if (publication == generation) {
                (void)health.publish(core::HealthReport{
                    .state = available ? (reason ? LifecycleState::Degraded : LifecycleState::Ready)
                                       : LifecycleState::Unavailable,
                    .reason = reason, .operation = operation,
                });
            }
        } catch (const std::bad_alloc&) {
        }
    }

    Result<void> activate() {
        if (active) return {};
        auto status = bus.status().subscribe([weak = weak_from_this()](const auto& revision) {
            if (auto self = weak.lock(); self && self->active && revision.value) {
                self->busChanged(*revision.value);
            }
        });
        if (!status) return std::unexpected(status.error());
        link = std::move(*status);
        active = true;
        publish(ErrorCode::DBUS_001, core::LifecycleOperation::Activate);
        if (!active) return {};
        return bus.start();
    }

    void reset() noexcept {
        ownerWatch.cancel();
        acquisition.cancel();
        timer.cancel();
        due.reset();
        bridgeSlot.reset();
        senderWatch.reset();
        object.reset();
        objectValidation.reset();
        owner.clear();
        uniqueName.clear();
        model.clear();
        available = false;
        acquireOnReply = false;
        attemptedAcquisition = false;
    }

    void stop() noexcept {
        if (!active) return;
        active = false;
        link.cancel();
        reset();
        bus.stop(); // Releases any acquired name, including a request whose reply was cancelled.
        publish({}, core::LifecycleOperation::Deactivate);
    }

    void busChanged(const dbus::BusStatus& status) {
        reset();
        if (!status.ready) {
            publish(status.reason.value_or(ErrorCode::DBUS_001));
            return;
        }
        if (mode == NotificationMode::Server) {
            auto installed = bus.withNative([&](sd_bus* native) {
                const char* name{};
                const int named = sd_bus_get_unique_name(native, &name);
                if (named < 0) return named;
                if (!name) return -ENODATA;
                uniqueName = name;
                sd_bus_slot* raw{};
                const int result = sd_bus_add_object_vtable(native, &raw, path, service, vtable, this);
                object.reset(raw);
                if (result < 0) return result;
                raw = nullptr;
                const int validation = sd_bus_add_object(native, &raw, path, validateSignature, this);
                objectValidation.reset(raw);
                if (validation < 0) return validation;
                raw = nullptr;
                const int matched = sd_bus_add_match_async(native, &raw,
                    "type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                    "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg2=''",
                    senderDisconnected, senderWatchInstalled, this);
                senderWatch.reset(raw);
                return matched;
            });
            if (!installed) {
                object.reset();
                objectValidation.reset();
                senderWatch.reset();
                publish(installed.error().code);
            }
            return;
        }
        watchServiceOwner();
    }

    static int senderDisconnected(sd_bus_message* message, void* context, sd_bus_error*) noexcept {
        const char* name{};
        const char* previous{};
        const char* next{};
        if (sd_bus_message_has_signature(message, "sss") > 0 &&
            sd_bus_message_read(message, "sss", &name, &previous, &next) > 0 &&
            name[0] == ':' && next[0] == '\0' && std::string_view(name) == previous) {
            static_cast<State*>(context)->model.senderDisconnected(name);
        }
        return 0;
    }

    static int senderWatchInstalled(sd_bus_message* message, void* context, sd_bus_error*) noexcept {
        auto self = static_cast<State*>(context)->shared_from_this();
        if (sd_bus_message_is_method_error(message, nullptr) > 0) {
            self->reset();
            self->publish(ErrorCode::DBUS_004);
            return 0;
        }
        try {
            self->watchServiceOwner();
        } catch (const std::bad_alloc&) {
            self->publish(ErrorCode::CORE_003);
        }
        return 0;
    }

    void watchServiceOwner() {
        auto tracked = bus.watchOwner(service, core::deadlineAfter(callTimeout),
            [weak = weak_from_this()](auto result) {
                if (auto self = weak.lock(); self && self->active) self->ownerChanged(std::move(result));
            });
        if (tracked) ownerWatch = std::move(*tracked);
        else publish(tracked.error().code);
    }

    void ownerChanged(Result<std::string> result) {
        if (!result) {
            publish(result.error().code);
            return;
        }
        owner = std::move(*result);
        if (mode == NotificationMode::Bridge) {
            bridgeSlot.reset();
            available = false;
            model.dnd = false;
            auto started = owner.empty()
                ? Result<void>(fail(ErrorCode::DBUS_001, "Notification provider is unavailable"))
                : bridge(BridgeCall::Probe, core::deadlineAfter(callTimeout));
            publish(started ? std::optional<ErrorCode>{} : started.error().code);
            return;
        }
        if (owner == uniqueName) {
            // The owner signal can arrive before the RequestName reply, or after a reply timeout.
            if (!std::exchange(available, true)) publish();
            return;
        }
        if (std::exchange(available, false)) {
            model.clear();
            timer.cancel();
            due.reset();
            const auto before = publication;
            publish(owner.empty() ? ErrorCode::DBUS_001 : ErrorCode::DBUS_002);
            if (!active || publication != before + 1) return;
        }
        if (owner.empty()) {
            if (acquisition) acquireOnReply = true;
            else acquire();
            return;
        }
        if (!attemptedAcquisition) acquire();
        else if (!available && !acquisition) publish(ErrorCode::DBUS_002);
    }

    void acquire() {
        attemptedAcquisition = true;
        auto pending = bus.acquireName(service, core::deadlineAfter(callTimeout),
            [weak = weak_from_this()](auto result) {
                if (auto self = weak.lock(); self && self->active) {
                    self->acquisition.cancel();
                    const bool retry = std::exchange(self->acquireOnReply, false);
                    if (self->available) return;
                    if (result) {
                        self->available = true;
                        self->publish();
                    } else if (retry && self->owner.empty()) {
                        self->acquire();
                    } else {
                        self->publish(result.error().code);
                    }
                }
            });
        if (pending) acquisition = std::move(*pending);
        else publish(pending.error().code);
    }

    Result<void> bridge(BridgeCall call, core::MonoTime deadline, std::span<const std::string> modes = {}) {
        if (bridgeSlot || owner.empty() || deadline <= now()) return unavailableAction();
        bridgeCall = call;
        bridgeDeadline = std::min(deadline, core::deadlineAfter(callTimeout, now()));
        return bus.withNative([&](sd_bus* native) {
            const char* method = call == BridgeCall::DismissAll ? "DismissNotifications"
                               : call == BridgeCall::SetModes ? "SetModes" : "ListModes";
            sd_bus_message* raw{};
            int result = sd_bus_message_new_method_call(native, &raw, owner.c_str(), makoPath,
                                                        makoInterface, method);
            Message message(raw, sd_bus_message_unref);
            if (result >= 0) result = sd_bus_message_set_auto_start(raw, 0);
            if (result >= 0 && call == BridgeCall::DismissAll) {
                result = sd_bus_message_open_container(raw, 'a', "{sv}");
                if (result >= 0) result = sd_bus_message_append(raw, "{sv}", "all", "b", 1);
                if (result >= 0) result = sd_bus_message_close_container(raw);
            }
            if (result >= 0 && call == BridgeCall::SetModes) {
                result = sd_bus_message_open_container(raw, 'a', "s");
                for (const auto& value : modes) {
                    if (result < 0) break;
                    result = sd_bus_message_append(raw, "s", value.c_str());
                }
                if (result >= 0) result = sd_bus_message_close_container(raw);
            }
            if (result < 0) return result;
            const auto time = now();
            if (bridgeDeadline <= time) return -ETIMEDOUT;
            const auto us = std::chrono::ceil<std::chrono::microseconds>(bridgeDeadline - time).count();
            sd_bus_slot* slot{};
            result = sd_bus_call_async(native, &slot, raw, bridgeReply, this, static_cast<std::uint64_t>(us));
            bridgeSlot.reset(slot);
            return result;
        });
    }

    static int bridgeReply(sd_bus_message* message, void* context, sd_bus_error*) noexcept {
        auto self = static_cast<State*>(context)->shared_from_this();
        self->bridgeSlot.reset();
        if (!self->active) return 0;
        try {
            self->finishBridge(message);
        } catch (const std::bad_alloc&) {
            self->publish(ErrorCode::CORE_003);
        }
        return 0;
    }

    void finishBridge(sd_bus_message* message) {
        const char* sender = sd_bus_message_get_sender(message);
        if (!sender || owner != sender || sd_bus_message_is_method_error(message, nullptr) > 0 ||
            bridgeDeadline <= now()) {
            if (bridgeCall == BridgeCall::Probe) available = false;
            publish(bridgeCall == BridgeCall::Probe ? ErrorCode::DBUS_001 : ErrorCode::DBUS_004);
            return;
        }
        if (bridgeCall == BridgeCall::SetModes || bridgeCall == BridgeCall::DismissAll) {
            if (sd_bus_message_has_signature(message, "") <= 0) {
                publish(ErrorCode::DBUS_003);
            } else if (bridgeCall == BridgeCall::SetModes) {
                auto started = bridge(BridgeCall::Probe, bridgeDeadline);
                if (!started) publish(started.error().code);
            } else {
                publish();
            }
            return;
        }

        auto modes = readModes(message);
        if (!modes) {
            available = false;
            model.dnd = false;
            publish(ErrorCode::DBUS_003);
            return;
        }
        auto dnd = std::ranges::find(*modes, "dnd");
        model.dnd = dnd != modes->end();
        available = true;
        if (bridgeCall == BridgeCall::ReadForToggle) {
            if (model.dnd) modes->erase(dnd);
            else if (modes->size() < maxModes) modes->emplace_back("dnd");
            else {
                publish(ErrorCode::CORE_003);
                return;
            }
            auto started = bridge(BridgeCall::SetModes, bridgeDeadline, *modes);
            if (!started) {
                publish(started.error().code);
                return;
            }
        }
        publish();
    }

    static Result<std::vector<std::string>> readModes(sd_bus_message* message) {
        if (sd_bus_message_has_signature(message, "as") <= 0 ||
            sd_bus_message_enter_container(message, 'a', "s") <= 0) return invalid();
        std::vector<std::string> modes;
        int end;
        while ((end = sd_bus_message_at_end(message, 0)) == 0) {
            auto name = readText(message, 's', 128);
            if (!name || name->empty() || modes.size() == maxModes ||
                std::ranges::find(modes, *name) != modes.end()) return invalid();
            modes.emplace_back(*name);
        }
        if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalid();
        return modes;
    }

    static int validateSignature(sd_bus_message* message, void*, sd_bus_error*) noexcept {
        const char* member = sd_bus_message_get_member(message);
        const char* interface = sd_bus_message_get_interface(message);
        if (!member || (interface && std::string_view(interface) != service) ||
            sd_bus_message_is_method_call(message, nullptr, member) <= 0) return 0;
        const std::string_view method(member);
        const char* expected = nullptr;
        if (method == "Notify") expected = "susssasa{sv}i";
        else if (method == "CloseNotification") expected = "u";
        else if (method == "GetCapabilities" || method == "GetServerInformation") expected = "";
        return expected && sd_bus_message_has_signature(message, expected) <= 0
            ? reject(message, ErrorCode::DBUS_003) : 0;
    }

    static int handle(sd_bus_message* message, void* context, sd_bus_error*) noexcept {
        auto self = static_cast<State*>(context)->shared_from_this();
        if (!self->available) return reject(message, ErrorCode::NOTIF_002);
        try {
            return self->dispatch(message);
        } catch (const std::bad_alloc&) {
            return -ENOMEM;
        }
    }

    int dispatch(sd_bus_message* message) {
        const std::string_view method(sd_bus_message_get_member(message));
        if (method == "GetCapabilities") {
            return sd_bus_reply_method_return(message, "as", 4, "body", "actions", "icon-static", "persistence");
        }
        if (method == "GetServerInformation") {
            return sd_bus_reply_method_return(message, "ssss", "JGT Shell", "JGT Shell", "0.1.0", "1.2");
        }
        const char* raw = sd_bus_message_get_sender(message);
        if (!raw) return reject(message, ErrorCode::DBUS_003);
        const std::string_view sender(raw);
        if (!sender.starts_with(':') || !validText(sender, 255)) return reject(message, ErrorCode::DBUS_003);
        if (method == "Notify" && !model.admit(sender)) return reject(message, ErrorCode::NOTIF_001);
        expire();
        if (!available) return reject(message, ErrorCode::NOTIF_002);
        if (method == "Notify") {
            auto request = readNotify(message);
            if (!request) return reject(message, request.error().code);
            auto result = model.notify(sender, request->replaces, std::move(request->value), request->timeout);
            if (!result) return reject(message, result.error().code);
            if (result->evicted) (void)closed(*result->evicted, CloseReason::Undefined);
            const int replied = sd_bus_reply_method_return(message, "u", result->id);
            changed();
            return replied;
        }
        std::uint32_t id{};
        if (sd_bus_message_read(message, "u", &id) <= 0) return reject(message, ErrorCode::DBUS_003);
        auto record = model.close(id, sender);
        if (!record) return reject(message, ErrorCode::NOTIF_002);
        const int replied = sd_bus_reply_method_return(message, "");
        (void)closed(*record, CloseReason::Client);
        changed();
        return replied;
    }

    Result<void> signal(const Record& record, const char* member, const char* key, CloseReason reason) {
        return bus.withNative([&](sd_bus* native) {
            sd_bus_message* raw{};
            int result = sd_bus_message_new_signal(native, &raw, path, service, member);
            Message message(raw, sd_bus_message_unref);
            if (result >= 0) result = sd_bus_message_set_destination(raw, record.sender.c_str());
            const auto id = record.notification.target.id;
            if (result >= 0) {
                result = key ? sd_bus_message_append(raw, "us", id, key)
                             : sd_bus_message_append(raw, "uu", id, static_cast<std::uint32_t>(reason));
            }
            return result < 0 ? result : sd_bus_send(native, raw, nullptr);
        });
    }

    Result<void> closed(const Record& record, CloseReason reason) {
        return signal(record, "NotificationClosed", nullptr, reason);
    }

    void changed() {
        const auto next = model.nextExpiry();
        if (next != due) {
            timer.cancel();
            due.reset();
            if (next) {
                auto scheduled = loop.at(*next, [weak = weak_from_this()] {
                    if (auto self = weak.lock(); self && self->available) {
                        self->timer.cancel();
                        self->due.reset();
                        self->expire();
                        if (!self->due && self->model.nextExpiry()) self->changed();
                    }
                });
                if (!scheduled) {
                    publish(scheduled.error().code);
                    return;
                }
                timer = std::move(*scheduled);
                due = next;
            }
        }
        publish();
    }

    void expire() {
        auto expired = model.expire();
        if (expired.empty()) return;
        for (const auto& record : expired) (void)closed(record, CloseReason::Expired);
        changed();
    }

    bool actionAllowed(core::MonoTime deadline) {
        if (available && mode == NotificationMode::Server) expire();
        return active && available && now() < deadline;
    }

    static const sd_bus_vtable vtable[];
    core::EventLoop& loop;
    NotificationMode mode;
    core::MonotonicNow now;
    dbus::BusConnection bus;
    Model model;
    core::Publisher<NotificationState> updates;
    core::Publisher<core::HealthReport> health;
    core::Subscription link;
    core::Subscription ownerWatch;
    core::Subscription acquisition;
    core::TimerHandle timer;
    std::optional<core::MonoTime> due;
    Slot object{nullptr, sd_bus_slot_unref};
    Slot objectValidation{nullptr, sd_bus_slot_unref};
    Slot senderWatch{nullptr, sd_bus_slot_unref};
    Slot bridgeSlot{nullptr, sd_bus_slot_unref};
    BridgeCall bridgeCall = BridgeCall::Probe;
    core::MonoTime bridgeDeadline{};
    std::string owner;
    std::string uniqueName;
    std::uint64_t publication = 0;
    bool active = false;
    bool available = false;
    bool acquireOnReply = false;
    bool attemptedAcquisition = false;
};

const sd_bus_vtable NotificationService::State::vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", handle, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", handle, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", handle, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", handle, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END,
};

NotificationService::NotificationService(core::EventLoop& loop, NotificationMode mode,
    std::optional<std::string> address, core::MonotonicNow now, bool initialDnd)
    : state_(std::make_shared<State>(loop, mode, std::move(address), std::move(now), initialDnd)) {}

NotificationService::~NotificationService() { deactivate(); }

core::ModuleDescriptor NotificationService::descriptor() const {
    return {.id = "services.notifications", .version = "1.0.0", .configSchemaId = {},
        .requiredDependencies = {}, .optionalDependencies = {}, .requiredCapabilities = {},
        .optionalCapabilities = {}, .ownedResourceClasses = {"dbus", "timer", "notification-model"}};
}

Result<void> NotificationService::initialize() {
    auto state = state_;
    state->publish({}, core::LifecycleOperation::Initialize);
    return {};
}

Result<void> NotificationService::activate() { auto state = state_; return state->activate(); }
void NotificationService::deactivate() noexcept { auto state = state_; state->stop(); }
void NotificationService::shutdown() noexcept { deactivate(); }

const core::Observable<core::HealthReport>& NotificationService::health() const noexcept {
    return state_->health.observable();
}

core::ResourceUsage NotificationService::resources() const noexcept {
    const auto& s = *state_;
    return {.fds = s.bus.fdCount(), .subscriptions = static_cast<std::uint64_t>(bool(s.link)) +
        bool(s.ownerWatch) + bool(s.acquisition) + bool(s.timer) + bool(s.object) +
        bool(s.objectValidation) + bool(s.senderWatch) + bool(s.bridgeSlot)};
}

std::size_t NotificationService::matchCount() const noexcept {
    return state_->bus.matchCount() + static_cast<std::size_t>(bool(state_->senderWatch));
}

const core::Observable<NotificationState>& NotificationService::state() const noexcept {
    return state_->updates.observable();
}

void NotificationService::markRead() {
    auto state = state_;
    if (state->model.markRead()) state->publish();
}

Result<void> NotificationService::dismiss(NotificationTarget target, core::MonoTime deadline) {
    auto state = state_;
    if (!state->actionAllowed(deadline)) return unavailableAction();
    if (state->model.dismissExpired(target)) {
        state->publish();
        return {};
    }
    if (!state->model.find(target)) return unavailableAction();
    auto record = state->model.close(target.id);
    auto result = state->closed(*record, CloseReason::Dismissed);
    state->changed();
    return result;
}

Result<void> NotificationService::dismissAll(core::MonoTime deadline) {
    auto state = state_;
    if (!state->actionAllowed(deadline)) return unavailableAction();
    if (state->mode == NotificationMode::Bridge) return state->bridge(State::BridgeCall::DismissAll, deadline);
    state->model.clearHistory();
    Result<void> result;
    for (const auto& record : state->model.closeAll()) {
        auto sent = state->closed(record, CloseReason::Dismissed);
        if (!sent) result = std::unexpected(sent.error());
    }
    state->changed();
    return result;
}

Result<void> NotificationService::invokeAction(NotificationTarget target, std::string_view key,
                                                core::MonoTime deadline) {
    auto state = state_;
    if (!validText(key, maxActionKeyBytes) || !state->actionAllowed(deadline)) return unavailableAction();
    auto* record = state->model.find(target);
    if (!record) return unavailableAction();
    auto action = std::ranges::find(record->notification.actions, key, &NotificationAction::key);
    if (action == record->notification.actions.end()) return unavailableAction();
    auto invoked = state->signal(*record, "ActionInvoked", action->key.c_str(), CloseReason::Undefined);
    if (!invoked) return invoked;
    if (record->notification.resident) {
        record->notification.unread = false;
    } else {
        auto closed = state->model.close(target.id);
        invoked = state->closed(*closed, CloseReason::Dismissed);
    }
    state->changed();
    return invoked;
}

Result<void> NotificationService::toggleDoNotDisturb(core::MonoTime deadline) {
    auto state = state_;
    if (!state->actionAllowed(deadline)) return unavailableAction();
    if (state->mode == NotificationMode::Bridge) return state->bridge(State::BridgeCall::ReadForToggle, deadline);
    state->model.dnd = !state->model.dnd;
    state->publish();
    return {};
}

} // namespace jgt::services
