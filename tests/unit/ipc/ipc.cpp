#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <jgt/ipc/ipc.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

#include "../os/test_directory.hpp"

namespace {

using namespace std::chrono_literals;
using jgt::ErrorCode;
using jgt::ipc::Json;
using jgt::os::UniqueFd;

static_assert(!std::is_copy_constructible_v<jgt::ipc::Server>);
static_assert(!std::is_copy_assignable_v<jgt::ipc::Server>);

constexpr std::string_view hello = R"({"id":1,"method":"hello","params":{"min":1,"max":1}})";

std::string header(std::size_t length) {
    std::string bytes(4, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<char>((length >> (8 * i)) & 0xff);
    }
    return bytes;
}

std::string frame(std::string_view payload) {
    return header(payload.size()).append(payload);
}

void sendBytes(int fd, std::string_view bytes) {
    REQUIRE(::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(bytes.size()));
}

struct Fixture {
    explicit Fixture(jgt::ipc::Timeouts timeouts = {}, bool startServer = true) {
        runtime.set(temp.path);
        auto resolved = jgt::os::XdgPaths::fromEnvironment();
        REQUIRE(resolved);
        paths = std::move(*resolved);
        auto created = jgt::os::EventLoop::create();
        REQUIRE(created);
        loop = std::move(*created);
        if (startServer) {
            start({{"status", {jgt::ipc::MethodClass::Query, [](const Json&) -> jgt::Result<Json> {
                return Json{{"ready", true}};
            }}}}, timeouts);
        }
    }

    void start(jgt::ipc::Methods methods, jgt::ipc::Timeouts timeouts = {},
               jgt::ipc::ActionPolicy policy = {}) {
        auto started = jgt::ipc::Server::start(*loop, paths, std::move(methods),
            std::move(policy), [this](ErrorCode code) { rejections.push_back(code); }, timeouts);
        if (!started) {
            FAIL(started.error().message << " (errno " << started.error().systemError.value_or(0) << ')');
        }
        server = std::move(*started);
    }

    sockaddr_un address() const {
        const auto path = (paths.path(jgt::os::XdgDir::Runtime) / "ipc.sock").native();
        sockaddr_un socket{};
        socket.sun_family = AF_UNIX;
        REQUIRE(path.size() < sizeof(socket.sun_path));
        std::memcpy(socket.sun_path, path.c_str(), path.size() + 1);
        return socket;
    }

    UniqueFd connect() const {
        UniqueFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        REQUIRE(fd);
        const auto address = this->address();
        REQUIRE(::connect(fd.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
        return fd;
    }

    void runUntilReadable(int fd) {
        bool readable = false;
        const auto watch = loop->watch(fd, jgt::core::ReadyMask::Read, [&](auto) {
            readable = true;
            loop->stop();
        });
        REQUIRE(watch);
        const auto deadline = loop->after(2s, [&] { loop->stop(); });
        REQUIRE(deadline);
        REQUIRE(loop->run());
        REQUIRE(readable);
    }

    jgt::test::TempDirectory temp;
    jgt::test::EnvironmentVariable runtime{"XDG_RUNTIME_DIR"};
    jgt::os::XdgPaths paths;
    std::unique_ptr<jgt::os::EventLoop> loop;
    std::vector<ErrorCode> rejections;
    std::unique_ptr<jgt::ipc::Server> server;
};

Json readReply(int fd) {
    std::array<char, 256> bytes{};
    const auto size = ::recv(fd, bytes.data(), bytes.size(), 0);
    REQUIRE(size > 4);
    const auto bodySize = static_cast<std::size_t>(size) - 4;
    CHECK(std::string_view(bytes.data(), 4) == header(bodySize));
    return Json::parse(bytes.data() + 4, bytes.data() + size);
}

void checkClosed(int fd) {
    char byte{};
    CHECK(::recv(fd, &byte, 1, 0) == 0);
}

} // namespace

TEST_CASE("IPC reassembles a split header and body", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    const auto bytes = frame(hello);
    sendBytes(client.get(), std::string_view(bytes).substr(0, 2));
    const auto middle = fixture.loop->after(10ms, [&] {
        char byte{};
        REQUIRE(::recv(client.get(), &byte, 1, 0) == -1);
        REQUIRE(errno == EAGAIN);
        sendBytes(client.get(), std::string_view(bytes).substr(2, 5));
    });
    const auto final = fixture.loop->after(30ms, [&] {
        char byte{};
        REQUIRE(::recv(client.get(), &byte, 1, 0) == -1);
        REQUIRE(errno == EAGAIN);
        sendBytes(client.get(), std::string_view(bytes).substr(7));
    });
    REQUIRE(middle);
    REQUIRE(final);
    fixture.runUntilReadable(client.get());
    const auto reply = readReply(client.get());
    CHECK(reply.at("id") == 1);
    CHECK(reply.at("result").at("version") == 1);
    CHECK(reply.at("result").at("protocol") == "jgt.ipc.v1");
    CHECK(fixture.rejections.empty());
}

TEST_CASE("IPC rejects an oversized length from the header alone", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    // Send no body. A reader must reject the announced length immediately.
    sendBytes(client.get(), header(jgt::ipc::maxRequest + 1));
    fixture.runUntilReadable(client.get());
    CHECK(readReply(client.get()).at("error").at("code") == "JGT-IPC-004");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_004});
    checkClosed(client.get());
}

TEST_CASE("IPC rejects incompatible hello versions", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    sendBytes(client.get(), frame(R"({"id":7,"method":"hello","params":{"min":2,"max":3}})"));
    fixture.runUntilReadable(client.get());
    const auto reply = readReply(client.get());
    CHECK(reply.at("id") == 7);
    CHECK(reply.at("error").at("code") == "JGT-IPC-003");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_003});
    checkClosed(client.get());
}

TEST_CASE("IPC negotiates hello against the full unsigned version range", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    sendBytes(client.get(), frame(R"({"id":1,"method":"hello","params":{"min":1,"max":18446744073709551615}})"));
    fixture.runUntilReadable(client.get());
    CHECK(readReply(client.get()).at("result").at("version") == 1);
}

TEST_CASE("IPC shutdown leaves a replacement runtime directory untouched", "[unit][ipc]") {
    Fixture fixture;
    namespace fs = std::filesystem;
    const auto directory = fixture.paths.path(jgt::os::XdgDir::Runtime);
    CHECK(fs::status(directory / "ipc.sock").permissions() ==
          (fs::perms::owner_read | fs::perms::owner_write));
    const auto moved = fixture.temp.path / "moved";
    fs::rename(directory, moved);
    REQUIRE(fs::create_directory(directory));
    fs::create_symlink(moved / "ipc.sock", directory / "ipc.sock");

    fixture.server.reset();
    CHECK_FALSE(fs::exists(moved / "ipc.sock"));
    CHECK(fs::is_symlink(directory / "ipc.sock"));
}

TEST_CASE("IPC startup refuses a preexisting symlink at the socket path", "[unit][ipc]") {
    Fixture fixture({}, false);
    namespace fs = std::filesystem;
    REQUIRE(fixture.paths.ensureDir(jgt::os::XdgDir::Runtime));
    const auto endpoint = fixture.paths.path(jgt::os::XdgDir::Runtime) / "ipc.sock";
    fs::create_symlink(fixture.temp.path, endpoint);
    const auto permissions = fs::status(fixture.temp.path).permissions();
    const auto started = jgt::ipc::Server::start(*fixture.loop, fixture.paths, {});
    REQUIRE_FALSE(started);
    CHECK(started.error().code == ErrorCode::SEC_001);
    CHECK(fs::is_symlink(endpoint));
    CHECK(fs::status(fixture.temp.path).permissions() == permissions);
}

TEST_CASE("IPC client rejects ambiguous reply envelopes", "[unit][ipc]") {
    const auto reply = GENERATE(
        R"({"id":1.0,"result":{"version":1,"protocol":"jgt.ipc.v1"}})",
        R"({"id":1,"error":{"code":"JGT-IPC-002"},"result":{}})");
    Fixture fixture({}, false);
    REQUIRE(fixture.paths.ensureDir(jgt::os::XdgDir::Runtime));
    const auto address = fixture.address();
    UniqueFd listener(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    REQUIRE(listener);
    const auto bound = ::bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    const auto bindError = errno;
    INFO("Unix socket bind errno " << bindError);
    REQUIRE(bound == 0);
    REQUIRE(::listen(listener.get(), 1) == 0);
    UniqueFd peer;
    const auto accepted = fixture.loop->watch(listener.get(), jgt::core::ReadyMask::Read, [&](auto) {
        peer.reset(::accept4(listener.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
        REQUIRE(peer);
        sendBytes(peer.get(), frame(reply));
    });
    REQUIRE(accepted);
    jgt::Result<Json> result;
    std::jthread client([&] {
        result = jgt::ipc::request(fixture.paths, "status", Json::object(), 250ms);
        fixture.loop->stop();
    });
    REQUIRE(fixture.loop->run());
    client.join();
    REQUIRE_FALSE(result);
    CHECK(result.error().code == ErrorCode::IPC_004);
}

TEST_CASE("IPC handler can stop the server during dispatch", "[unit][ipc]") {
    Fixture fixture({}, false);
    unsigned calls = 0;
    fixture.start({{"status", {jgt::ipc::MethodClass::Query, [&](const Json&) -> jgt::Result<Json> {
        ++calls;
        fixture.server.reset();
        return Json::object();
    }}}});
    const auto client = fixture.connect();
    sendBytes(client.get(), frame(hello) + frame(R"({"id":2,"method":"status","params":{}})"));
    fixture.runUntilReadable(client.get());
    CHECK(calls == 1);
    CHECK_FALSE(fixture.server);
    checkClosed(client.get());
}

TEST_CASE("IPC policy can stop the server without a late rejection callback", "[unit][ipc]") {
    Fixture fixture({}, false);
    unsigned policyCalls = 0;
    unsigned handlerCalls = 0;
    fixture.start({{"action", {jgt::ipc::MethodClass::Action, [&](const Json&) -> jgt::Result<Json> {
        ++handlerCalls;
        return Json::object();
    }}}}, {}, [&](auto, auto, const auto&) {
        ++policyCalls;
        fixture.server.reset();
        return false;
    });
    const auto client = fixture.connect();
    sendBytes(client.get(), frame(hello) + frame(R"({"id":2,"method":"action","params":{}})"));
    fixture.runUntilReadable(client.get());
    CHECK(policyCalls == 1);
    CHECK(handlerCalls == 0);
    CHECK(fixture.rejections.empty());
    checkClosed(client.get());
}

TEST_CASE("IPC accepts a same-UID client and dispatches its query", "[unit][ipc]") {
    Fixture fixture;
    jgt::Result<Json> result;
    std::jthread client([&] {
        result = jgt::ipc::request(fixture.paths, "status", Json::object(), 1s);
        fixture.loop->stop();
    });
    REQUIRE(fixture.loop->run());
    client.join();
    REQUIRE(result);
    CHECK(*result == Json{{"ready", true}});
    CHECK(fixture.rejections.empty());
}

TEST_CASE("IPC refuses a seventeenth connection", "[unit][ipc]") {
    Fixture fixture;
    std::vector<UniqueFd> accepted;
    for (std::size_t i = 0; i < 16; ++i) {
        accepted.push_back(fixture.connect());
        sendBytes(accepted.back().get(), frame(hello));
    }
    const auto excess = fixture.connect();
    fixture.runUntilReadable(excess.get());
    const auto reply = readReply(excess.get());
    CHECK(reply.at("id").is_null());
    CHECK(reply.at("error").at("code") == "JGT-IPC-005");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_005});
    checkClosed(excess.get());
}

TEST_CASE("IPC closes an idle connection", "[unit][ipc]") {
    constexpr auto idle = 30ms;
    Fixture fixture({.idle = idle});
    const auto client = fixture.connect();
    const auto start = jgt::core::monoNow();
    fixture.runUntilReadable(client.get());
    CHECK(jgt::core::monoNow() - start >= idle);
    checkClosed(client.get());
    CHECK(fixture.rejections.empty());
}

TEST_CASE("IPC drops an unread reply at the idle deadline while serving another peer", "[unit][ipc]") {
    constexpr auto idle = 300ms;
    const std::string payload(768 * 1024, 'x');
    Fixture fixture({}, false);
    auto dispatched = false;
    fixture.start({
        {"large", {jgt::ipc::MethodClass::Query, [&](const Json&) -> jgt::Result<Json> {
            dispatched = true;
            return Json(payload);
        }}},
    }, {.idle = idle});
    const auto slow = fixture.connect();
    const auto healthy = fixture.connect();
    const auto start = jgt::core::monoNow();
    sendBytes(slow.get(), frame(hello) + frame(R"({"id":2,"method":"large","params":{}})"));
    const auto probe = fixture.loop->after(40ms, [&] {
        REQUIRE(dispatched);
        pollfd state{slow.get(), POLLIN | POLLRDHUP, 0};
        REQUIRE(::poll(&state, 1, 0) == 1);
        CHECK((state.revents & (POLLIN | POLLRDHUP)) == POLLIN);
        sendBytes(healthy.get(), frame(hello));
    });
    bool replied = false;
    const auto healthyWatch = fixture.loop->watch(healthy.get(), jgt::core::ReadyMask::Read, [&](auto) {
        CHECK(readReply(healthy.get()).at("result").at("version") == 1);
        CHECK(jgt::core::monoNow() - start < idle);
        replied = true;
    });
    const auto slowWatch = fixture.loop->watch(slow.get(), jgt::core::ReadyMask::PeerClosed, [&](auto) {
        CHECK(jgt::core::monoNow() - start >= idle);
        fixture.loop->stop();
    });
    bool expired = false;
    const auto deadline = fixture.loop->after(2s, [&] {
        expired = true;
        fixture.loop->stop();
    });
    REQUIRE(probe);
    REQUIRE(healthyWatch);
    REQUIRE(slowWatch);
    REQUIRE(deadline);
    REQUIRE(fixture.loop->run());
    REQUIRE_FALSE(expired);
    CHECK(replied);
    std::array<char, 8192> buffer{};
    std::size_t delivered = 0;
    for (ssize_t count; (count = ::recv(slow.get(), buffer.data(), buffer.size(), 0)) != 0;) {
        REQUIRE(count > 0);
        delivered += static_cast<std::size_t>(count);
    }
    CHECK(delivered > 0);
    CHECK(delivered < payload.size());
    CHECK(fixture.rejections.empty());
}

TEST_CASE("IPC rejects malformed JSON", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    sendBytes(client.get(), frame("{"));
    fixture.runUntilReadable(client.get());
    CHECK(readReply(client.get()).at("error").at("code") == "JGT-IPC-004");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_004});
    checkClosed(client.get());
}

TEST_CASE("IPC delivers earlier replies when the stream ends inside a frame", "[unit][ipc]") {
    // Regression input from the ipc_frames fuzzer: two complete requests, one header byte of a
    // third, then end-of-stream. The cut frame is malformed, but the two replies still arrive.
    const auto streamEndsInFrame = GENERATE(true, false);
    Fixture fixture;
    const auto client = fixture.connect();
    std::string bytes = frame(hello) + frame(R"({"id":2,"method":"status","params":{}})");
    if (streamEndsInFrame) {
        bytes += '{';
    }
    sendBytes(client.get(), bytes);
    REQUIRE(::shutdown(client.get(), SHUT_WR) == 0);
    // Read until the server closes the connection; wait on the loop only while nothing is ready.
    std::string received;
    bool closed = false;
    for (int attempt = 0; attempt < 32 && !closed; ++attempt) {
        std::array<char, 512> chunk{};
        const auto size = ::recv(client.get(), chunk.data(), chunk.size(), 0);
        if (size == 0) {
            closed = true;
            continue;
        }
        if (size < 0) {
            REQUIRE(errno == EAGAIN);
            fixture.runUntilReadable(client.get());
            continue;
        }
        received.append(chunk.data(), static_cast<std::size_t>(size));
    }
    REQUIRE(closed);
    std::vector<Json> replies;
    for (std::string_view rest = received; !rest.empty();) {
        REQUIRE(rest.size() > 4);
        std::size_t size = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            size |= static_cast<std::size_t>(static_cast<unsigned char>(rest[i])) << (8 * i);
        }
        REQUIRE(rest.size() >= 4 + size);
        replies.push_back(Json::parse(rest.substr(4, size)));
        rest.remove_prefix(4 + size);
    }
    REQUIRE(replies.size() == 2);
    CHECK(replies[0].at("result").at("protocol") == "jgt.ipc.v1");
    CHECK(replies[1].at("id") == 2);
    CHECK(replies[1].at("result").at("ready") == true);
    CHECK(fixture.rejections == (streamEndsInFrame ? std::vector{ErrorCode::IPC_004} : std::vector<ErrorCode>{}));
}

TEST_CASE("IPC rejects a JSON frame with a raw NUL", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    std::string payload(hello);
    payload.append("\0tail", 5);
    sendBytes(client.get(), frame(payload));
    fixture.runUntilReadable(client.get());
    CHECK(readReply(client.get()).at("error").at("code") == "JGT-IPC-004");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_004});
}
