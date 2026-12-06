#include <jgt/ipc/detail/frame.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <poll.h>
#include <span>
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
constexpr auto headerBytes = detail::frameHeaderBytes;
constexpr auto malformed = ErrorCode::IPC_004;
constexpr auto socketName = "ipc.sock";

Result<sockaddr_un> address(const os::XdgPaths& paths) {
    const auto& runtime = paths.path(os::XdgDir::Runtime);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (runtime.empty()) {
        return fail(ErrorCode::IPC_001, "Runtime directory is unavailable", ENOENT);
    }
    const auto path = (runtime / socketName).native();
    if (path.size() >= sizeof(addr.sun_path)) {
        return fail(ErrorCode::IPC_001, "IPC socket path is too long", ENAMETOOLONG);
    }
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    return addr;
}

bool privateDirectory(int fd) {
    struct stat status {};
    return ::fstat(fd, &status) == 0 && status.st_uid == ::getuid() &&
        (status.st_mode & 07777) == 0700;
}

bool sameFile(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

std::string descriptorPath(int fd) {
    return "/proc/self/fd/" + std::to_string(fd);
}

bool sameUid(int fd, pid_t* pid = nullptr) {
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0 ||
        size != sizeof(credentials) || credentials.uid != ::getuid()) return false;
    if (pid) *pid = credentials.pid;
    return true;
}

std::size_t frameSize(const char* header) {
    std::uint32_t size = 0;
    for (unsigned index = 0; index < headerBytes; ++index) {
        size |= static_cast<std::uint32_t>(static_cast<unsigned char>(header[index])) << (8 * index);
    }
    return size;
}

} // namespace

Result<std::string> detail::encodeFrame(const Json& value, std::size_t cap) {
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

namespace {

Json wireError(const Json& id, ErrorCode code, std::string_view message = {}) {
    Json error{{"code", errorInfo(code)->id}};
    if (!message.empty()) {
        error["message"] = message;
    }
    return {{"id", id}, {"error", std::move(error)}};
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
    auto frame = detail::encodeFrame(envelope, maxRequest);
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
    const auto id = parsed->find("id");
    const bool matchingId = id != parsed->end() && unsignedInteger(*id) && *id == envelope["id"];
    if (auto error = parsed->find("error"); error != parsed->end() && parsed->size() == 2 &&
        error->is_object() && (matchingId ||
            (id != parsed->end() && id->is_null() && envelope["method"] == "hello"))) {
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
    if (!matchingId || !parsed->contains("result") || parsed->size() != 2) {
        return fail(malformed, "IPC reply does not match the request");
    }
    return std::move((*parsed)["result"]);
}

} // namespace

struct Server::State : std::enable_shared_from_this<State> {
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

    State(core::EventLoop& eventLoop, Methods allowed, ActionPolicy auth, RejectionSink sink, Timeouts limits,
          std::optional<DisabledNamespace> disabledNamespace)
        : loop(eventLoop), methods(std::move(allowed)), policy(std::move(auth)),
          rejected(std::move(sink)), timeouts(limits), disabled(std::move(disabledNamespace)) {}

    ~State() {
        listenerWatch.cancel();
        peers.clear();
        struct stat status {};
        if (bound && ::fstatat(directory.get(), socketName, &status, AT_SYMLINK_NOFOLLOW) == 0 &&
            sameFile(status, socketIdentity)) {
            ::unlinkat(directory.get(), socketName, 0);
        }
    }

    void report(ErrorCode code) const {
        if (rejected) {
            rejected(code);
        }
    }

    void refuse(int fd, ErrorCode code) const {
        report(code);
        auto frame = detail::encodeFrame(wireError(nullptr, code), maxResponse);
        if (frame) {
            ::send(fd, frame->data(), frame->size(), MSG_NOSIGNAL);
        }
    }

    bool arm(int fd, Peer& peer) {
        auto deadline = peer.last + timeouts.idle;
        if (peer.frameDeadline) {
            deadline = std::min(deadline, *peer.frameDeadline);
        }
        auto timer = loop.at(deadline, [weak = weak_from_this(), fd] {
            const auto self = weak.lock();
            if (!self || self->stopping) {
                return;
            }
            auto& current = self->peers.at(fd);
            const auto now = core::MonoClock::now();
            if (current.frameDeadline && now >= *current.frameDeadline) {
                self->report(malformed);
                self->peers.erase(fd);
            } else if (now >= current.last + self->timeouts.idle || !self->arm(fd, current)) {
                self->peers.erase(fd);
            }
        });
        if (!timer) {
            return false;
        }
        peer.timer = std::move(*timer);
        return true;
    }

    void acceptPeers() {
        for (std::size_t i = 0; i < maxConnections && !stopping; ++i) {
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
            auto watch = loop.watch(fd, ReadyMask::Read, [weak = weak_from_this(), fd](ReadyMask ready) {
                const auto self = weak.lock();
                if (!self || self->stopping) {
                    return;
                }
                auto found = self->peers.find(fd);
                if (found != self->peers.end() && !self->service(fd, found->second, ready)) {
                    self->peers.erase(found);
                }
            });
            if (!watch || !arm(fd, peer)) {
                peers.erase(fd);
                continue;
            }
            peer.watch = std::move(*watch);
        }
    }

    bool enqueue(Peer& peer, const Json& value, std::size_t limit = maxResponse,
                 const Json* id = nullptr, ErrorCode limitError = malformed) {
        auto encoded = detail::encodeFrame(value, limit);
        if (!encoded && id) {
            encoded = detail::encodeFrame(wireError(*id, limitError), limit);
        }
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
                !unsignedInteger(params["min"]) || !unsignedInteger(params["max"])) {
                return reject(peer, id, malformed);
            }
            const auto min = params["min"].get<std::uint64_t>();
            const auto max = params["max"].get<std::uint64_t>();
            if (min > max) {
                return reject(peer, id, malformed);
            }
            if (min > 1 || max < 1) {
                return reject(peer, id, ErrorCode::IPC_003);
            }
            peer.negotiated = true;
            return enqueue(peer, {{"id", id}, {"result", {{"version", 1}, {"protocol", protocol}}}});
        }
        if (disabled && method.starts_with(disabled->prefix)) {
            return enqueue(peer, wireError(id, disabled->code));
        }
        const auto found = methods.find(method);
        if (found == methods.end() || method == "hello") {
            return reject(peer, id, malformed);
        }
        const auto classification = found->second.classification;
        const bool allowed = classification == MethodClass::Query ||
            (policy && policy(method, classification, params));
        if (stopping) {
            return false;
        }
        if (!allowed) {
            report(ErrorCode::IPC_002);
            return enqueue(peer, wireError(id, ErrorCode::IPC_002));
        }
        auto result = found->second.handle(params);
        if (stopping) {
            return false;
        }
        if (!result) {
            const auto& error = result.error();
            report(error.code);
            // Handler policy rejections carry a fixed, diagnostic-safe reason.
            const auto reason = error.code == ErrorCode::IPC_002 ? error.message : std::string_view{};
            return enqueue(peer, wireError(id, error.code, reason));
        }
        const auto limit = found->second.replyLimit;
        if (limit == maxResponse + headerBytes) {
            return enqueue(peer, {{"id", id}, {"result", std::move(*result)}});
        }
        return enqueue(peer, {{"id", id}, {"result", std::move(*result)}},
                       std::clamp(limit, headerBytes, maxResponse + headerBytes) - headerBytes,
                       &id, found->second.limitError);
    }

    bool readFrames(Peer& peer) {
        // Bound each callback to at most one pipeline of requests.
        for (std::size_t frames = 0; frames <= maxPending && !peer.closing && !stopping;) {
            const bool readingHeader = peer.headerUsed < headerBytes;
            auto remaining = readingHeader ? std::span<char>(peer.header).subspan(peer.headerUsed)
                                           : std::span<char>(peer.body).subspan(peer.bodyUsed);
            const auto count = ::recv(peer.fd.get(), remaining.data(), remaining.size(), 0);
            if (count < 0) {
                return wouldBlock() || errno == EINTR;
            }
            if (count == 0) {
                // A frame cut off by end-of-stream is malformed. Replies to the complete requests
                // before it are still delivered, as they are before a malformed-frame error.
                if (peer.frameDeadline) {
                    report(malformed);
                    peer.frameDeadline.reset();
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
        return !stopping;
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
    std::optional<DisabledNamespace> disabled;
    UniqueFd directory;
    std::optional<os::FileLock> lock;
    UniqueFd listener;
    core::WatchHandle listenerWatch;
    std::map<int, Peer> peers;
    struct stat socketIdentity {};
    bool bound = false;
    bool stopping = false;
};

Server::Server(std::shared_ptr<State> state) : state_(std::move(state)) {}
Server::~Server() { state_->stopping = true; }

Result<std::unique_ptr<Server>> Server::start(core::EventLoop& loop, const os::XdgPaths& paths,
                                             Methods methods, ActionPolicy policy,
                                             RejectionSink rejected, Timeouts timeouts,
                                             std::optional<DisabledNamespace> disabled) {
    if (auto ready = paths.ensureDir(os::XdgDir::Runtime); !ready) {
        return std::unexpected(ready.error());
    }
    auto addr = address(paths);
    if (!addr) {
        return std::unexpected(addr.error());
    }
    auto state = std::make_shared<State>(loop, std::move(methods), std::move(policy),
                                         std::move(rejected), timeouts, std::move(disabled));
    // Pin both directories before locking or touching the endpoint.
    constexpr int dirFlags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
    const auto& runtime = paths.path(os::XdgDir::Runtime);
    UniqueFd root(::open(runtime.parent_path().c_str(), dirFlags));
    if (!root || !privateDirectory(root.get())) {
        return fail(ErrorCode::SEC_001, "IPC runtime root is unsafe");
    }
    state->directory.reset(::openat(root.get(), runtime.filename().c_str(), dirFlags));
    const auto dir = state->directory.get();
    if (!state->directory || !privateDirectory(dir)) {
        return fail(ErrorCode::SEC_001, "IPC runtime directory is unsafe");
    }
    auto lock = os::FileLock::acquireAt(dir, false);
    if (!lock) {
        return std::unexpected(lock.error());
    }
    state->lock.emplace(std::move(*lock));
    const auto anchoredPath = descriptorPath(dir) + "/" + socketName;
    std::memset(addr->sun_path, 0, sizeof(addr->sun_path));
    std::memcpy(addr->sun_path, anchoredPath.c_str(), anchoredPath.size() + 1);
    const auto* socketAddress = reinterpret_cast<const sockaddr*>(&*addr);
    struct stat status {};
    if (::fstatat(dir, socketName, &status, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISSOCK(status.st_mode) || status.st_uid != ::getuid() ||
            (status.st_mode & 07777) != 0600) {
            return fail(ErrorCode::SEC_001, "IPC socket path is unsafe");
        }
        UniqueFd probe(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        if (!probe || ::connect(probe.get(), socketAddress, sizeof(*addr)) == 0 ||
            errno != ECONNREFUSED) {
            return fail(ErrorCode::IPC_001, "IPC socket is already in use");
        }
        struct stat stale {};
        if (::fstatat(dir, socketName, &stale, AT_SYMLINK_NOFOLLOW) != 0 ||
            !sameFile(stale, status) || ::unlinkat(dir, socketName, 0) != 0) {
            return fail(ErrorCode::IPC_001, "Could not remove stale IPC socket");
        }
    } else if (errno != ENOENT) {
        return fail(ErrorCode::IPC_001, "Could not inspect IPC socket path", errno);
    }
    state->listener.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!state->listener || ::bind(state->listener.get(), socketAddress, sizeof(*addr)) != 0) {
        return fail(ErrorCode::IPC_001, "Could not bind IPC socket", errno);
    }
    // O_PATH pins the socket inode. Changing its mode must never follow a
    // symlink substituted for the socket name.
    UniqueFd endpoint(::openat(dir, socketName, O_PATH | O_NOFOLLOW | O_CLOEXEC));
    if (!endpoint || ::fstat(endpoint.get(), &state->socketIdentity) != 0 ||
        !S_ISSOCK(state->socketIdentity.st_mode) || state->socketIdentity.st_uid != ::getuid()) {
        return fail(ErrorCode::SEC_001, "New IPC socket path is unsafe");
    }
    state->bound = true;
    if (::chmod(descriptorPath(endpoint.get()).c_str(), 0600) != 0 ||
        ::listen(state->listener.get(), 32) != 0) {
        return fail(ErrorCode::IPC_001, "Could not secure or listen on IPC socket", errno);
    }
    if (::fstatat(dir, socketName, &status, AT_SYMLINK_NOFOLLOW) != 0 ||
        !sameFile(status, state->socketIdentity)) {
        return fail(ErrorCode::SEC_001, "New IPC socket path changed");
    }
    auto watch = loop.watch(state->listener.get(), ReadyMask::Read,
                            [weak = std::weak_ptr<State>(state)](ReadyMask ready) {
                                if (auto self = weak.lock(); self && !self->stopping &&
                                    core::hasReady(ready, ReadyMask::Read)) {
                                    self->acceptPeers();
                                }
                            });
    if (!watch) {
        return std::unexpected(watch.error());
    }
    state->listenerWatch = std::move(*watch);
    return std::unique_ptr<Server>(new Server(std::move(state)));
}

Result<Json> request(const os::XdgPaths& paths, std::string_view method, const Json& params,
                     core::MonoDuration timeout, pid_t* peerPid) try {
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
    pid_t pid = 0;
    if (!sameUid(fd.get(), &pid)) {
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
    auto reply = exchange(fd.get(), {{"id", 2}, {"method", method}, {"params", params}}, deadline);
    if (reply && peerPid) *peerPid = pid;
    return reply;
} catch (const nlohmann::json::exception&) {
    return fail(malformed, "IPC JSON is invalid");
}

} // namespace jgt::ipc
