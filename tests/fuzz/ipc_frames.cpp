// The control socket accepts length-prefixed JSON frames from any process of the same user.
// The harness runs the real server on its own event-loop thread, in a private runtime
// directory, and sends each input as a raw byte stream on a fresh connection. It then checks
// that the server closes the connection after a half-close, that every reply is one
// well-formed frame holding a JSON object with an id and exactly one of result or error, that
// every error reply was also reported to the rejection callback, and that the policy never lets
// a sensitive method run.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/ipc/ipc.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

#include "fuzz_support.hpp"

namespace {

using jgt::ipc::Json;

class Harness {
public:
    Harness() {
        char pattern[] = "/tmp/jgt-fuzz-ipc-XXXXXX";
        JGT_FUZZ_CHECK(::mkdtemp(pattern) != nullptr);
        directory_ = pattern;
        // Only this process's environment changes; the live session's runtime directory is
        // never used.
        JGT_FUZZ_CHECK(::setenv("XDG_RUNTIME_DIR", pattern, 1) == 0);
        auto paths = jgt::os::XdgPaths::fromEnvironment();
        JGT_FUZZ_CHECK(paths.has_value());
        auto loop = jgt::os::EventLoop::create();
        JGT_FUZZ_CHECK(loop.has_value());
        loop_ = std::move(*loop);
        jgt::ipc::Methods methods{
            {"status", {jgt::ipc::MethodClass::Query, [](const Json&) -> jgt::Result<Json> {
                 return Json{{"ready", true}};
             }}},
            {"echo", {jgt::ipc::MethodClass::Action, [](const Json& params) -> jgt::Result<Json> {
                 return params;
             }}},
            {"secret", {jgt::ipc::MethodClass::Sensitive, [this](const Json&) -> jgt::Result<Json> {
                 sensitiveCalls_.fetch_add(1);
                 return Json{{"ran", true}};
             }}},
        };
        auto policy = [](std::string_view, jgt::ipc::MethodClass classification, const Json& params) {
            return classification == jgt::ipc::MethodClass::Action && params.contains("allow");
        };
        auto server = jgt::ipc::Server::start(*loop_, *paths, std::move(methods), policy,
                                              [this](jgt::ErrorCode) { rejections_.fetch_add(1); },
                                              {std::chrono::milliseconds(500), std::chrono::seconds(5)});
        JGT_FUZZ_CHECK(server.has_value());
        server_ = std::move(*server);
        socket_ = (paths->path(jgt::os::XdgDir::Runtime) / "ipc.sock").native();
        thread_ = std::thread([this] { (void)loop_->run(); });
    }

    ~Harness() {
        loop_->stop();
        thread_.join();
        server_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }

    jgt::os::UniqueFd connect() const {
        jgt::os::UniqueFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        JGT_FUZZ_CHECK(fd && socket_.size() < sizeof(address.sun_path));
        socket_.copy(address.sun_path, socket_.size());
        JGT_FUZZ_CHECK(::connect(fd.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
        return fd;
    }

    unsigned rejections() const noexcept { return rejections_.load(); }
    unsigned sensitiveCalls() const noexcept { return sensitiveCalls_.load(); }

private:
    std::filesystem::path directory_;
    std::string socket_;
    std::unique_ptr<jgt::core::EventLoop> loop_;
    std::unique_ptr<jgt::ipc::Server> server_;
    std::atomic<unsigned> rejections_{0};
    std::atomic<unsigned> sensitiveCalls_{0};
    std::thread thread_;
};

std::vector<Json> checkReplies(std::string_view bytes) {
    std::vector<Json> replies;
    while (!bytes.empty()) {
        JGT_FUZZ_CHECK(bytes.size() >= 4);
        std::size_t size = 0;
        for (unsigned i = 0; i < 4; ++i) {
            size |= static_cast<std::size_t>(static_cast<unsigned char>(bytes[i])) << (8 * i);
        }
        bytes.remove_prefix(4);
        JGT_FUZZ_CHECK(size > 0 && size <= jgt::ipc::maxResponse && size <= bytes.size());
        const auto reply = jgt::core::detail::BoundedJson::parse(bytes.substr(0, size), 64);
        JGT_FUZZ_CHECK(reply && reply->is_object() && reply->size() == 2 && reply->contains("id"));
        JGT_FUZZ_CHECK(reply->contains("result") != reply->contains("error"));
        bytes.remove_prefix(size);
        replies.push_back(std::move(*reply));
    }
    return replies;
}

constexpr std::string_view helloRequest = R"({"id":1,"method":"hello","params":{"min":1,"max":1}})";

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static Harness harness;
    const auto rejectionsBefore = harness.rejections();
    const auto fd = harness.connect();
    for (std::size_t sent = 0; sent < size;) {
        const auto count = ::send(fd.get(), data + sent, size - sent, MSG_NOSIGNAL);
        if (count <= 0) {
            break; // The server may close early on a malformed frame.
        }
        sent += static_cast<std::size_t>(count);
    }
    ::shutdown(fd.get(), SHUT_WR);
    std::string replies;
    char buffer[65536];
    // The server must close a half-closed peer promptly; five seconds without progress is a hang.
    // libFuzzer's timeout alarm interrupts poll, so EINTR retries with the remaining time.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (;;) {
        pollfd ready{fd.get(), POLLIN, 0};
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        const int polled = ::poll(&ready, 1, static_cast<int>(std::max<std::int64_t>(left.count(), 0)));
        if (polled < 0 && errno == EINTR) {
            continue;
        }
        JGT_FUZZ_CHECK(polled == 1);
        const auto count = ::recv(fd.get(), buffer, sizeof(buffer), 0);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        if (count == 0 || (count < 0 && errno == ECONNRESET)) {
            break;
        }
        JGT_FUZZ_CHECK(count > 0);
        replies.append(buffer, static_cast<std::size_t>(count));
        JGT_FUZZ_CHECK(replies.size() <= 64 * (jgt::ipc::maxResponse + 4));
    }
    const auto parsed = checkReplies(replies);
    // The server reports each error before it queues the reply, and before it closes the
    // connection, so every error reply seen here has already been reported.
    const auto errors = std::ranges::count_if(parsed, [](const Json& reply) { return reply.contains("error"); });
    JGT_FUZZ_CHECK(harness.rejections() - rejectionsBefore >= static_cast<unsigned>(errors));
    // The policy allows only Action methods, so a sensitive handler never runs.
    JGT_FUZZ_CHECK(harness.sensitiveCalls() == 0);
    // An input that opens with a valid handshake must get the handshake result first. This also
    // proves that the harness reaches the server rather than failing before dispatch.
    const auto input = jgt::fuzz::text(data, size);
    if (input.size() >= 4 + helloRequest.size() && static_cast<unsigned char>(input[0]) == helloRequest.size() &&
        input[1] == 0 && input[2] == 0 && input[3] == 0 && input.substr(4).starts_with(helloRequest)) {
        JGT_FUZZ_CHECK(!parsed.empty() && parsed.front().contains("result"));
        JGT_FUZZ_CHECK(parsed.front()["result"]["protocol"] == jgt::ipc::protocol);
    }
    return 0;
}
