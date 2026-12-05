#include <cerrno>

#include <catch2/catch_test_macros.hpp>
#include <fcntl.h>
#include <sys/wait.h>

#include <jgt/os/event_loop.hpp>
#include <jgt/os/process.hpp>
#include <jgt/os/unique_fd.hpp>

using namespace jgt;
using namespace std::chrono_literals;

namespace {

void checkReaped(pid_t pid) {
    errno = 0;
    CHECK(::waitpid(pid, nullptr, WNOHANG) == -1);
    CHECK(errno == ECHILD);
}

void checkProcess(os::Process::Options options, std::string_view expected, int exitCode) {
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    std::string output;
    std::optional<Result<int>> status;
    auto spawned = os::Process::spawn(**loop, std::move(options), [&](auto bytes) {
        output.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }, [&](auto result) {
        status = std::move(result);
        (*loop)->stop();
    });
    REQUIRE(spawned);
    const auto pid = (*spawned)->pid();
    auto timer = (*loop)->at(core::deadlineAfter(2s), [&] { (*loop)->stop(); });
    REQUIRE(timer);
    REQUIRE((*loop)->run());
    REQUIRE(status);
    REQUIRE(*status);
    REQUIRE(WIFEXITED(**status));
    CHECK(WEXITSTATUS(**status) == exitCode);
    CHECK(output == expected);
    checkReaped(pid);
}

} // namespace

TEST_CASE("Process dispatches stdout before exit status and reaps children", "[process]") {
    checkProcess({{"/usr/bin/echo", "jgt-process"}, {}}, "jgt-process\n", 0);
    checkProcess({{"/usr/bin/false"}, {}}, "", 1);
}

TEST_CASE("Process uses only the explicit environment and closes inherited descriptors", "[process]") {
    checkProcess({{"/usr/bin/env"}, {"JGT_TEST=value", "__EGL_VENDOR_LIBRARY_FILENAMES=private"}},
                 "JGT_TEST=value\n", 0);
    const os::UniqueFd input(::open("/dev/null", O_RDONLY));
    REQUIRE(input);
    const os::UniqueFd inherited(::fcntl(input.get(), F_DUPFD, 100));
    REQUIRE(inherited);
    const auto path = "/proc/self/fd/" + std::to_string(inherited.get());
    checkProcess({{"/usr/bin/readlink", path}, {}}, "", 1);
}

TEST_CASE("Destroying Process kills and reaps a child that ignores SIGTERM", "[process]") {
    auto loop = os::EventLoop::create();
    REQUIRE(loop);
    std::string ready;
    auto spawned = os::Process::spawn(**loop, {{JGT_PROCESS_TEST_CHILD}, {}}, [&](auto bytes) {
        ready.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (ready == "ready") {
            (*loop)->stop();
        }
    }, {});
    REQUIRE(spawned);
    const auto pid = (*spawned)->pid();
    auto timer = (*loop)->at(core::deadlineAfter(2s), [&] { (*loop)->stop(); });
    REQUIRE(timer);
    REQUIRE((*loop)->run());
    REQUIRE(ready == "ready");
    REQUIRE(::waitpid(pid, nullptr, WNOHANG) == 0);
    const auto start = core::monoNow();
    spawned->reset();
    const auto elapsed = core::monoNow() - start;
    CHECK(elapsed >= 20ms);
    CHECK(elapsed < 1s);
    checkReaped(pid);
}
