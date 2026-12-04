#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <string_view>
#include <thread>
#include <vector>

#include <sys/socket.h>
#include <sys/un.h>

#include <catch2/catch_test_macros.hpp>
#include <jgt/ipc/ipc.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

#include "../os/test_directory.hpp"

namespace {

using namespace std::chrono_literals;
using jgt::ErrorCode;
using jgt::ipc::Json;
using jgt::os::UniqueFd;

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
    explicit Fixture(jgt::ipc::Timeouts timeouts = {}) {
        runtime.set(temp.path);
        auto resolved = jgt::os::XdgPaths::fromEnvironment();
        REQUIRE(resolved);
        paths = std::move(*resolved);
        auto created = jgt::os::EventLoop::create();
        REQUIRE(created);
        loop = std::move(*created);
        auto started = jgt::ipc::Server::start(*loop, paths,
            {{"status", {jgt::ipc::MethodClass::Query, [](const Json&) -> jgt::Result<Json> {
                return Json{{"ready", true}};
            }}}}, {}, [this](ErrorCode code) { rejections.push_back(code); }, timeouts);
        if (!started) {
            FAIL(started.error().message << " (errno " << started.error().systemError.value_or(0) << ')');
        }
        server = std::move(*started);
    }

    UniqueFd connect() const {
        UniqueFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        REQUIRE(fd);
        const auto path = (paths.path(jgt::os::XdgDir::Runtime) / "ipc.sock").native();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        REQUIRE(path.size() < sizeof(address.sun_path));
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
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

TEST_CASE("IPC rejects malformed JSON", "[unit][ipc]") {
    Fixture fixture;
    const auto client = fixture.connect();
    sendBytes(client.get(), frame("{"));
    fixture.runUntilReadable(client.get());
    CHECK(readReply(client.get()).at("error").at("code") == "JGT-IPC-004");
    CHECK(fixture.rejections == std::vector{ErrorCode::IPC_004});
    checkClosed(client.get());
}
