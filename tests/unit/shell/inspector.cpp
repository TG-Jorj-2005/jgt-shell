#include "inspector.hpp"

#include <iostream>

#include <catch2/catch_test_macros.hpp>
#include <jgt/diagnostics/logger.hpp>
#include <jgt/ipc/detail/frame.hpp>
#include <jgt/os/timer_latency.hpp>

TEST_CASE("Inspector timer latency retains the last 1024 wakeups", "[inspector]") {
    jgt::os::TimerLatency latency;
    const auto empty = latency.summary();
    CHECK(empty.samples == 0);
    CHECK(empty.max == 0);
    latency.add(0);
    for (std::uint64_t value = 1; value <= 1024; ++value) latency.add(value);
    const auto full = latency.summary();
    CHECK(full.samples == 1024);
    CHECK(full.p50 == 512);
    CHECK(full.p95 == 973);
    CHECK(full.p99 == 1014);
    CHECK(full.max == 1024);

    for (std::size_t i = 0; i < jgt::os::TimerLatency::capacity; ++i) latency.add(7);
    CHECK(latency.summary().p99 == 7);
    CHECK(latency.summary().max == 7);
}

TEST_CASE("Inspector classifies proc fd link fixtures without retaining their names", "[inspector]") {
    using jgt::shell::descriptorType;
    using jgt::shell::DescriptorType;
    CHECK(descriptorType("socket:[1234]") == DescriptorType::Socket);
    CHECK(descriptorType("pipe:[5678]") == DescriptorType::Pipe);
    CHECK(descriptorType("/memfd:wayland-shm (deleted)") == DescriptorType::Memfd);
    CHECK(descriptorType("/dmabuf:display") == DescriptorType::Dmabuf);
    CHECK(descriptorType("anon_inode:[dmabuf]") == DescriptorType::Dmabuf);
    CHECK(descriptorType("anon_inode:[eventpoll]") == DescriptorType::Other);
    CHECK(descriptorType("/tmp/socket:[1234]") == DescriptorType::Other);
    CHECK(descriptorType("") == DescriptorType::Other);
}

TEST_CASE("Inspector reply cap includes the JSON envelope and frame header", "[inspector]") {
    using jgt::ipc::detail::encodeFrame;
    constexpr std::size_t cap = 256 * 1024;
    constexpr auto header = jgt::ipc::detail::frameHeaderBytes;
    jgt::ipc::Json envelope{{"id", 1}, {"result", ""}};
    const auto overhead = envelope.dump().size() + header;
    envelope["result"] = std::string(cap - overhead, 'a');
    const auto exact = encodeFrame(envelope, cap - header);
    REQUIRE(exact);
    CHECK(exact->size() == cap);
    envelope["result"].get_ref<std::string&>().back() = '\n';
    CHECK_FALSE(encodeFrame(envelope, cap - header));
}

TEST_CASE("Inspector diagnostic storage stays within its startup budget", "[inspector]") {
    jgt::diagnostics::Logger logger({.stderrSink = false});
    const auto without = logger.retainedBytes();
    const auto with = without + sizeof(jgt::os::TimerLatency);
    CHECK(jgt::diagnostics::Logger::ringCapacity <= 512 * 1024);
    CHECK(without < 5 * 1024 * 1024);
    CHECK(with < 5 * 1024 * 1024);
    std::cout << "Startup diagnostic storage (bytes): ring_capacity="
              << jgt::diagnostics::Logger::ringCapacity << ", inspect_off=" << without
              << ", inspect_on_with_timer=" << with << '\n';
}
