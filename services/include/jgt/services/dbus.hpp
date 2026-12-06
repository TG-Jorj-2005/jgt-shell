#pragma once

#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <jgt/core/event_loop.hpp>
#include <jgt/core/observable.hpp>

struct sd_bus_message;
struct sd_bus;

namespace jgt::services::dbus {

namespace detail { struct Wire; }

enum class BusKind { Session, System };

struct BusOptions {
    BusKind kind;
    std::optional<std::string> address;
};

namespace detail {
// Shared by service clients and pipe-backed wire fixtures. The bus must be unstarted.
int startWithoutFds(sd_bus* bus) noexcept;
std::shared_ptr<sd_bus> openBus(const BusOptions& options);
}

struct BusStatus {
    bool ready = false;
    bool retrying = false;
    std::uint32_t failures = 0;
    std::optional<ErrorCode> reason;
};

struct Endpoint {
    std::string destination;
    std::string path;
    std::string interface;
};

enum class BasicType { Boolean, UInt32, Int64, Double, String };
using BasicValue = std::variant<bool, std::uint32_t, std::int64_t, double, std::string>;
using ReplyValues = std::vector<BasicValue>;

enum class PropertyType { Boolean, UInt32, Int64, Double, String, Profiles, Path, Paths, Byte, Bytes };
struct ObjectPath {
    std::string value;
    bool operator==(const ObjectPath&) const = default;
};
using ObjectPaths = std::vector<ObjectPath>;
using Bytes = std::vector<std::uint8_t>;
using PropertyValue = std::variant<bool, std::uint32_t, std::int64_t, double, std::string,
                                   std::vector<std::string>, ObjectPath, ObjectPaths, std::uint8_t, Bytes>;
using PropertySchema = std::map<std::string, PropertyType, std::less<>>;
using PropertyMap = std::map<std::string, PropertyValue, std::less<>>;

struct PropertyChanges {
    PropertyMap changed;
    std::vector<std::string> invalidated;
};

// All operations and handles belong to the owning loop thread. Stopping or losing the
// connection cancels its handles. Canceling a handle suppresses delivery of future
// callbacks, while a request already sent can still take effect remotely.
class BusConnection {
public:
    using Completion = std::move_only_function<void(Result<void>)>;
    using Reply = std::move_only_function<void(Result<ReplyValues>)>;
    // An empty string means the name is unowned. The initial result follows match installation.
    using OwnerChanged = std::move_only_function<void(Result<std::string>)>;
    using PropertiesReply = std::move_only_function<void(Result<PropertyMap>)>;
    using PropertyReply = std::move_only_function<void(Result<PropertyValue>)>;
    using PropertiesChanged = std::move_only_function<void(Result<PropertyChanges>)>;
    // Codecs borrow the message for the duration of the callback.
    using MessageReply = std::move_only_function<void(Result<sd_bus_message*>)>;
    using Encode = std::move_only_function<int(sd_bus_message*)>;

    BusConnection(core::EventLoop& loop, BusOptions options);
    ~BusConnection();
    BusConnection(const BusConnection&) = delete;
    BusConnection& operator=(const BusConnection&) = delete;

    Result<void> start();
    void stop() noexcept;
    const core::Observable<BusStatus>& status() const noexcept;
    std::size_t matchCount() const noexcept;
    unsigned fdCount() const noexcept;
    // Register a server object or send through the ready connection, then refresh loop interest.
    // The operation must be nonblocking and must not retain the borrowed bus pointer.
    Result<void> withNative(const std::function<int(sd_bus*)>& operation);

    Result<core::Subscription> call(const Endpoint&, const char* method,
                                    std::span<const BasicValue> arguments,
                                    std::span<const BasicType> replyTypes,
                                    core::MonoTime deadline, Reply callback);
    Result<core::Subscription> acquireName(const std::string& name, core::MonoTime deadline,
                                           Completion callback);
    Result<core::Subscription> watchOwner(const std::string& name, core::MonoTime deadline,
                                          OwnerChanged callback);
    // Use a verified unique owner as destination to pin requests and signals to one provider.
    Result<core::Subscription> getAll(const Endpoint&, const PropertySchema&,
                                      core::MonoTime deadline, PropertiesReply);
    Result<core::Subscription> get(const Endpoint&, const std::string& name, PropertyType,
                                   core::MonoTime deadline, PropertyReply);
    Result<core::Subscription> set(const Endpoint&, const std::string& name, const BasicValue&,
                                   core::MonoTime deadline, Completion);
    Result<core::Subscription> watchProperties(const Endpoint&, const PropertySchema&,
                                               PropertiesChanged, Completion installed);
    Result<core::Subscription> callMessage(const Endpoint&, const char* method, Encode,
                                           core::MonoTime deadline, MessageReply);
    // An empty destination matches unique senders; callers must check their owner allowlist.
    Result<core::Subscription> watchSignal(const Endpoint&, const char* member,
                                           MessageReply, Completion installed);

private:
    friend struct detail::Wire;
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace jgt::services::dbus
