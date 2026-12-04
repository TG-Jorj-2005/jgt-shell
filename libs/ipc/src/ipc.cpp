#include <jgt/ipc/ipc.hpp>

#include <array>
#include <cerrno>
#include <climits>
#include <span>
#include <cstring>
#include <deque>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::ipc {
namespace {

using os::UniqueFd;
using core::ReadyMask;
using namespace std::chrono;
constexpr std::size_t maxConnections = 16;
constexpr std::size_t maxPending = 8;
constexpr std::size_t headerBytes = 4;
constexpr auto malformed = ErrorCode::IPC_004;

Result<sockaddr_un> address(const os::XdgPaths& paths) {
    const auto& runtime = paths.path(os::XdgDir::Runtime);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (runtime.empty()) {
        return fail(ErrorCode::IPC_001, "Runtime directory is unavailable", ENOENT);
    }
    const auto path = (runtime / "ipc.sock").native();
    if (path.size() >= sizeof(addr.sun_path)) {
        return fail(ErrorCode::IPC_001, "IPC socket path is too long", ENAMETOOLONG);
    }
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    return addr;
}

bool sameUid(int fd) {
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &size) == 0 &&
        size == sizeof(credentials) && credentials.uid == ::getuid();
}

std::size_t frameSize(const char* header) {
    std::uint32_t size = 0;
    for (unsigned index = 0; index < headerBytes; ++index) {
        size |= static_cast<std::uint32_t>(static_cast<unsigned char>(header[index])) << (8 * index);
    }
    return size;
}

Result<std::string> encode(const Json& value, std::size_t cap) {
    auto bytes = value.dump(-1, ' ', false, Json::error_handler_t::strict);
    if (bytes.empty() || bytes.size() > cap) {
        return fail(malformed, "IPC frame size is invalid");
    }
    std::string frame(headerBytes, '\0');
    for (unsigned index = 0; index < headerBytes; ++index) {
        frame[index] = static_cast<char>((bytes.size() >> (8 * index)) & 255);
    }
    frame += bytes;
    return frame;
}

Json wireError(const Json& id, ErrorCode code) {
    return {{"id", id}, {"error", {{"code", errorInfo(code)->id}}}};
}

bool unsignedInteger(const Json& value) {
    return value.is_number_unsigned() || (value.is_number_integer() && value.get<std::int64_t>() >= 0);
}

bool validId(const Json& id) {
    return unsignedInteger(id) ||
        (id.is_string() && id.get_ref<const std::string&>().size() <= 128);
}

bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }

Result<void> waitFor(int fd, short events, core::MonoTime deadline) {
    for (;;) {
        const auto remaining = ceil<milliseconds>(deadline - core::MonoClock::now());
        if (remaining <= milliseconds::zero()) {
            return fail(ErrorCode::IPC_001, "IPC operation timed out", ETIMEDOUT);
        }
        pollfd waiter{fd, events, 0};
        const auto timeout = std::min<std::int64_t>(remaining.count(), INT_MAX);
        const int ready = ::poll(&waiter, 1, static_cast<int>(timeout));
        if (ready > 0) {
            return {};
        }
        if (ready < 0 && errno != EINTR) {
            return fail(ErrorCode::IPC_001, "IPC poll failed", errno);
        }
    }
}

Result<void> transfer(int fd, std::span<char> bytes, bool sending, core::MonoTime deadline) {
    while (!bytes.empty()) {
        if (auto ready = waitFor(fd, sending ? POLLOUT : POLLIN, deadline); !ready) {
            return ready;
        }
        const auto count = sending ? ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL)
                                   : ::recv(fd, bytes.data(), bytes.size(), 0);
        if (count < 0 && (wouldBlock() || errno == EINTR)) {
            continue;
        }
        if (count <= 0) {
            return fail(malformed, "IPC connection closed during transfer", count < 0 ? errno : 0);
        }
        bytes = bytes.subspan(static_cast<std::size_t>(count));
    }
    return {};
}

Result<Json> exchange(int fd, const Json& envelope, core::MonoTime deadline) {
    auto frame = encode(envelope, maxRequest);
    if (!frame) {
        return std::unexpected(frame.error());
    }
    if (auto sent = transfer(fd, *frame, true, deadline); !sent) {
        return std::unexpected(sent.error());
    }
    std::array<char, headerBytes> header{};
    if (auto read = transfer(fd, header, false, deadline); !read) {
        return std::unexpected(read.error());
    }
    const auto size = frameSize(header.data());
    if (size == 0 || size > maxResponse) {
        return fail(malformed, "IPC reply length is invalid");
    }
    std::string body(size, '\0');
    if (auto read = transfer(fd, body, false, deadline); !read) {
        return std::unexpected(read.error());
    }
    auto parsed = core::detail::BoundedJson::parse(body, 64);
    if (!parsed || !parsed->is_object()) {
        return fail(malformed, "IPC reply is malformed");
    }
    if (auto error = parsed->find("error"); error != parsed->end() && error->is_object() &&
        parsed->contains("id") && ((*parsed)["id"] == envelope["id"] ||
                                  ((*parsed)["id"].is_null() && envelope["method"] == "hello"))) {
        const auto code = error->find("code");
        if (code != error->end() && code->is_string()) {
            if (const auto event = errorCodeFromId(code->get_ref<const std::string&>())) {
                if ((*parsed)["id"].is_null() && *event != ErrorCode::IPC_005 &&
                    *event != ErrorCode::SEC_001) {
                    return fail(malformed, "IPC reply has no request ID");
                }
                return fail(*event, "IPC server returned an error");
            }
        }
        return fail(malformed, "IPC error reply is malformed");
    }
    if (!parsed->contains("id") || (*parsed)["id"] != envelope["id"] ||
        !parsed->contains("result") || parsed->size() != 2) {
        return fail(malformed, "IPC reply does not match the request");
    }
    return std::move((*parsed)["result"]);
}

} // namespace

struct Server::State {
    struct Peer {
        UniqueFd fd;
        core::WatchHandle watch;
        core::TimerHandle timer;
        std::array<char, headerBytes> header{};
        std::size_t headerUsed = 0;
        std::string body;
        std::size_t bodyUsed = 0;
        std::deque<std::string> output;
        std::size_t unread = 0;
        std::size_t outputOffset = 0;
        bool negotiated = false;
        bool closing = false;
        core::MonoTime last = core::MonoClock::now();
        std::optional<core::MonoTime> frameDeadline;
    };

    State(core::EventLoop& eventLoop, Methods allowed, ActionPolicy auth, RejectionSink sink, Timeouts limits)
        : loop(eventLoop), methods(std::move(allowed)), policy(std::move(auth)),
          rejected(std::move(sink)), timeouts(limits) {}

    ~State() {
        listenerWatch.cancel();
        peers.clear();
        struct stat status {};
        if (bound && ::lstat(addr.sun_path, &status) == 0 &&
            status.st_dev == device && status.st_ino == inode) {
            ::unlink(addr.sun_path);
        }
    }

    void report(ErrorCode code) const {
        if (rejected) {
            rejected(code);
        }
    }

    void refuse(int fd, ErrorCode code) const {
        report(code);
        auto frame = encode(wireError(nullptr, code), maxResponse);
        if (frame) {
            ::send(fd, frame->data(), frame->size(), MSG_NOSIGNAL);
        }
    }

    bool arm(int fd, Peer& peer) {
        auto deadline = peer.last + timeouts.idle;
        if (peer.frameDeadline) {
            deadline = std::min(deadline, *peer.frameDeadline);
        }
        auto timer = loop.at(deadline, [this, fd] {
            auto& current = peers.at(fd);
            const auto now = core::MonoClock::now();
            if (current.frameDeadline && now >= *current.frameDeadline) {
                report(malformed);
                peers.erase(fd);
            } else if (now >= current.last + timeouts.idle || !arm(fd, current)) {
                peers.erase(fd);
            }
        });
        if (!timer) {
            return false;
        }
        peer.timer = std::move(*timer);
        return true;
    }

    void acceptPeers() {
        for (std::size_t i = 0; i < maxConnections; ++i) {
            UniqueFd accepted(::accept4(listener.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
            if (!accepted) {
                return;
            }
            if (!sameUid(accepted.get())) {
                refuse(accepted.get(), ErrorCode::SEC_001);
                continue;
            }
            if (peers.size() == maxConnections) {
                refuse(accepted.get(), ErrorCode::IPC_005);
                continue;
            }
            const auto fd = accepted.get();
            auto& peer = peers.try_emplace(fd).first->second;
            peer.fd = std::move(accepted);
            auto watch = loop.watch(fd, ReadyMask::Read, [this, fd](ReadyMask ready) {
                auto found = peers.find(fd);
                if (found != peers.end() && !service(fd, found->second, ready)) {
                    peers.erase(found);
                }
            });
            if (!watch || !arm(fd, peer)) {
                peers.erase(fd);
                continue;
            }
            peer.watch = std::move(*watch);
        }
    }

    bool enqueue(Peer& peer, const Json& value) {
        auto encoded = encode(value, maxResponse);
        if (!encoded) {
            report(encoded.error().code);
            return false;
        }
        if (encoded->size() > maxResponse + headerBytes - peer.unread) {
            report(ErrorCode::IPC_005);
            return false;
        }
        peer.unread += encoded->size();
        peer.output.push_back(std::move(*encoded));
        return true;
    }

    bool reject(Peer& peer, const Json& id, ErrorCode code) {
        report(code);
        peer.closing = true;
        peer.frameDeadline.reset();
        return enqueue(peer, wireError(id, code));
    }

    bool dispatch(Peer& peer) {
        auto message = core::detail::BoundedJson::parse(peer.body, 64);
        if (!message || !message->is_object() || message->size() != 3 ||
            !message->contains("id") || !validId((*message)["id"]) ||
            !message->contains("method") || !(*message)["method"].is_string() ||
            !message->contains("params") || !(*message)["params"].is_object()) {
            return reject(peer, nullptr, malformed);
        }
        const auto& id = (*message)["id"];
        const auto& method = (*message)["method"].get_ref<const std::string&>();
        const auto& params = (*message)["params"];
        if (!peer.negotiated) {
            if (method != "hello") {
                return reject(peer, id, ErrorCode::IPC_003);
            }
            if (params.size() != 2 || !params.contains("min") || !params.contains("max") ||
                !unsignedInteger(params["min"]) || !unsignedInteger(params["max"]) ||
                params["min"] > params["max"]) {
                return reject(peer, id, malformed);
            }
            if (params["min"] > 1 || params["max"] < 1) {
                return reject(peer, id, ErrorCode::IPC_003);
            }
            peer.negotiated = true;
            return enqueue(peer, {{"id", id}, {"result", {{"version", 1}, {"protocol", protocol}}}});
        }
        const auto found = methods.find(method);
        if (found == methods.end() || method == "hello") {
            return reject(peer, id, malformed);
        }
        const auto classification = found->second.classification;
        if (classification != MethodClass::Query && (!policy || !policy(method, classification, params))) {
            report(ErrorCode::IPC_002);
            return enqueue(peer, wireError(id, ErrorCode::IPC_002));
        }
        auto result = found->second.handle(params);
        if (!result) {
            report(result.error().code);
            return enqueue(peer, wireError(id, result.error().code));
        }
        return enqueue(peer, {{"id", id}, {"result", std::move(*result)}});
    }

    bool readFrames(Peer& peer) {
        // Bound each callback to at most one pipeline of requests.
        for (std::size_t frames = 0; frames <= maxPending && !peer.closing;) {
            const bool readingHeader = peer.headerUsed < headerBytes;
            auto remaining = readingHeader ? std::span<char>(peer.header).subspan(peer.headerUsed)
                                           : std::span<char>(peer.body).subspan(peer.bodyUsed);
            const auto count = ::recv(peer.fd.get(), remaining.data(), remaining.size(), 0);
            if (count < 0) {
                return wouldBlock() || errno == EINTR;
            }
            if (count == 0) {
                if (peer.frameDeadline) {
                    report(malformed);
                    return false;
                }
                peer.closing = true;
                return !peer.output.empty();
            }
            if (peer.output.size() >= maxPending) {
                return reject(peer, nullptr, ErrorCode::IPC_005);
            }
            peer.last = core::MonoClock::now();
            if (!peer.frameDeadline) {
                peer.frameDeadline = peer.last + timeouts.partial;
            }
            if (readingHeader) {
                peer.headerUsed += static_cast<std::size_t>(count);
                if (peer.headerUsed == headerBytes) {
                    const auto size = frameSize(peer.header.data());
                    if (size == 0 || size > maxRequest) {
                        return reject(peer, nullptr, malformed);
                    }
                    peer.body.resize(size);
                }
            } else {
                peer.bodyUsed += static_cast<std::size_t>(count);
                if (peer.bodyUsed == peer.body.size()) {
                    if (!dispatch(peer)) {
                        return false;
                    }
                    ++frames;
                    peer.headerUsed = peer.bodyUsed = 0;
                    peer.body.clear();
                    peer.frameDeadline.reset();
                }
            }
        }
        return true;
    }

    bool flush(Peer& peer) {
        while (!peer.output.empty()) {
            const auto pending = std::string_view(peer.output.front()).substr(peer.outputOffset);
            const auto count = ::send(peer.fd.get(), pending.data(), pending.size(), MSG_NOSIGNAL);
            if (count < 0) {
                return wouldBlock() || errno == EINTR;
            }
            if (count == 0) {
                return false;
            }
            peer.last = core::MonoClock::now();
            peer.outputOffset += static_cast<std::size_t>(count);
            peer.unread -= static_cast<std::size_t>(count);
            if (peer.outputOffset == peer.output.front().size()) {
                peer.output.pop_front();
                peer.outputOffset = 0;
            }
        }
        return !peer.closing;
    }

    bool service(int fd, Peer& peer, ReadyMask ready) try {
        const auto now = core::MonoClock::now();
        if (peer.frameDeadline && now >= *peer.frameDeadline) {
            report(malformed);
            return false;
        }
        if (now >= peer.last + timeouts.idle || core::hasReady(ready, ReadyMask::Error)) {
            return false;
        }
        if (!peer.closing && (core::hasReady(ready, ReadyMask::Read) ||
                              core::hasReady(ready, ReadyMask::PeerClosed) ||
                              core::hasReady(ready, ReadyMask::Hangup)) && !readFrames(peer)) {
            return false;
        }
        if (!flush(peer)) {
            return false;
        }
        auto interest = peer.closing ? ReadyMask::None : ReadyMask::Read;
        if (!peer.output.empty()) {
            interest = interest | ReadyMask::Write;
        }
        return loop.modify(peer.watch, interest).has_value() && arm(fd, peer);
    } catch (const nlohmann::json::exception&) {
        report(malformed);
        return false;
    }

    core::EventLoop& loop;
    Methods methods;
    ActionPolicy policy;
    RejectionSink rejected;
    Timeouts timeouts;
    sockaddr_un addr{};
    std::optional<os::FileLock> lock;
    UniqueFd listener;
    core::WatchHandle listenerWatch;
    std::map<int, Peer> peers;
    dev_t device = 0;
    ino_t inode = 0;
    bool bound = false;
};

Server::Server(std::unique_ptr<State> state) : state_(std::move(state)) {}
Server::~Server() = default;

Result<std::unique_ptr<Server>> Server::start(core::EventLoop& loop, const os::XdgPaths& paths,
                                             Methods methods, ActionPolicy policy,
                                             RejectionSink rejected, Timeouts timeouts) {
    if (auto ready = paths.ensureDir(os::XdgDir::Runtime); !ready) {
        return std::unexpected(ready.error());
    }
    auto addr = address(paths);
    if (!addr) {
        return std::unexpected(addr.error());
    }
    auto state = std::make_unique<State>(loop, std::move(methods), std::move(policy),
                                         std::move(rejected), timeouts);
    state->addr = *addr;
    auto lock = os::FileLock::acquire(paths.path(os::XdgDir::Runtime), false);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    state->lock.emplace(std::move(*lock));
    const auto* socketAddress = reinterpret_cast<const sockaddr*>(&state->addr);
    struct stat status {};
    if (::lstat(addr->sun_path, &status) == 0) {
        if (!S_ISSOCK(status.st_mode) || status.st_uid != ::getuid() ||
            (status.st_mode & 0777) != 0600) {
            return fail(ErrorCode::SEC_001, "IPC socket path is unsafe");
        }
        UniqueFd probe(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        if (!probe || ::connect(probe.get(), socketAddress, sizeof(*addr)) == 0 ||
            errno != ECONNREFUSED || ::unlink(addr->sun_path) < 0) {
            return fail(ErrorCode::IPC_001, "IPC socket is already in use");
        }
    } else if (errno != ENOENT) {
        return fail(ErrorCode::IPC_001, "Could not inspect IPC socket path", errno);
    }
    state->listener.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!state->listener || ::bind(state->listener.get(), socketAddress, sizeof(*addr)) != 0 ||
        ::lstat(addr->sun_path, &status) != 0) {
        return fail(ErrorCode::IPC_001, "Could not bind IPC socket", errno);
    }
    state->device = status.st_dev;
    state->inode = status.st_ino;
    state->bound = true;
    if (::chmod(addr->sun_path, 0600) != 0 || ::listen(state->listener.get(), 32) != 0) {
        return fail(ErrorCode::IPC_001, "Could not secure or listen on IPC socket", errno);
    }
    auto watch = loop.watch(state->listener.get(), ReadyMask::Read,
                            [ptr = state.get()](ReadyMask ready) {
                                if (core::hasReady(ready, ReadyMask::Read)) {
                                    ptr->acceptPeers();
                                }
                            });
    if (!watch) {
        return std::unexpected(watch.error());
    }
    state->listenerWatch = std::move(*watch);
    return std::unique_ptr<Server>(new Server(std::move(state)));
}

Result<Json> request(const os::XdgPaths& paths, std::string_view method, const Json& params,
                     core::MonoDuration timeout) try {
    const auto deadline = core::deadlineAfter(timeout);
    auto addr = address(paths);
    if (!addr) {
        return std::unexpected(addr.error());
    }
    UniqueFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!fd) {
        return fail(ErrorCode::IPC_001, "Could not create IPC client socket", errno);
    }
    if (::connect(fd.get(), reinterpret_cast<const sockaddr*>(&*addr), sizeof(*addr)) != 0) {
        if (errno != EINPROGRESS) {
            return fail(ErrorCode::IPC_001, "Could not connect to IPC socket", errno);
        }
        if (auto ready = waitFor(fd.get(), POLLOUT, deadline); !ready) {
            return std::unexpected(ready.error());
        }
        int error = 0;
        socklen_t size = sizeof(error);
        if (::getsockopt(fd.get(), SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0) {
            return fail(ErrorCode::IPC_001, "IPC connection failed", error == 0 ? errno : error);
        }
    }
    if (!sameUid(fd.get())) {
        return fail(ErrorCode::SEC_001, "IPC server UID does not match");
    }
    auto hello = exchange(fd.get(), {{"id", 1}, {"method", "hello"},
                                    {"params", {{"min", 1}, {"max", 1}}}}, deadline);
    if (!hello) {
        return std::unexpected(hello.error());
    }
    if (!hello->is_object() || !hello->contains("version") || !unsignedInteger((*hello)["version"]) ||
        (*hello)["version"] != 1 || !hello->contains("protocol") || (*hello)["protocol"] != protocol) {
        return fail(ErrorCode::IPC_003, "IPC server did not negotiate version one");
    }
    return exchange(fd.get(), {{"id", 2}, {"method", method}, {"params", params}}, deadline);
} catch (const nlohmann::json::exception&) {
    return fail(malformed, "IPC JSON is invalid");
}

} // namespace jgt::ipc
