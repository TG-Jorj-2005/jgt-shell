#pragma once

#include <filesystem>

#include <jgt/core/event_loop.hpp>
#include <jgt/platform/compositor_adapter.hpp>

namespace jgt::niri {

struct NiriOptions {
    std::filesystem::path socketPath;
    std::size_t maxEventLine = 1024 * 1024;
    std::size_t maxReply = 4 * 1024 * 1024;
    core::MonoDuration requestTimeout = std::chrono::seconds(1);
    core::MonoDuration snapshotBarrier = std::chrono::seconds(2);
    core::MonoDuration backoffMin = std::chrono::milliseconds(500);
    core::MonoDuration backoffMax = std::chrono::seconds(30);
    double jitter = 0.2;
    std::uint32_t degradedAfter = 5;
    core::MonoDuration retryWindow = std::chrono::minutes(10);
    core::MonoDuration slowRetryDelay = std::chrono::minutes(1);
    std::size_t maxRequestsInFlight = 8;
    std::move_only_function<void(ErrorCode)> report;
    std::move_only_function<void(ErrorCode, unsigned, core::RecoveryOutcome)> recovery{};
};

Result<std::unique_ptr<platform::CompositorAdapter>> makeNiriAdapter(
    core::EventLoop& loop, NiriOptions options);

} // namespace jgt::niri
