#pragma once

#include "properties.hpp"

#include <systemd/sd-bus.h>

namespace jgt::services::dbus::detail {

// Internal extension for protocol-specific containers. The connection still owns all slots,
// validates senders, bounds outstanding operations, and enforces method deadlines.
struct Wire {
    using Append = std::move_only_function<int(sd_bus_message*)>;
    using Reply = std::move_only_function<void(Result<sd_bus_message*>)>;
    using Signal = std::move_only_function<void(sd_bus_message*)>;

    static Result<core::Subscription> call(BusConnection&, const Endpoint&, const char* method,
        core::MonoTime, Append, Reply);
    static Result<core::Subscription> watch(BusConnection&, const std::string& owner,
        const char* path, const char* interface, const char* member, Signal,
        BusConnection::Completion);
    static Result<core::TimerHandle> at(BusConnection&, core::MonoTime, core::Task);

    template<class Decode, class Callback>
    static auto decode(Decode parse, Callback callback) {
        return [parse = std::move(parse), callback = std::move(callback)]
               (Result<sd_bus_message*> message) mutable {
            if (!message) return callback(decltype(parse(*message))(std::unexpected(message.error())));
            auto result = [&]() -> decltype(parse(*message)) {
                try { return parse(*message); }
                catch (const std::bad_alloc&) {
                    return fail(ErrorCode::CORE_003, "D-Bus parser resources exhausted");
                }
            }();
            callback(std::move(result));
        };
    }
};

} // namespace jgt::services::dbus::detail
