#include "tray_values.hpp"

#include <cerrno>
#include <map>
#include <poll.h>
#include <unistd.h>

namespace jgt::services {
namespace {

using namespace std::chrono_literals;
using core::Availability;
using core::LifecycleOperation;
using core::LifecycleState;
using tray::ItemKey;
using tray::hasSignature;
using tray::invalidData;
using tray::readText;

constexpr auto watcher = "org.kde.StatusNotifierWatcher";
constexpr auto watcherPath = "/StatusNotifierWatcher";
constexpr auto itemInterface = "org.kde.StatusNotifierItem";
constexpr auto menuInterface = "com.canonical.dbusmenu";
constexpr auto properties = "org.freedesktop.DBus.Properties";
constexpr auto daemon = "org.freedesktop.DBus";
constexpr auto daemonPath = "/org/freedesktop/DBus";
constexpr auto timeout = 3s;
constexpr auto refreshDelay = 50ms;
constexpr std::size_t maxWatcherCandidates = 2 * tray::maxItems;
constexpr std::size_t maxRefreshOwners = 2 * tray::maxItems;
constexpr std::uint32_t doNotQueue = 4;
constexpr std::uint32_t primaryOwner = 1;
constexpr std::uint32_t nameExists = 3;
constexpr std::uint32_t alreadyOwner = 4;

using Bus = std::shared_ptr<sd_bus>;
using Slot = std::unique_ptr<sd_bus_slot, decltype([](sd_bus_slot* s) { sd_bus_slot_unref(s); })>;
using Message = std::unique_ptr<sd_bus_message, decltype([](sd_bus_message* m) { sd_bus_message_unref(m); })>;
using Reply = std::move_only_function<void(sd_bus_message*)>;
using Append = std::move_only_function<int(sd_bus_message*)>;

auto stale(ErrorOutcome outcome = ErrorOutcome::NotApplied) noexcept {
    return fail(ErrorCode::SNI_001, "Tray action target unavailable", {}, outcome);
}

auto busError(int number) noexcept {
    return fail(ErrorCode::DBUS_004, "Tray D-Bus request failed", number);
}

auto noMemory() noexcept { return fail(ErrorCode::CORE_003, "Tray resources exhausted"); }

void complete(TrayService::Completion callback, Result<void> result) noexcept {
    try {
        if (callback) callback(std::move(result));
    } catch (...) {
        // Observers cannot unwind across the bus or lifecycle boundary.
    }
}

Result<void> checkReply(sd_bus_message* msg, const char* owner = nullptr) {
    if (sd_bus_message_is_method_error(msg, nullptr) > 0) return busError(sd_bus_message_get_errno(msg));
    const auto* sender = sd_bus_message_get_sender(msg);
    if (owner && (!sender || std::string_view(sender) != owner)) return invalidData();
    return {};
}

Result<void> emptyReply(sd_bus_message* msg, const char* owner) {
    auto result = checkReply(msg, owner);
    if (result && !hasSignature(msg, "")) return invalidData();
    return result;
}

Result<std::string> ownerReply(sd_bus_message* msg) {
    if (sd_bus_message_is_method_error(msg, "org.freedesktop.DBus.Error.NameHasNoOwner") > 0) {
        return std::string{};
    }
    if (auto result = checkReply(msg, daemon); !result) return std::unexpected(result.error());
    if (!hasSignature(msg, "s")) return invalidData();
    const auto value = readText(msg, 255);
    if (!value) return invalidData();
    std::string name(*value);
    if (!name.starts_with(':') || !tray::validName(name)) return invalidData();
    return name;
}

std::string registeredKey(const ItemKey& key) { return key.name + key.path; }

int registrationLimit(sd_bus_message* msg) noexcept {
    return sd_bus_reply_method_errorf(msg, SD_BUS_ERROR_LIMITS_EXCEEDED, "Tray registration limit reached");
}

} // namespace

struct TrayService::State : std::enable_shared_from_this<State> {
    struct Record {
        std::uint64_t token = 0;
        std::string owner;
        TrayEntry entry;
        Slot lookup;
        Slot read;
        core::TimerHandle refresh;
        std::uint64_t menuGeneration = 0;
        std::optional<std::uint32_t> menuRevision;
        bool dirty = false;
    };

    struct Registration {
        Slot lookup;
        std::string sender;
        std::string name;
        Message request;
    };

    State(core::EventLoop& eventLoop, TrayOptions config)
        : loop(eventLoop), options(std::move(config)), hostName("org.kde.StatusNotifierHost-" +
            std::to_string(getpid())) {}

    void publish(LifecycleOperation operation = LifecycleOperation::Run) noexcept {
        const auto revision = ++publication;
        try {
            TrayState snapshot;
            snapshot.embeddedWatcher = embedded;
            if (registered && listReady) snapshot.availability = Availability::Available;
            core::HealthReport report;
            report.operation = operation;
            report.reason = watcherError;
            if (snapshot.availability == Availability::Available) report.state = LifecycleState::Ready;
            else report.state = LifecycleState::Unavailable;
            for (const auto& [key, record] : items) {
                if (record.entry.item || record.entry.itemError ||
                    record.entry.refreshState == TrayRefreshState::RateLimited) snapshot.entries.push_back(record.entry);
                if (!report.reason) report.reason = record.entry.itemError;
                if (!report.reason) report.reason = record.entry.menuError;
            }
            if (report.reason && (registered || !watcherOwner.empty() || !ownName.empty())) {
                report.state = LifecycleState::Degraded;
            }
            const auto previous = model.observable().snapshot().value;
            if (!previous || previous->availability != snapshot.availability ||
                previous->embeddedWatcher != snapshot.embeddedWatcher ||
                !std::ranges::equal(previous->entries, snapshot.entries, [](const auto& a, const auto& b) {
                    return a.item == b.item && a.menu == b.menu && a.itemError == b.itemError &&
                           a.menuError == b.menuError && a.refreshState == b.refreshState;
                })) (void)model.publish(std::move(snapshot));
            if (publication != revision) return;
            const auto old = health.observable().snapshot().value;
            if (!old || old->state != report.state || old->reason != report.reason ||
                old->operation != report.operation) (void)health.publish(report);
        } catch (const std::bad_alloc&) {
            (void)health.publish({LifecycleState::Degraded, ErrorCode::CORE_003, operation});
        }
    }

    Result<Slot> call(const dbus::Endpoint& endpoint, const char* method, Append append,
                      core::MonoTime deadline, Reply callback) {
        const auto now = core::monoNow();
        if (deadline <= now) return busError(ETIMEDOUT);
        if (!bus) return busError(ENOTCONN);
        try {
            sd_bus_message* raw = nullptr;
            int result = sd_bus_message_new_method_call(bus.get(), &raw, endpoint.destination.c_str(),
                endpoint.path.c_str(), endpoint.interface.c_str(), method);
            Message msg(raw);
            if (result >= 0) result = sd_bus_message_set_auto_start(raw, 0);
            if (result >= 0 && append) result = append(raw);
            if (result < 0) return busError(-result);
            auto handler = std::make_unique<Reply>(std::move(callback));
            const auto duration = std::chrono::ceil<std::chrono::microseconds>(
                deadline - now);
            sd_bus_slot* rawSlot = nullptr;
            result = sd_bus_call_async(bus.get(), &rawSlot, raw, receiveReply, handler.get(),
                                       static_cast<std::uint64_t>(duration.count()));
            Slot slot(rawSlot);
            if (result < 0) return busError(-result);
            result = sd_bus_slot_set_destroy_callback(rawSlot, destroyReply);
            if (result < 0) return busError(-result);
            (void)handler.release();
            if (!inPump && !arm()) return busError(EIO);
            return slot;
        } catch (const std::bad_alloc&) {
            return noMemory();
        }
    }

    static int receiveReply(sd_bus_message* msg, void* data, sd_bus_error*) noexcept {
        auto callback = std::move(*static_cast<Reply*>(data));
        try {
            callback(msg);
        } catch (...) {
            // Callbacks must not cross the C boundary.
        }
        return 0;
    }

    static void destroyReply(void* data) noexcept { delete static_cast<Reply*>(data); }

    Result<Slot> lookupOwner(const std::string& name, Reply reply) {
        return call({daemon, daemonPath, daemon}, "GetNameOwner", [&](auto* msg) {
            return sd_bus_message_append(msg, "s", name.c_str());
        }, core::deadlineAfter(timeout), std::move(reply));
    }

    Result<Slot> requestName(const std::string& name, Reply reply) {
        return call({daemon, daemonPath, daemon}, "RequestName", [&](auto* msg) {
            return sd_bus_message_append(msg, "su", name.c_str(), doNotQueue);
        }, core::deadlineAfter(timeout), std::move(reply));
    }

    static Result<bool> acquired(sd_bus_message* msg) {
        if (auto result = checkReply(msg, daemon); !result) return std::unexpected(result.error());
        std::uint32_t value{};
        if (!hasSignature(msg, "u") || sd_bus_message_read(msg, "u", &value) <= 0 ||
            (value != primaryOwner && value != alreadyOwner && value != nameExists)) return invalidData();
        return value != nameExists;
    }

    bool arm() {
        const int events = sd_bus_get_events(bus.get());
        std::uint64_t us{};
        if (events < 0 || sd_bus_get_timeout(bus.get(), &us) < 0) return false;
        auto interest = core::ReadyMask::None;
        if ((events & POLLIN) != 0) interest = interest | core::ReadyMask::Read;
        if ((events & POLLOUT) != 0) interest = interest | core::ReadyMask::Write;
        if (!io || ioInterest != interest) {
            if (io) {
                if (!loop.modify(io, interest)) return false;
            } else {
                const auto fd = sd_bus_get_fd(bus.get());
                if (fd < 0) return false;
                auto handle = loop.watch(fd, interest, [weak = weak_from_this()](auto) {
                    if (auto self = weak.lock()) self->pump();
                });
                if (!handle) return false;
                io = std::move(*handle);
            }
            ioInterest = interest;
        }

        wake.cancel();
        if (us == UINT64_MAX && !moreWork) return true;
        const auto maximum = std::chrono::duration_cast<std::chrono::microseconds>(
            core::MonoTime::max().time_since_epoch()).count();
        const auto at = moreWork || us == 0 ? core::monoNow() :
            core::MonoTime(std::chrono::microseconds(std::min(us, static_cast<std::uint64_t>(maximum))));
        auto timer = loop.at(at, [weak = weak_from_this()] {
            if (auto self = weak.lock()) self->pump();
        });
        if (!timer) return false;
        wake = std::move(*timer);
        return true;
    }

    void pump() noexcept {
        auto current = bus;
        if (!current) return;
        inPump = true;
        try {
            for (unsigned i = 0; i < 32; ++i) {
                const auto result = sd_bus_process(current.get(), nullptr);
                if (bus != current) { inPump = false; return; }
                if (result < 0 || sd_bus_is_open(current.get()) <= 0) break;
                if (!handshake && sd_bus_is_ready(current.get()) > 0 && !installMatches()) break;
                moreWork = result > 0;
                if (!moreWork || i == 31) {
                    inPump = false;
                    if (arm()) return;
                    break;
                }
            }
        } catch (const std::bad_alloc&) {
        }
        inPump = false;
        disconnected();
    }

    void connect() noexcept {
        try {
            bus = dbus::detail::openBus({dbus::BusKind::Session, options.address});
            moreWork = true;
            if (bus && arm()) return;
        } catch (const std::bad_alloc&) {
        }
        disconnected();
    }

    void disconnected() noexcept {
        auto completion = reset();
        watcherError = ErrorCode::DBUS_001;
        if (active) {
            const auto now = core::monoNow();
            if (!retryUntil) retryUntil = now + 10min;
            backoff = std::min(backoff * 2, core::MonoDuration(30s));
            if (now + backoff < *retryUntil) {
                try {
                    auto timer = loop.at(now + backoff, [weak = weak_from_this()] {
                        if (auto self = weak.lock(); self && self->active) self->connect();
                    });
                    if (timer) retry = std::move(*timer);
                } catch (const std::bad_alloc&) {
                }
            }
        }
        publish();
        complete(std::move(completion), busError(ENOTCONN));
    }

    Completion reset() noexcept {
        io.cancel();
        wake.cancel();
        retry.cancel();
        setupDeadline.cancel();
        for (auto& match : matches) match.reset();
        exported.reset();
        hostRequest.reset();
        watcherQuery.reset();
        watcherRequest.reset();
        registerRequest.reset();
        listRequest.reset();
        listRetry.cancel();
        action.reset();
        actionToken = 0;
        items.clear();
        refreshRates.clear();
        hosts.clear();
        registrations.clear();
        bus.reset();
        ownName.clear();
        watcherOwner.clear();
        watcherError.reset();
        handshake = hostReady = watcherKnown = embedded = registered = listReady = listDirty = false;
        matchesReady = 0;
        return std::exchange(actionCompletion, {});
    }

    void deactivate(LifecycleOperation operation) noexcept {
        if (!std::exchange(active, false)) return;
        auto completion = reset();
        retryUntil.reset();
        backoff = 250ms;
        publish(operation);
        complete(std::move(completion), stale(ErrorOutcome::Unspecified));
    }

    bool installMatches() {
        const char* unique{};
        if (sd_bus_get_unique_name(bus.get(), &unique) < 0 || !unique) return false;
        ownName = unique;
        constexpr const char* rules[]{
            ("type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
             "interface='org.freedesktop.DBus',member='NameOwnerChanged'"),
            "type='signal',path='/StatusNotifierWatcher',interface='org.kde.StatusNotifierWatcher'",
            "type='signal',interface='org.kde.StatusNotifierItem'",
            "type='signal',interface='com.canonical.dbusmenu'",
        };
        for (std::size_t n = 0; n < matches.size(); ++n) {
            sd_bus_slot* match = nullptr;
            const auto result = sd_bus_add_match_async(bus.get(), &match, rules[n], receiveSignal,
                                                        matchInstalled, this);
            matches[n].reset(match);
            if (result < 0) return false;
        }
        auto timer = loop.after(timeout, [weak = weak_from_this()] {
            if (auto self = weak.lock()) self->disconnected();
        });
        if (!timer) return false;
        setupDeadline = std::move(*timer);
        handshake = true;
        return true;
    }

    static int matchInstalled(sd_bus_message* msg, void* data, sd_bus_error*) noexcept {
        auto& self = *static_cast<State*>(data);
        try {
            if (!emptyReply(msg, daemon)) { self.disconnected(); return 0; }
            if (++self.matchesReady == self.matches.size()) self.startHost();
        } catch (...) {
            self.disconnected();
        }
        return 0;
    }

    void startHost() {
        auto request = requestName(hostName, [this](auto* msg) {
            hostRequest.reset();
            const auto owned = acquired(msg);
            if (!owned || !*owned) {
                setupDeadline.cancel();
                watcherError = owned ? ErrorCode::DBUS_002 : owned.error().code;
                publish();
                return;
            }
            setupDeadline.cancel();
            retryUntil.reset();
            backoff = 250ms;
            hostReady = true;
            if (watcherKnown) {
                bindWatcher();
                publish();
                return;
            }
            auto query = lookupOwner(watcher, [this](auto* reply) {
                watcherQuery.reset();
                if (watcherKnown) return;
                const auto owner = ownerReply(reply);
                if (owner) changeWatcher(*owner);
                else { watcherError = owner.error().code; publish(); }
            });
            if (query) watcherQuery = std::move(*query);
            else { watcherError = query.error().code; publish(); }
        });
        if (request) hostRequest = std::move(*request);
        else { watcherError = request.error().code; publish(); }
    }

    void changeWatcher(std::string owner) {
        watcherQuery.reset();
        if (watcherKnown && watcherOwner == owner) return;
        watcherKnown = true;
        watcherOwner = std::move(owner);
        embedded = watcherOwner == ownName && options.allowEmbeddedWatcher;
        registerRequest.reset();
        listRequest.reset();
        listRetry.cancel();
        registered = listReady = listDirty = false;
        watcherError.reset();
        items.clear();
        hosts.clear();
        registrations.clear();
        action.reset();
        actionToken = 0;
        auto completion = std::exchange(actionCompletion, {});
        if (hostReady) bindWatcher();
        publish();
        complete(std::move(completion), stale(ErrorOutcome::Unspecified));
    }

    void bindWatcher() {
        if (watcherOwner.empty()) {
            if (options.allowEmbeddedWatcher && !watcherRequest) acquireWatcher();
            return;
        }
        if (embedded) {
            hosts.try_emplace(hostName, ownName);
            registered = listReady = true;
            emit("StatusNotifierHostRegistered");
            return;
        }
        const auto owner = watcherOwner;
        auto request = call({owner, watcherPath, watcher}, "RegisterStatusNotifierHost",
            [this](auto* msg) { return sd_bus_message_append(msg, "s", hostName.c_str()); },
            core::deadlineAfter(timeout), [this, owner](auto* msg) {
                registerRequest.reset();
                auto result = emptyReply(msg, owner.c_str());
                if (!result) { watcherError = result.error().code; publish(); return; }
                registered = true;
                refreshList();
            });
        if (request) registerRequest = std::move(*request);
        else watcherError = request.error().code;
    }

    void acquireWatcher() {
        if (!exported) {
            sd_bus_slot* slot{};
            const int result = sd_bus_add_object_vtable(bus.get(), &slot, watcherPath, watcher,
                                                         watcherVtable(), this);
            exported.reset(slot);
            if (result < 0) { watcherError = ErrorCode::DBUS_004; return; }
        }
        auto request = requestName(watcher, [this](auto* msg) {
            watcherRequest.reset();
            const auto owned = acquired(msg);
            if (!owned) { watcherError = owned.error().code; publish(); }
            else if (*owned && watcherOwner != ownName) changeWatcher(ownName);
            // An incumbent racing the request is reported by NameOwnerChanged.
        });
        if (request) watcherRequest = std::move(*request);
        else watcherError = request.error().code;
    }

    static int receiveSignal(sd_bus_message* msg, void* data, sd_bus_error*) noexcept {
        auto& self = *static_cast<State*>(data);
        try {
            const auto* sender = sd_bus_message_get_sender(msg);
            const auto* interface = sd_bus_message_get_interface(msg);
            const auto* member = sd_bus_message_get_member(msg);
            const auto* path = sd_bus_message_get_path(msg);
            if (!sender || !interface || !member || !path) return 0;
            const std::string_view object(path, strnlen(path, 257));
            if (object.size() > 256) return 0;
            const std::string_view from(sender), type(interface), signal(member);
            if (type == daemon && from == daemon && object == daemonPath && signal == "NameOwnerChanged") {
                self.ownerChanged(msg);
            } else if (type == watcher && from == self.watcherOwner && object == watcherPath &&
                       !self.embedded) {
                self.watcherSignal(msg, signal);
            } else if (type == itemInterface || type == menuInterface) {
                self.itemSignal(msg, from, object, signal, type == menuInterface);
            }
        } catch (const std::bad_alloc&) {
            self.watcherError = ErrorCode::CORE_003;
            self.publish();
        }
        return 0;
    }

    void ownerChanged(sd_bus_message* msg) {
        if (!hasSignature(msg, "sss")) { watcherError = ErrorCode::DBUS_003; publish(); return; }
        const auto name = readText(msg, 255);
        const auto old = readText(msg, 255);
        const auto next = readText(msg, 255);
        auto validOwner = [](std::string_view value) {
            return value.empty() || (value.starts_with(':') && sd_bus_service_name_is_valid(value.data()) > 0);
        };
        if (!name || !old || !next || sd_bus_service_name_is_valid(name->data()) <= 0 ||
            !validOwner(*old) || !validOwner(*next)) {
            watcherError = ErrorCode::DBUS_003;
            publish();
            return;
        }
        if (*name == watcher) { changeWatcher(std::string(*next)); return; }
        if (old->empty()) return;
        if (*name == hostName && *old == ownName) { disconnected(); return; }
        if (auto rate = refreshRates.find(*name); rate != refreshRates.end()) refreshRates.erase(rate);

        std::erase_if(registrations, [&](const auto& pair) {
            const auto& pending = pair.second;
            if (pending.sender == *name) return true;
            if (pending.name != *name) return false;
            (void)sd_bus_reply_method_errno(pending.request.get(), EACCES, nullptr);
            return true;
        });
        const bool hadHosts = !hosts.empty();
        std::erase_if(hosts, [&](const auto& pair) { return pair.first == *name || pair.second == *name; });
        if (embedded && hadHosts && hosts.empty()) emit("StatusNotifierHostUnregistered");
        bool removed = false;
        for (auto it = items.begin(); it != items.end();) {
            if (it->first.name == *name || it->second.owner == *name) {
                it = removeItem(it);
                removed = true;
            } else ++it;
        }
        if (!removed) return;
        auto completion = takeStaleAction();
        publish();
        complete(std::move(completion), stale(ErrorOutcome::Unspecified));
    }

    void watcherSignal(sd_bus_message* msg, std::string_view signal) {
        if (signal != "StatusNotifierItemRegistered" && signal != "StatusNotifierItemUnregistered") return;
        const auto value = hasSignature(msg, "s") ? readText(msg, 511) : invalidData();
        const auto key = value ? tray::itemKey(*value) : invalidData();
        if (!key) {
            invalidateList(ErrorCode::DBUS_003);
            queueListRefresh();
            return;
        }
        // A signal during Get may be newer than the returned property.
        if (listRequest) listDirty = true;
        else if (!listReady) queueListRefresh();
        if (signal == "StatusNotifierItemRegistered") {
            if (!addItem(*key)) watcherError = ErrorCode::SNI_002;
        } else if (auto found = items.find(*key); found != items.end()) {
            removeItem(found);
        }
        auto completion = takeStaleAction();
        publish();
        complete(std::move(completion), stale(ErrorOutcome::Unspecified));
    }

    void invalidateList(ErrorCode code) {
        listRequest.reset();
        listReady = listDirty = false;
        watcherError = code;
        items.clear();
        auto completion = takeStaleAction();
        publish();
        complete(std::move(completion), stale(ErrorOutcome::Unspecified));
    }

    void queueListRefresh() {
        if (listRetry || watcherOwner.empty() || embedded || !registered) return;
        auto timer = loop.after(refreshDelay, [weak = weak_from_this()] {
            if (auto self = weak.lock()) {
                self->listRetry.cancel();
                self->refreshList();
            }
        });
        if (timer) listRetry = std::move(*timer);
    }

    void refreshList() {
        if (listRequest) return;
        const auto owner = watcherOwner;
        auto request = call({owner, watcherPath, properties}, "Get", [](auto* msg) {
            return sd_bus_message_append(msg, "ss", watcher, "RegisteredStatusNotifierItems");
        }, core::deadlineAfter(timeout), [this, owner](auto* msg) {
            listRequest.reset();
            if (std::exchange(listDirty, false)) { queueListRefresh(); return; }
            if (auto result = checkReply(msg, owner.c_str()); !result) {
                invalidateList(result.error().code);
                return;
            }
            auto list = readList(msg);
            if (!list) { invalidateList(list.error().code); return; }
            // A partial list cannot establish that an existing item was removed.
            if (!list->truncated) {
                std::erase_if(items, [&](const auto& item) { return !list->items.contains(item.first); });
            }
            listReady = true;
            watcherError.reset();
            if (list->truncated) watcherError = ErrorCode::SNI_002;
            for (const auto& key : list->items) {
                if (!addItem(key)) watcherError = ErrorCode::SNI_002;
            }
            auto completion = takeStaleAction();
            publish();
            complete(std::move(completion), stale(ErrorOutcome::Unspecified));
        });
        if (request) listRequest = std::move(*request);
        else invalidateList(request.error().code);
    }

    struct WatcherList {
        std::set<ItemKey> items;
        bool truncated = false;
    };

    static Result<WatcherList> readList(sd_bus_message* msg) {
        if (!hasSignature(msg, "v") || sd_bus_message_enter_container(msg, 'v', "as") <= 0 ||
            sd_bus_message_enter_container(msg, 'a', "s") <= 0) return invalidData();
        WatcherList list;
        std::size_t count = 0;
        int end;
        while ((end = sd_bus_message_at_end(msg, 0)) == 0) {
            if (++count > maxWatcherCandidates) {
                list.truncated = true;
                return list;
            }
            auto value = readText(msg, 511);
            if (!value) return invalidData();
            auto key = tray::itemKey(*value);
            if (!key) return invalidData();
            list.items.insert(std::move(*key));
        }
        if (end < 0 || sd_bus_message_exit_container(msg) < 0 ||
            sd_bus_message_exit_container(msg) < 0) return invalidData();
        return list;
    }

    bool addItem(const ItemKey& key, const std::string& verifiedOwner = {}) {
        if (items.contains(key)) return true;
        const auto& owner = verifiedOwner.empty() ? key.name : verifiedOwner;
        if (owner.starts_with(':')) {
            if (!hasItemRoom(owner)) return false;
            auto& record = items.try_emplace(key).first->second;
            record.token = ++nextToken;
            record.owner = owner;
            refreshItem(key, record);
            return true;
        }
        // A watcher's unresolved aliases must not consume the verified registration slots.
        const auto pending = std::ranges::count_if(items, [](const auto& item) { return item.second.owner.empty(); });
        if (static_cast<std::size_t>(pending) >= maxWatcherCandidates) return false;
        auto candidate = items.try_emplace(key).first;
        candidate->second.token = ++nextToken;
        auto request = lookupOwner(key.name, [this, key](auto* msg) {
            auto found = items.find(key);
            if (found == items.end()) return;
            auto& current = found->second;
            current.lookup.reset();
            auto resolved = ownerReply(msg);
            if (!resolved) {
                watcherError = resolved.error().code;
                items.erase(found);
            } else if (resolved->empty()) items.erase(found);
            else if (!hasItemRoom(*resolved)) {
                items.erase(found);
                watcherError = ErrorCode::SNI_002;
            } else {
                current.owner = std::move(*resolved);
                refreshItem(key, current);
            }
            publish();
        });
        if (request) candidate->second.lookup = std::move(*request);
        else {
            watcherError = request.error().code;
            items.erase(candidate);
        }
        return true;
    }

    bool hasItemRoom(std::string_view owner) const noexcept {
        std::size_t total = 0, owned = 0;
        for (const auto& [key, record] : items) {
            if (record.owner.empty()) continue;
            ++total;
            if (record.owner == owner) ++owned;
        }
        return total < tray::maxItems && owned < tray::maxItemsPerOwner;
    }

    auto removeItem(std::map<ItemKey, Record>::iterator it) -> std::map<ItemKey, Record>::iterator {
        if (embedded) {
            auto key = registeredKey(it->first);
            auto next = items.erase(it);
            emit("StatusNotifierItemUnregistered", key.c_str());
            return next;
        }
        return items.erase(it);
    }

    bool consumeRefresh(const std::string& owner) {
        const auto now = core::monoNow();
        auto rate = refreshRates.find(owner);
        if (rate == refreshRates.end()) {
            // Keep depleted buckets after unregistration so re-registering cannot refill them.
            std::erase_if(refreshRates, [now](const auto& entry) {
                return entry.second.fullyRefilled(now);
            });
            if (refreshRates.size() >= maxRefreshOwners) return false;
            rate = refreshRates.try_emplace(owner, now).first;
        }
        return rate->second.tryConsume(now);
    }

    std::size_t availablePixmapBytes(const Record& target) const noexcept {
        std::size_t total = 0;
        std::size_t owned = 0;
        for (const auto& [key, record] : items) {
            // The new item replaces the target's previous pixels in the current snapshot.
            if (&record == &target || !record.entry.item) continue;
            const auto bytes = tray::pixmapBytes(*record.entry.item);
            total += bytes;
            if (record.owner == target.owner) owned += bytes;
        }
        // Admission keeps both sums within budget; saturate anyway rather than wrap.
        const auto trayLeft = total < tray::maxTrayPixmapBytes ? tray::maxTrayPixmapBytes - total : 0;
        const auto ownerLeft = owned < tray::maxOwnerPixmapBytes ? tray::maxOwnerPixmapBytes - owned : 0;
        return std::min(trayLeft, ownerLeft);
    }

    void refreshItem(const ItemKey& key, Record& record) {
        if (!consumeRefresh(record.owner)) {
            record.entry.refreshState = TrayRefreshState::RateLimited;
            queueItemRefresh(key, record, tray::refreshRefill);
            return;
        }
        record.entry.refreshState = TrayRefreshState::Normal;
        auto request = call({record.owner, key.path, properties}, "GetAll", [](auto* msg) {
            return sd_bus_message_append(msg, "s", itemInterface);
        }, core::deadlineAfter(timeout), [this, key](auto* msg) {
            auto found = items.find(key);
            if (found == items.end()) return;
            auto& current = found->second;
            current.read.reset();
            auto status = checkReply(msg, current.owner.c_str());
            auto item = status ? tray::parseItem(msg, current.token, availablePixmapBytes(current))
                               : std::unexpected(status.error());
            if (!item) {
                invalidateItem(current, item.error().code);
            } else {
                if (current.entry.item && current.entry.item->menuPath != item->menuPath) resetMenu(current);
                current.entry.item = std::make_shared<const TrayItem>(std::move(*item));
                current.entry.itemError.reset();
            }
            if (std::exchange(current.dirty, false)) queueItemRefresh(key, current);
            publish();
        });
        if (request) record.read = std::move(*request);
        else invalidateItem(record, request.error().code);
    }

    void queueItemRefresh(const ItemKey& key, Record& record, core::MonoDuration delay = refreshDelay) {
        if (record.read) { record.dirty = true; return; }
        if (record.refresh) return;
        auto timer = loop.after(delay, [weak = weak_from_this(), key] {
            auto self = weak.lock();
            if (!self) return;
            if (auto found = self->items.find(key); found != self->items.end()) {
                found->second.refresh.cancel();
                self->refreshItem(found->first, found->second);
                self->publish();
            }
        });
        if (timer) record.refresh = std::move(*timer);
    }

    static void invalidateMenu(Record& record, std::optional<ErrorCode> reason = {}) {
        ++record.menuGeneration;
        record.entry.menu.reset();
        record.entry.menuError = reason;
    }

    static void resetMenu(Record& record) {
        record.menuRevision.reset();
        invalidateMenu(record);
    }

    static void invalidateItem(Record& record, ErrorCode reason) {
        record.entry.item.reset();
        record.entry.itemError = reason;
        record.entry.refreshState = TrayRefreshState::Normal;
        resetMenu(record);
    }

    void itemSignal(sd_bus_message* msg, std::string_view sender, std::string_view path,
                    std::string_view member, bool menu) {
        const bool status = member == "NewStatus";
        const bool update = status || member == "NewIcon" || member == "NewTitle" ||
            member == "NewToolTip" || member == "NewAttentionIcon";
        if (!menu && !update) return;
        if (menu && member != "LayoutUpdated" && member != "ItemsPropertiesUpdated") return;
        std::optional<bool> valid;
        std::uint32_t revision{};
        std::int32_t parent{};
        auto checkSignal = [&] {
            if (!menu) return status ? hasSignature(msg, "s") && readText(msg).has_value() : hasSignature(msg, "");
            if (member == "LayoutUpdated") {
                return hasSignature(msg, "ui") && sd_bus_message_read(msg, "ui", &revision, &parent) > 0;
            }
            return tray::validMenuPropertiesUpdate(msg);
        };
        bool changed = false;
        for (auto& [key, record] : items) {
            if (record.owner != sender) continue;
            if (menu) {
                if (!record.entry.item || record.entry.item->menuPath != path) continue;
            } else if (key.path != path) continue;
            if (!valid.has_value()) valid = checkSignal();
            if (menu) {
                if (*valid && member == "LayoutUpdated" &&
                    (!record.menuRevision || tray::revisionAtLeast(revision, *record.menuRevision))) {
                    record.menuRevision = revision;
                }
                invalidateMenu(record, *valid ? std::optional<ErrorCode>{} : ErrorCode::DBUS_003);
            } else if (*valid) {
                queueItemRefresh(key, record);
                continue;
            } else {
                record.read.reset();
                record.refresh.cancel();
                record.dirty = false;
                invalidateItem(record, ErrorCode::DBUS_003);
            }
            changed = true;
        }
        if (changed) publish();
    }

    Record* findItem(std::uint64_t token) noexcept {
        for (auto& [key, record] : items) if (record.token == token) return &record;
        return nullptr;
    }

    Completion takeStaleAction() noexcept {
        if (actionToken == 0 || findItem(actionToken)) return {};
        action.reset();
        actionToken = 0;
        return std::exchange(actionCompletion, {});
    }

    Result<void> submit(std::uint64_t token, const char* method, const char* interface, Append append,
                        core::MonoTime deadline, Completion completion, bool load = false) {
        if (!completion || !method || !registered || !listReady) return stale();
        if (action) return busError(EBUSY);
        auto found = std::ranges::find_if(items, [token](const auto& pair) { return pair.second.token == token; });
        if (found == items.end() || !found->second.entry.item) return stale();
        auto& record = found->second;
        const bool menu = std::string_view(interface) == menuInterface;
        const auto& item = *record.entry.item;
        const auto& path = menu ? item.menuPath : found->first.path;
        if (path.empty() || (std::string_view(method) == "Activate" && item.itemIsMenu)) return stale();

        auto request = call({record.owner, path, interface}, method, std::move(append), deadline,
            [this, token, load, generation = record.menuGeneration](auto* msg) {
                action.reset();
                actionToken = 0;
                auto callback = std::exchange(actionCompletion, {});
                auto* current = findItem(token);
                Result<void> result = stale(ErrorOutcome::Unspecified);
                if (current && current->entry.item) {
                    try {
                        if (!load) result = emptyReply(msg, current->owner.c_str());
                        else if (generation == current->menuGeneration) result = acceptMenu(*current, msg);
                    } catch (const std::bad_alloc&) {
                        result = noMemory();
                    }
                }
                if (load) publish();
                complete(std::move(callback), std::move(result));
            });
        if (!request) return std::unexpected(request.error());
        action = std::move(*request);
        actionToken = token;
        actionCompletion = std::move(completion);
        if (load && record.entry.menu) {
            record.entry.menu.reset();
            publish();
        }
        return {};
    }

    Result<void> acceptMenu(Record& record, sd_bus_message* msg) {
        const auto status = checkReply(msg, record.owner.c_str());
        auto layout = status ? tray::parseMenu(msg) : std::unexpected(status.error());
        if (!layout) {
            invalidateMenu(record, layout.error().code);
            return std::unexpected(layout.error());
        }
        if (record.menuRevision && !tray::revisionAtLeast(layout->revision, *record.menuRevision)) {
            return stale();
        }
        record.menuRevision = layout->revision;
        layout->token = ++nextToken;
        record.entry.menu = std::make_shared<const TrayMenu>(std::move(*layout));
        record.entry.menuError.reset();
        return {};
    }

    static const sd_bus_vtable* watcherVtable() noexcept {
        static const sd_bus_vtable table[]{
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "", registerItem, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "", registerHost, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as", watcherProperty, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b", watcherProperty, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("ProtocolVersion", "i", watcherProperty, 0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
            SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
            SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
            SD_BUS_SIGNAL("StatusNotifierHostUnregistered", "", 0),
            SD_BUS_VTABLE_END,
        };
        return table;
    }

    static int watcherProperty(sd_bus*, const char*, const char*, const char* property, sd_bus_message* reply,
                               void* data, sd_bus_error*) noexcept {
        const auto& self = *static_cast<State*>(data);
        if (!self.embedded) return -ENXIO;
        try {
            const std::string_view name(property);
            if (name == "ProtocolVersion") return sd_bus_message_append(reply, "i", 0);
            if (name == "IsStatusNotifierHostRegistered") {
                return sd_bus_message_append(reply, "b", self.hosts.empty() ? 0 : 1);
            }
            int result = sd_bus_message_open_container(reply, 'a', "s");
            for (const auto& [key, record] : self.items) {
                if (result < 0) return result;
                result = sd_bus_message_append(reply, "s", registeredKey(key).c_str());
            }
            return result < 0 ? result : sd_bus_message_close_container(reply);
        } catch (const std::bad_alloc&) {
            return -ENOMEM;
        }
    }

    static int registerItem(sd_bus_message* msg, void* data, sd_bus_error*) noexcept {
        return static_cast<State*>(data)->receiveRegistration(msg, false);
    }

    static int registerHost(sd_bus_message* msg, void* data, sd_bus_error*) noexcept {
        return static_cast<State*>(data)->receiveRegistration(msg, true);
    }

    int receiveRegistration(sd_bus_message* msg, bool host) noexcept {
        if (!embedded) return -ENXIO;
        try {
            const auto arg = readText(msg, 256);
            const auto* sender = sd_bus_message_get_sender(msg);
            if (!arg || !sender) return -EINVAL;
            auto key = tray::itemKey(*arg, tray::KeySource::Registration, sender);
            if (!key || (host && arg->starts_with('/'))) return -EINVAL;
            const std::string verified(sender);
            if (key->name.starts_with(':')) {
                if (key->name != verified) return -EACCES;
                return acceptRegistration(msg, *key, verified, host);
            }
            if (registrations.size() >= tray::maxItems) return registrationLimit(msg);
            const auto pendingCount = std::ranges::count_if(registrations, [&](const auto& pending) {
                return pending.second.sender == verified;
            });
            if (static_cast<std::size_t>(pendingCount) >= tray::maxItemsPerOwner) return registrationLimit(msg);
            const auto id = ++nextToken;
            const auto name = key->name;
            auto request = lookupOwner(name, [this, id, key = std::move(*key), host](auto* reply) {
                auto pending = registrations.extract(id);
                if (pending.empty()) return;
                const auto& registration = pending.mapped();
                const auto owner = ownerReply(reply);
                auto* original = registration.request.get();
                const int result = owner && *owner == registration.sender ?
                    acceptRegistration(original, key, registration.sender, host) : -EACCES;
                if (result < 0) (void)sd_bus_reply_method_errno(original, -result, nullptr);
            });
            if (!request) return -EIO;
            registrations.emplace(id, Registration{std::move(*request), verified, name, Message(sd_bus_message_ref(msg))});
            return 1;
        } catch (const std::bad_alloc&) {
            return -ENOMEM;
        }
    }

    int acceptRegistration(sd_bus_message* msg, const ItemKey& key, const std::string& owner, bool host) {
        if (host) {
            if (hosts.size() >= tray::maxItems && !hosts.contains(key.name)) return -ENOSPC;
            if (hosts.try_emplace(key.name, owner).second) emit("StatusNotifierHostRegistered");
        } else if (!items.contains(key)) {
            if (!addItem(key, owner)) return registrationLimit(msg);
            emit("StatusNotifierItemRegistered", registeredKey(key).c_str());
        }
        const int result = sd_bus_reply_method_return(msg, "");
        publish();
        return result;
    }

    void emit(const char* signal, const char* key = nullptr) {
        if (key) {
            (void)sd_bus_emit_signal(bus.get(), watcherPath, watcher, signal, "s", key);
            (void)sd_bus_emit_properties_changed(bus.get(), watcherPath, watcher, "RegisteredStatusNotifierItems", nullptr);
        } else {
            (void)sd_bus_emit_signal(bus.get(), watcherPath, watcher, signal, "");
            (void)sd_bus_emit_properties_changed(bus.get(), watcherPath, watcher, "IsStatusNotifierHostRegistered", nullptr);
        }
    }

    core::EventLoop& loop;
    TrayOptions options;
    std::string hostName;
    core::Publisher<TrayState> model;
    core::Publisher<core::HealthReport> health;
    Bus bus;
    core::WatchHandle io;
    core::ReadyMask ioInterest = core::ReadyMask::None;
    core::TimerHandle wake, retry, setupDeadline, listRetry;
    std::array<Slot, 4> matches;
    Slot hostRequest, watcherQuery, watcherRequest, registerRequest, listRequest, exported, action;
    Completion actionCompletion;
    std::uint64_t actionToken = 0;
    std::uint64_t nextToken = 0;
    std::uint64_t publication = 0;
    std::map<ItemKey, Record> items;
    std::map<std::string, tray::OwnerRefreshRate, std::less<>> refreshRates;
    std::map<std::uint64_t, Registration> registrations;
    std::map<std::string, std::string, std::less<>> hosts;
    std::string ownName, watcherOwner;
    std::optional<ErrorCode> watcherError;
    std::optional<core::MonoTime> retryUntil;
    core::MonoDuration backoff = 250ms;
    std::size_t matchesReady = 0;
    bool initialized = false, closed = false, active = false;
    bool inPump = false, moreWork = false, handshake = false;
    bool hostReady = false, watcherKnown = false, embedded = false;
    bool registered = false, listReady = false, listDirty = false;
};

TrayService::TrayService(core::EventLoop& loop, TrayOptions options)
    : state_(std::make_shared<State>(loop, std::move(options))) {}

TrayService::~TrayService() { shutdown(); }

core::ModuleDescriptor TrayService::descriptor() const {
    return {.id = "tray", .version = "1", .configSchemaId = {},
            .requiredDependencies = {}, .optionalDependencies = {}, .requiredCapabilities = {},
            .optionalCapabilities = {}, .ownedResourceClasses = {"dbus-connection", "dbus-subscriptions"}};
}

Result<void> TrayService::initialize() {
    if (state_->closed) return stale();
    state_->initialized = true;
    return {};
}

Result<void> TrayService::activate() {
    auto self = state_;
    if (!self->initialized || self->closed) return stale();
    if (!std::exchange(self->active, true)) {
        self->publish(LifecycleOperation::Activate);
        if (self->active && !self->bus && !self->retry) self->connect();
    }
    return {};
}

void TrayService::deactivate() noexcept {
    auto self = state_;
    self->deactivate(LifecycleOperation::Deactivate);
}

void TrayService::shutdown() noexcept {
    auto self = state_;
    self->closed = true;
    self->deactivate(LifecycleOperation::Shutdown);
}

const core::Observable<core::HealthReport>& TrayService::health() const noexcept {
    return state_->health.observable();
}

const core::Observable<TrayState>& TrayService::state() const noexcept { return state_->model.observable(); }

core::ResourceUsage TrayService::resources() const noexcept {
    const auto& self = *state_;
    std::uint64_t count = 0;
    for (const auto& match : self.matches) if (match) ++count;
    for (const auto* slot : {&self.hostRequest, &self.watcherQuery, &self.watcherRequest,
                            &self.registerRequest, &self.listRequest, &self.exported, &self.action}) {
        if (*slot) ++count;
    }
    for (const auto& [key, record] : self.items) {
        if (record.lookup) ++count;
        if (record.read) ++count;
        if (record.refresh) ++count;
    }
    count += self.registrations.size();
    return {.fds = self.io ? 1u : 0u, .subscriptions = count};
}

Result<void> TrayService::invoke(std::uint64_t item, TrayGesture gesture, std::int32_t x, std::int32_t y,
                                 core::MonoTime deadline, Completion completion) {
    auto self = state_;
    const char* method = nullptr;
    switch (gesture) {
    case TrayGesture::Activate: method = "Activate"; break;
    case TrayGesture::SecondaryActivate: method = "SecondaryActivate"; break;
    case TrayGesture::ContextMenu: method = "ContextMenu"; break;
    }
    return self->submit(item, method, itemInterface, [x, y](auto* msg) {
        return sd_bus_message_append(msg, "ii", x, y);
    }, deadline, std::move(completion));
}

Result<void> TrayService::scroll(std::uint64_t item, std::int32_t delta, TrayScroll orientation,
                                 core::MonoTime deadline, Completion completion) {
    auto self = state_;
    if (orientation != TrayScroll::Horizontal && orientation != TrayScroll::Vertical) return stale();
    return self->submit(item, "Scroll", itemInterface, [delta, orientation](auto* msg) {
        return sd_bus_message_append(msg, "is", delta, orientation == TrayScroll::Horizontal ? "horizontal" : "vertical");
    }, deadline, std::move(completion));
}

Result<void> TrayService::loadMenu(std::uint64_t item, core::MonoTime deadline, Completion completion) {
    auto self = state_;
    return self->submit(item, "GetLayout", menuInterface, [](auto* msg) {
        return sd_bus_message_append(msg, "iias", 0, tray::maxMenuDepth, 5, "label", "enabled", "visible",
                                     "toggle-state", "type");
    }, deadline, std::move(completion), true);
}

Result<void> TrayService::click(std::uint64_t item, std::uint64_t menu, std::int32_t id,
                                std::uint32_t timestamp, core::MonoTime deadline, Completion completion) {
    auto self = state_;
    const auto* record = self->findItem(item);
    if (!record || !record->entry.menu || record->entry.menu->token != menu ||
        !tray::clickable(record->entry.menu->root, id)) return stale();
    return self->submit(item, "Event", menuInterface, [id, timestamp](auto* msg) {
        return sd_bus_message_append(msg, "isvu", id, "clicked", "i", 0, timestamp);
    }, deadline, std::move(completion));
}

} // namespace jgt::services
