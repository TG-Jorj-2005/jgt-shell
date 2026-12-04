#include <chrono>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

using namespace std::chrono_literals;
using jgt::core::hasReady;
using jgt::core::monoNow;
using jgt::core::ReadyMask;
using jgt::os::EventLoop;
using jgt::os::UniqueFd;

TEST_CASE("Event loop dispatches timers in order and skips cancelled timers", "[unit]") {
    auto loop = EventLoop::create();
    REQUIRE(loop);
    std::vector<int> fired;
    const auto start = monoNow();
    auto cancelled = (*loop)->at(start + 1ms, [&] { fired.push_back(0); });
    REQUIRE(cancelled);
    cancelled->cancel();
    const auto second = (*loop)->at(start + 10ms, [&] {
        fired.push_back(2);
        (*loop)->stop();
    });
    const auto first = (*loop)->at(start + 5ms, [&] { fired.push_back(1); });
    REQUIRE(second);
    REQUIRE(first);
    REQUIRE((*loop)->run());
    CHECK(fired == std::vector<int>{1, 2});
}

TEST_CASE("Event loop wakes for a post from another thread and honors stop", "[unit]") {
    auto loop = EventLoop::create();
    REQUIRE(loop);
    const auto mainThread = std::this_thread::get_id();
    auto callbackThread = std::thread::id{};
    bool laterPostRan = false;
    bool accepted = false;
    const auto timeout = (*loop)->after(5s, [&] { (*loop)->stop(); });
    REQUIRE(timeout);
    std::jthread sender([&] {
        accepted = (*loop)->post([&] {
            callbackThread = std::this_thread::get_id();
            (*loop)->stop();
        }).has_value();
    });
    REQUIRE((*loop)->run());
    sender.join();
    CHECK(accepted);
    CHECK(callbackThread == mainThread);
    CHECK_FALSE((*loop)->post([&] { laterPostRan = true; }));
    CHECK_FALSE(laterPostRan);
}

TEST_CASE("Event loop reports readiness on a borrowed descriptor", "[unit]") {
    auto loop = EventLoop::create();
    REQUIRE(loop);
    int pipeEnds[2]{};
    REQUIRE(::pipe(pipeEnds) == 0);
    const UniqueFd reader(pipeEnds[0]);
    const UniqueFd writer(pipeEnds[1]);
    ReadyMask readiness = ReadyMask::None;
    char byte = '\0';
    ssize_t readBytes = 0;
    auto watch = (*loop)->watch(reader.get(), ReadyMask::Read, [&](ReadyMask ready) {
        readiness = ready;
        if (hasReady(ready, ReadyMask::Read)) {
            readBytes = ::read(reader.get(), &byte, 1);
        }
        (*loop)->stop();
    });
    REQUIRE(watch);
    const auto timeout = (*loop)->after(5s, [&] { (*loop)->stop(); });
    REQUIRE(timeout);
    REQUIRE(::write(writer.get(), "x", 1) == 1);
    REQUIRE((*loop)->run());
    watch->cancel();
    CHECK(hasReady(readiness, ReadyMask::Read));
    CHECK(readBytes == 1);
    CHECK(byte == 'x');
}
