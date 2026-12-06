#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <sys/types.h>

#include <nlohmann/json.hpp>
#include <jgt/core/event_loop.hpp>
#include <jgt/os/xdg.hpp>

namespace jgt::ipc {

using Json = nlohmann::json;
inline constexpr std::string_view protocol = "jgt.ipc.v1";
inline constexpr std::size_t maxRequest = 64 * 1024;
inline constexpr std::size_t maxResponse = 1024 * 1024;

enum class MethodClass { Query, Action, Sensitive };
using Handler = std::function<Result<Json>(const Json&)>;
struct Method {
    MethodClass classification;
    Handler handle;
    // Size of the full framed reply, including the envelope and length prefix.
    std::size_t replyLimit = maxResponse + 4;
    ErrorCode limitError = ErrorCode::IPC_004;
};
using Methods = std::map<std::string, Method, std::less<>>;
using ActionPolicy = std::function<bool(std::string_view, MethodClass, const Json&)>;
using RejectionSink = std::function<void(ErrorCode)>;

struct DisabledNamespace {
    std::string prefix;
    ErrorCode code;
};

struct Timeouts {
    core::MonoDuration partial = std::chrono::seconds(2);
    core::MonoDuration idle = std::chrono::seconds(30);
};

class Server {
public:
    // The loop must outlive the server. Handlers run synchronously on the loop
    // and must validate method-specific params before issuing any action.
    static Result<std::unique_ptr<Server>> start(core::EventLoop& loop, const os::XdgPaths& paths,
                                               Methods methods, ActionPolicy policy = {},
                                               RejectionSink rejected = {}, Timeouts timeouts = {},
                                               std::optional<DisabledNamespace> disabled = {});
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

private:
    struct State;
    explicit Server(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

// One timed connection, handshake and request. Socket absence/refusal is
// reported in systemError for callers that distinguish an offline shell.
// peerPid, if provided, is set from SO_PEERCRED only after a successful reply.
Result<Json> request(const os::XdgPaths& paths, std::string_view method,
                     const Json& params = Json::object(),
                     core::MonoDuration timeout = std::chrono::seconds(2), pid_t* peerPid = nullptr);

} // namespace jgt::ipc
