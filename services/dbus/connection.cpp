#include "properties.hpp"
#include "service_wire.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <poll.h>
#include <random>
#include <systemd/sd-bus.h>

namespace jgt::services::dbus {
namespace {

using namespace std::chrono_literals;
using RawCallback = std::move_only_function<void(sd_bus_message*)>;
using Message = std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)>;

constexpr const char* propertiesInterface = "org.freedesktop.DBus.Properties";
constexpr const char* daemon = "org.freedesktop.DBus";
constexpr const char* daemonPath = "/org/freedesktop/DBus";
constexpr std::size_t maxOperations = 128;
constexpr unsigned dispatchBudget = 32;

enum class RequestNameReply : std::uint32_t { PrimaryOwner = 1, Exists = 3, AlreadyOwner = 4 };

auto disconnected() noexcept {
    return fail(ErrorCode::DBUS_001, "D-Bus connection unavailable");
}

auto callFailed(int error) noexcept {
    return fail(ErrorCode::DBUS_004, "D-Bus operation failed", error);
}

auto exhausted() noexcept {
    return fail(ErrorCode::CORE_003, "D-Bus operation resources exhausted");
}

bool validIdentifier(const std::string& value, int (*check)(const char*)) noexcept {
    return value.size() <= detail::maxString && value.find('\0') == std::string::npos &&
           check(value.c_str()) > 0;
}

bool validOwner(const std::string& value) noexcept {
    return value.starts_with(':') && validIdentifier(value, sd_bus_service_name_is_valid);
}

bool validEndpoint(const Endpoint& endpoint) noexcept {
    return validIdentifier(endpoint.destination, sd_bus_service_name_is_valid) &&
           validIdentifier(endpoint.path, sd_bus_object_path_is_valid) &&
           validIdentifier(endpoint.interface, sd_bus_interface_name_is_valid);
}

Result<void> checkReply(sd_bus_message* message) noexcept {
    if (!message) return callFailed(ETIMEDOUT);
    if (sd_bus_message_is_method_error(message, nullptr) > 0) {
        return callFailed(sd_bus_message_get_errno(message));
    }
    return {};
}

Result<void> checkEmptyReply(sd_bus_message* message) noexcept {
    auto result = checkReply(message);
    if (result && !detail::hasSignature(message, "")) return detail::invalidData();
    return result;
}

Result<void> checkNameReply(sd_bus_message* message) noexcept {
    const auto alreadyOwned = [] { return fail(ErrorCode::DBUS_002, "D-Bus name already owned"); };
    if (auto result = checkReply(message); !result) {
        if (result.error().systemError == EEXIST) return alreadyOwned();
        return result;
    }
    std::uint32_t raw{};
    if (!detail::hasSignature(message, "u") || sd_bus_message_read(message, "u", &raw) <= 0) {
        return detail::invalidData();
    }
    switch (static_cast<RequestNameReply>(raw)) {
    case RequestNameReply::PrimaryOwner:
    case RequestNameReply::AlreadyOwner:
        return {};
    case RequestNameReply::Exists:
        return alreadyOwned();
    }
    return detail::invalidData();
}

template <class Decode, class Callback>
void deliver(sd_bus_message* message, Decode decode, Callback& callback) {
    using Outcome = decltype(decode(message));
    auto outcome = [&]() -> Outcome {
        if (auto result = checkReply(message); !result) return std::unexpected(result.error());
        try {
            return decode(message);
        } catch (const std::bad_alloc&) {
            return exhausted();
        }
    }();
    callback(std::move(outcome));
}

template <class Function>
Result<core::Subscription> admit(Function submit) {
    try {
        return submit();
    } catch (const std::bad_alloc&) {
        return exhausted();
    }
}

std::uint64_t timeLeft(core::MonoTime deadline) noexcept {
    const auto now = core::monoNow();
    if (deadline <= now) return 0;
    return static_cast<std::uint64_t>(std::chrono::ceil<std::chrono::microseconds>(deadline - now).count());
}

core::MonoTime busTime(std::uint64_t us) noexcept {
    const auto max = std::chrono::duration_cast<std::chrono::microseconds>(
        core::MonoTime::max().time_since_epoch());
    if (us >= static_cast<std::uint64_t>(max.count())) return core::MonoTime::max();
    return core::MonoTime(std::chrono::microseconds(us));
}

std::string defaultAddress(BusKind kind) {
    const bool session = kind == BusKind::Session;
    if (const char* address = secure_getenv(session ? "DBUS_SESSION_BUS_ADDRESS" : "DBUS_SYSTEM_BUS_ADDRESS")) {
        return address;
    }
    if (!session) return "unix:path=/run/dbus/system_bus_socket";
    const auto* runtime = secure_getenv("XDG_RUNTIME_DIR");
    if (!runtime || runtime[0] != '/') return {};
    // Escape the directory as a single D-Bus address value, including any delimiters.
    constexpr char hex[] = "0123456789abcdef";
    std::string address = "unix:path=";
    for (char c : std::string_view(runtime)) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '/') address += c;
        else address += {'%', hex[byte >> 4], hex[byte & 15]};
    }
    return address + "/bus";
}

} // namespace

int detail::startWithoutFds(sd_bus* bus) noexcept {
    const int result = sd_bus_negotiate_fds(bus, 0);
    return result < 0 ? result : sd_bus_start(bus);
}

std::shared_ptr<sd_bus> detail::openBus(const BusOptions& options) {
    const auto address = options.address ? *options.address : defaultAddress(options.kind);
    sd_bus* raw = nullptr;
    if (address.empty() || address.find('\0') != std::string::npos || sd_bus_new(&raw) < 0) return {};
    std::shared_ptr<sd_bus> bus(raw, sd_bus_close_unref);
    // Keep sd_bus_open_user's trust policy for the default session connection.
    const bool trusted = !options.address && options.kind == BusKind::Session;
    if (sd_bus_set_address(raw, address.c_str()) < 0 || sd_bus_set_bus_client(raw, 1) < 0 ||
        sd_bus_set_trusted(raw, trusted) < 0 || startWithoutFds(raw) < 0) return {};
    return bus;
}

struct BusConnection::Impl : std::enable_shared_from_this<Impl> {
    struct Operation : std::enable_shared_from_this<Operation> {
        Operation(std::weak_ptr<Impl> owner, std::uint64_t id, RawCallback handler)
            : connection(std::move(owner)), key(id), callback(std::move(handler)) {}

        void cancel() noexcept {
            timer.cancel();
            slot.reset();
        }

        static int reply(sd_bus_message* message, void* data, sd_bus_error*) noexcept {
            static_cast<Operation*>(data)->finish(message);
            return 0;
        }

        static int signal(sd_bus_message* message, void* data, sd_bus_error*) noexcept {
            auto operation = static_cast<Operation*>(data)->shared_from_this();
            invoke(operation->callback, message);
            return 0;
        }

        static int installed(sd_bus_message* message, void* data, sd_bus_error*) noexcept {
            auto operation = static_cast<Operation*>(data)->shared_from_this();
            if (!checkReply(message)) {
                if (auto bus = operation->connection.lock()) bus->cancel(operation->key);
            }
            invoke(operation->installation, message);
            operation->installation = {};
            return 0;
        }

        void finish(sd_bus_message* message) noexcept {
            auto operation = shared_from_this();
            if (auto owner = connection.lock()) owner->cancel(key);
            invoke(callback, message);
        }

        static void invoke(RawCallback& callback, sd_bus_message* message) noexcept {
            try {
                if (callback) callback(message);
            } catch (...) {
                // User callbacks may not unwind through sd-bus or the main loop.
            }
        }

        std::weak_ptr<Impl> connection;
        std::uint64_t key;
        RawCallback callback;
        RawCallback installation;
        std::unique_ptr<sd_bus_slot, decltype(&sd_bus_slot_unref)> slot{nullptr, sd_bus_slot_unref};
        core::TimerHandle timer;
        bool match = false;
    };

    Impl(core::EventLoop& eventLoop, BusOptions busOptions)
        : loop(eventLoop), options(std::move(busOptions)) {}

    void close() noexcept {
        dispatchTimer.cancel();
        wakeAt.reset();
        watch.cancel();
        watchedFd = -1;
        for (auto& [key, operation] : operations) operation->cancel();
        operations.clear();
        bus.reset();
    }

    void stop() noexcept {
        active = false;
        retryTimer.cancel();
        retrySince.reset();
        backoff = {};
        close();
        failures = 0;
        if (auto current = status.observable().snapshot().value;
            current && (current->ready || current->reason)) (void)status.publish(BusStatus{});
    }

    void connect() noexcept {
        try {
            bus = detail::openBus(options);
            if (bus && refresh(true)) return;
        } catch (const std::bad_alloc&) {
        }
        lost();
    }

    void lost() noexcept {
        close();
        if (!active) return;

        if (failures != std::numeric_limits<std::uint32_t>::max()) ++failures;
        const auto now = core::monoNow();
        if (!retrySince) retrySince = now;
        const auto limit = *retrySince + 10min;
        const bool retrying = now < limit && scheduleRetry(now, limit);
        (void)status.publish(BusStatus{false, retrying, failures, ErrorCode::DBUS_001});
    }

    bool scheduleRetry(core::MonoTime now, core::MonoTime limit) noexcept {
        const core::MonoDuration minimum = 500ms;
        const core::MonoDuration maximum = 30s;
        backoff = std::clamp(backoff * 2, minimum, maximum);
        const auto factor = std::uniform_real_distribution<double>(0.8, 1.2)(random);
        const auto delay = std::clamp(
            std::chrono::duration_cast<core::MonoDuration>(backoff * factor), minimum, maximum);
        try {
            auto timer = loop.at(std::min(now + delay, limit), [weak = weak_from_this(), limit] {
                if (auto self = weak.lock(); self && self->active) {
                    self->retryTimer.cancel();
                    if (core::monoNow() < limit) self->connect();
                    else (void)self->status.publish(BusStatus{false, false, self->failures, ErrorCode::DBUS_001});
                }
            });
            if (!timer) return false;
            retryTimer = std::move(*timer);
            return true;
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    bool refresh(bool continuation = false) {
        const int fd = sd_bus_get_fd(bus.get());
        const int events = sd_bus_get_events(bus.get());
        std::uint64_t timeout{};
        if (fd < 0 || events < 0 || sd_bus_get_timeout(bus.get(), &timeout) < 0) return false;
        core::ReadyMask mask = core::ReadyMask::None;
        if (events & POLLIN) mask = mask | core::ReadyMask::Read;
        if (events & POLLOUT) mask = mask | core::ReadyMask::Write;
        if (events & POLLPRI) mask = mask | core::ReadyMask::Priority;

        if (fd != watchedFd) {
            watch.cancel();
            auto registration = loop.watch(fd, mask, [weak = weak_from_this()](core::ReadyMask) {
                if (auto self = weak.lock()) self->pump();
            });
            if (!registration) return false;
            watch = std::move(*registration);
            watchedFd = fd;
            interest = mask;
        } else if (mask != interest) {
            if (!loop.modify(watch, mask)) return false;
            interest = mask;
        }

        std::optional<core::MonoTime> next;
        if (continuation || timeout == 0) next = core::monoNow();
        else if (timeout != UINT64_MAX) next = busTime(timeout);
        if (next == wakeAt) return true;
        dispatchTimer.cancel();
        wakeAt.reset();
        if (!next) return true;
        auto timer = loop.at(*next, [weak = weak_from_this()] {
            if (auto self = weak.lock()) {
                self->wakeAt.reset();
                self->pump();
            }
        });
        if (!timer) return false;
        dispatchTimer = std::move(*timer);
        wakeAt = next;
        return true;
    }

    void pump() noexcept {
        auto current = bus; // A callback may stop the connection during dispatch.
        if (!current) return;
        try {
            for (unsigned count = 0; count < dispatchBudget; ++count) {
                const int processed = sd_bus_process(current.get(), nullptr);
                if (bus != current) return;
                if (processed < 0 || sd_bus_is_open(current.get()) <= 0) break;
                const int busReady = sd_bus_is_ready(current.get());
                const bool wasReady = ready();
                if (busReady < 0 || (wasReady && busReady == 0)) break;
                if (!wasReady && busReady > 0) {
                    retrySince.reset();
                    backoff = {};
                    failures = 0;
                    (void)status.publish(BusStatus{true, false, 0, {}});
                    if (bus != current) return;
                }
                if (processed == 0) {
                    if (refresh()) return;
                    break;
                }
                if (count + 1 == dispatchBudget && refresh(true)) return;
            }
        } catch (const std::bad_alloc&) {
        }
        lost();
    }

    bool ready() const noexcept {
        const auto current = status.observable().snapshot().value;
        return bus && current && current->ready;
    }

    void cancel(std::uint64_t key) noexcept {
        if (auto entry = operations.extract(key); !entry.empty()) entry.mapped()->cancel();
    }

    template <class Register>
    Result<core::Subscription> track(RawCallback callback, RawCallback installed, Register registration) {
        if (!ready()) return disconnected();
        if (operations.size() >= maxOperations || nextKey == 0) return exhausted();
        const auto key = nextKey++;
        auto weak = weak_from_this();
        auto operation = std::make_shared<Operation>(weak, key, std::move(callback));
        operation->installation = std::move(installed);
        core::Subscription handle([weak, key]() noexcept {
            if (auto self = weak.lock()) self->cancel(key);
        });
        operations.emplace(key, operation);
        if (auto result = registration(*operation); !result) return std::unexpected(result.error());
        if (!refresh()) return exhausted();
        return handle;
    }

    template <class Append>
    Result<core::Subscription> request(const Endpoint& endpoint, const char* method, Append append,
                                       core::MonoTime deadline, RawCallback callback) {
        if (!ready()) return disconnected();
        if (!method || !validEndpoint(endpoint) || sd_bus_member_name_is_valid(method) <= 0) {
            return callFailed(EINVAL);
        }
        sd_bus_message* raw = nullptr;
        int result = sd_bus_message_new_method_call(bus.get(), &raw, endpoint.destination.c_str(),
            endpoint.path.c_str(), endpoint.interface.c_str(), method);
        Message message(raw, sd_bus_message_unref);
        if (result >= 0) result = sd_bus_message_set_auto_start(raw, 0);
        if (result >= 0) result = append(raw);
        if (result < 0) return callFailed(-result);
        if (endpoint.destination.starts_with(':')) {
            callback = [owner = endpoint.destination, next = std::move(callback)](sd_bus_message* reply) mutable {
                if (reply && sd_bus_message_is_method_error(reply, nullptr) == 0) {
                    const char* sender = sd_bus_message_get_sender(reply);
                    if (!sender || owner != sender) reply = nullptr;
                }
                next(reply);
            };
        }
        return track(std::move(callback), {}, [&](Operation& op) -> Result<void> {
            const auto timeout = timeLeft(deadline);
            if (!timeout) return callFailed(ETIMEDOUT);
            sd_bus_slot* slot = nullptr;
            const int sent = sd_bus_call_async(bus.get(), &slot, raw, Operation::reply, &op, timeout);
            op.slot.reset(slot);
            if (sent < 0) return callFailed(-sent);
            return {};
        });
    }

    Result<core::Subscription> match(const char* sender, const char* path, const char* interface,
                                    const char* member, RawCallback receive, RawCallback installed) {
        return track(std::move(receive), std::move(installed), [&](Operation& op) -> Result<void> {
            op.match = true;
            sd_bus_slot* slot = nullptr;
            const int result = sd_bus_match_signal_async(bus.get(), &slot, sender, path, interface,
                member, Operation::signal, Operation::installed, &op);
            op.slot.reset(slot);
            if (result < 0) return callFailed(-result);
            return {};
        });
    }

    core::EventLoop& loop;
    BusOptions options;
    core::Publisher<BusStatus> status;
    std::shared_ptr<sd_bus> bus;
    std::map<std::uint64_t, std::shared_ptr<Operation>> operations;
    std::uint64_t nextKey = 1;
    core::WatchHandle watch;
    int watchedFd = -1;
    core::ReadyMask interest = core::ReadyMask::None;
    core::TimerHandle dispatchTimer;
    std::optional<core::MonoTime> wakeAt;
    core::TimerHandle retryTimer;
    std::optional<core::MonoTime> retrySince;
    core::MonoDuration backoff{};
    std::minstd_rand random{static_cast<unsigned>(core::monoNow().time_since_epoch().count())};
    std::uint32_t failures = 0;
    bool active = false;
};

BusConnection::BusConnection(core::EventLoop& loop, BusOptions options)
    : impl_(std::make_shared<Impl>(loop, std::move(options))) {}

BusConnection::~BusConnection() { impl_->stop(); }

Result<void> BusConnection::start() {
    auto self = impl_;
    if (!self->active) {
        self->active = true;
        self->connect();
    }
    return {};
}

void BusConnection::stop() noexcept { auto self = impl_; self->stop(); }

const core::Observable<BusStatus>& BusConnection::status() const noexcept {
    return impl_->status.observable();
}

std::size_t BusConnection::matchCount() const noexcept {
    std::size_t count = 0;
    for (const auto& [id, operation] : impl_->operations) {
        if (operation->match) ++count;
    }
    return count;
}

unsigned BusConnection::fdCount() const noexcept { return impl_->watchedFd >= 0 ? 1 : 0; }

Result<void> BusConnection::withNative(const std::function<int(sd_bus*)>& operation) {
    auto self = impl_;
    if (!self->ready()) return disconnected();
    if (!operation) return callFailed(EINVAL);
    try {
        const int result = operation(self->bus.get());
        const bool armed = self->refresh();
        if (result < 0) return callFailed(-result);
        if (!armed) return exhausted();
        return {};
    } catch (const std::bad_alloc&) {
        return exhausted();
    }
}

Result<core::Subscription> BusConnection::call(const Endpoint& endpoint, const char* method,
    std::span<const BasicValue> arguments, std::span<const BasicType> types,
    core::MonoTime deadline, Reply callback) {
    if (!callback || arguments.size() > 16 || types.size() > 16) return callFailed(EINVAL);
    return admit([&] {
        return impl_->request(endpoint, method, [&](auto* message) {
            for (const auto& value : arguments) {
                if (int result = detail::appendBasic(message, value); result < 0) return result;
            }
            return 0;
        }, deadline, [types = std::vector<BasicType>(types.begin(), types.end()),
                      callback = std::move(callback)](auto* message) mutable {
            deliver(message, [&](auto* reply) { return detail::readReply(reply, types); }, callback);
        });
    });
}

Result<core::Subscription> BusConnection::callMessage(const Endpoint& endpoint, const char* method,
    Encode encode, core::MonoTime deadline, MessageReply callback) {
    if (!callback) return callFailed(EINVAL);
    return admit([&] {
        return impl_->request(endpoint, method, [&](auto* message) {
            return encode ? encode(message) : 0;
        }, deadline, [callback = std::move(callback)](auto* message) mutable {
            deliver(message, [](auto* reply) -> Result<sd_bus_message*> { return reply; }, callback);
        });
    });
}

Result<core::Subscription> BusConnection::watchSignal(const Endpoint& endpoint, const char* member,
    MessageReply callback, Completion installed) {
    if (!callback || !installed || !member ||
        !validIdentifier(endpoint.path, sd_bus_object_path_is_valid) ||
        !validIdentifier(endpoint.interface, sd_bus_interface_name_is_valid) ||
        (!endpoint.destination.empty() && !validOwner(endpoint.destination) && endpoint.destination != daemon) ||
        sd_bus_member_name_is_valid(member) <= 0) return callFailed(EINVAL);
    return admit([&] {
        const auto* sender = endpoint.destination.empty() ? nullptr : endpoint.destination.c_str();
        return impl_->match(sender, endpoint.path.c_str(), endpoint.interface.c_str(),
            member, [sender = endpoint.destination, callback = std::move(callback)](auto* message) mutable {
                const auto* actual = sd_bus_message_get_sender(message);
                if (actual && (sender.empty() ? actual[0] == ':' : sender == actual)) callback(message);
            }, [installed = std::move(installed)](auto* message) mutable {
                installed(checkEmptyReply(message));
            });
    });
}

Result<core::Subscription> BusConnection::acquireName(const std::string& name,
    core::MonoTime deadline, Completion callback) {
    if (!callback || name.starts_with(':') || !validIdentifier(name, sd_bus_service_name_is_valid)) {
        return callFailed(EINVAL);
    }
    return admit([&] {
        return impl_->track([callback = std::move(callback)](auto* message) mutable {
            callback(checkNameReply(message));
        }, {}, [&](Impl::Operation& op) -> Result<void> {
            if (!timeLeft(deadline)) return callFailed(ETIMEDOUT);
            auto timer = impl_->loop.at(deadline, [weak = op.weak_from_this()] {
                if (auto operation = weak.lock()) operation->finish(nullptr);
            });
            if (!timer) return std::unexpected(timer.error());
            op.timer = std::move(*timer);
            sd_bus_slot* slot = nullptr;
            const int result = sd_bus_request_name_async(impl_->bus.get(), &slot, name.c_str(), 0,
                                                        Impl::Operation::reply, &op);
            op.slot.reset(slot);
            if (result < 0) return callFailed(-result);
            return {};
        });
    });
}

Result<core::Subscription> BusConnection::watchOwner(const std::string& name,
    core::MonoTime deadline, OwnerChanged callback) {
    if (!callback || name.starts_with(':') || !validIdentifier(name, sd_bus_service_name_is_valid)) {
        return callFailed(EINVAL);
    }
    struct OwnerWatch {
        void publish(Result<std::string> owner) {
            if (!active) return;
            if (owner) {
                if (last == *owner) return;
                last = *owner;
            }
            callback(std::move(owner));
        }
        std::string name;
        OwnerChanged callback;
        std::optional<std::string> last;
        core::Subscription match;
        core::Subscription query;
        bool active = true;
        bool signaled = false;
    };

    return admit([&]() -> Result<core::Subscription> {
        auto watch = std::make_shared<OwnerWatch>();
        watch->name = name;
        watch->callback = std::move(callback);
        core::Subscription handle([watch]() noexcept {
            watch->active = false;
            watch->query.cancel();
            watch->match.cancel();
        });
        auto match = impl_->match(daemon, daemonPath, daemon, "NameOwnerChanged",
            [watch](auto* message) {
                if (!detail::hasSignature(message, "sss")) return;
                auto changedName = detail::readString(message);
                if (!changedName || *changedName != watch->name) return;
                auto previous = detail::readString(message);
                auto next = detail::readString(message);
                if (!previous || !next) return;
                std::string oldOwner(*previous);
                std::string newOwner(*next);
                if ((!oldOwner.empty() && !validOwner(oldOwner)) ||
                    (!newOwner.empty() && !validOwner(newOwner))) return;
                watch->signaled = true;
                watch->query.cancel();
                watch->publish(std::move(newOwner));
            },
            [watch, weak = std::weak_ptr(impl_), deadline](auto* installed) {
                if (!watch->active || watch->signaled) return;
                if (auto result = checkReply(installed); !result) {
                    watch->publish(std::unexpected(result.error()));
                    return;
                }
                auto impl = weak.lock();
                if (!impl) return;
                auto query = admit([&] {
                    return impl->request({daemon, daemonPath, daemon}, "GetNameOwner",
                        [&](auto* message) { return sd_bus_message_append(message, "s", watch->name.c_str()); },
                        deadline, [watch](auto* reply) {
                            watch->query.cancel();
                            if (!watch->active || watch->signaled) return;
                            if (reply && sd_bus_message_is_method_error(reply,
                                "org.freedesktop.DBus.Error.NameHasNoOwner") > 0) {
                                watch->publish(std::string{});
                                return;
                            }
                            auto notify = [&](auto result) { watch->publish(std::move(result)); };
                            deliver(reply, [](auto* message) -> Result<std::string> {
                                if (!detail::hasSignature(message, "s")) return detail::invalidData();
                                auto uniqueName = detail::readString(message);
                                if (!uniqueName) return detail::invalidData();
                                auto owner = std::string(*uniqueName);
                                if (!validOwner(owner)) return detail::invalidData();
                                return owner;
                            }, notify);
                        });
                });
                if (query) watch->query = std::move(*query);
                else watch->publish(std::unexpected(query.error()));
            });
        if (!match) return std::unexpected(match.error());
        watch->match = std::move(*match);
        return handle;
    });
}

Result<core::Subscription> BusConnection::getAll(const Endpoint& endpoint, const PropertySchema& schema,
    core::MonoTime deadline, PropertiesReply callback) {
    if (!callback) return callFailed(EINVAL);
    return admit([&] {
        return impl_->request({endpoint.destination, endpoint.path, propertiesInterface}, "GetAll",
            [&](auto* message) {
                if (!validIdentifier(endpoint.interface, sd_bus_interface_name_is_valid)) return -EINVAL;
                return sd_bus_message_append(message, "s", endpoint.interface.c_str());
            }, deadline, [schema, callback = std::move(callback)](auto* message) mutable {
                deliver(message, [&](auto* reply) -> Result<PropertyMap> {
                    if (!detail::hasSignature(reply, "a{sv}")) return detail::invalidData();
                    return detail::readProperties(reply, schema);
                }, callback);
            });
    });
}

Result<core::Subscription> BusConnection::get(const Endpoint& endpoint, const std::string& name,
    PropertyType type, core::MonoTime deadline, PropertyReply callback) {
    if (!callback) return callFailed(EINVAL);
    return admit([&] {
        return impl_->request({endpoint.destination, endpoint.path, propertiesInterface}, "Get",
            [&](auto* message) {
                if (!validIdentifier(endpoint.interface, sd_bus_interface_name_is_valid) ||
                    !validIdentifier(name, sd_bus_member_name_is_valid)) return -EINVAL;
                return sd_bus_message_append(message, "ss", endpoint.interface.c_str(), name.c_str());
            }, deadline, [type, callback = std::move(callback)](auto* message) mutable {
                deliver(message, [&](auto* reply) -> Result<PropertyValue> {
                    if (!detail::hasSignature(reply, "v")) return detail::invalidData();
                    return detail::readProperty(reply, type);
                }, callback);
            });
    });
}

Result<core::Subscription> BusConnection::set(const Endpoint& endpoint, const std::string& name,
    const BasicValue& value, core::MonoTime deadline, Completion callback) {
    if (!callback) return callFailed(EINVAL);
    return admit([&] {
        return impl_->request({endpoint.destination, endpoint.path, propertiesInterface}, "Set",
            [&](auto* message) {
                if (!validIdentifier(endpoint.interface, sd_bus_interface_name_is_valid) ||
                    !validIdentifier(name, sd_bus_member_name_is_valid)) return -EINVAL;
                const int appended = sd_bus_message_append(message, "ss", endpoint.interface.c_str(), name.c_str());
                return appended < 0 ? appended : detail::appendBasic(message, value, true);
            }, deadline, [callback = std::move(callback)](auto* message) mutable {
                callback(checkEmptyReply(message));
            });
    });
}

Result<core::Subscription> BusConnection::watchProperties(const Endpoint& endpoint,
    const PropertySchema& schema, PropertiesChanged callback, Completion installed) {
    if (!callback || !installed || !validEndpoint(endpoint) || !validOwner(endpoint.destination)) {
        return callFailed(EINVAL);
    }
    return admit([&] {
        return impl_->match(endpoint.destination.c_str(), endpoint.path.c_str(), propertiesInterface,
            "PropertiesChanged",
            [endpoint, schema, callback = std::move(callback)](auto* message) mutable {
                const char* sender = sd_bus_message_get_sender(message);
                if (!sender || endpoint.destination != sender) return;
                Result<std::optional<PropertyChanges>> changes;
                try {
                    changes = detail::readChanges(message, endpoint.interface, schema);
                } catch (const std::bad_alloc&) {
                    changes = exhausted();
                }
                if (!changes) callback(std::unexpected(changes.error()));
                else if (*changes) callback(std::move(**changes));
            }, [installed = std::move(installed)](auto* message) mutable {
                installed(checkEmptyReply(message));
            });
    });
}

Result<core::Subscription> detail::Wire::call(BusConnection& bus, const Endpoint& endpoint,
    const char* method, core::MonoTime deadline, Append append, Reply callback) {
    if (!callback || !validOwner(endpoint.destination)) return callFailed(EINVAL);
    return admit([&] {
        return bus.impl_->request(endpoint, method, [&](auto* msg) { return append ? append(msg) : 0; },
            deadline, [callback = std::move(callback)](auto* message) mutable {
                auto result = checkReply(message);
                if (result) callback(message);
                else callback(std::unexpected(result.error()));
            });
    });
}

Result<core::Subscription> detail::Wire::watch(BusConnection& bus, const std::string& owner,
    const char* path, const char* interface, const char* member, Signal receive,
    BusConnection::Completion installed) {
    if (!validOwner(owner) || !receive || !installed) return callFailed(EINVAL);
    return admit([&] {
        return bus.impl_->match(owner.c_str(), path, interface, member,
            [owner, receive = std::move(receive)](auto* message) mutable {
                const auto* sender = sd_bus_message_get_sender(message);
                if (sender && owner == sender) receive(message);
            }, [installed = std::move(installed)](auto* message) mutable {
                installed(checkEmptyReply(message));
            });
    });
}

Result<core::TimerHandle> detail::Wire::at(BusConnection& bus, core::MonoTime when, core::Task task) {
    return admit([&] { return bus.impl_->loop.at(when, std::move(task)); });
}

} // namespace jgt::services::dbus
