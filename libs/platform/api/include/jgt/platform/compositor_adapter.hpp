#pragma once

#include <algorithm>
#include <functional>

#include <jgt/core/module.hpp>
#include <jgt/platform/compositor.hpp>

namespace jgt::platform {

enum class CompositorLink { Connecting, Ready, Degraded, Recovering, Unavailable, Disabled };

struct CompositorCapabilities {
    std::vector<CompositorActionKind> actions;
    bool casts = false;
    bool overview = false;
    bool keyboardLayoutSwitching = false;

    bool supports(CompositorActionKind kind) const { return std::ranges::contains(actions, kind); }
    bool operator==(const CompositorCapabilities&) const = default;
};

struct CompositorStatus {
    CompositorLink link = CompositorLink::Unavailable;
    std::optional<ErrorCode> lastError;
    std::uint32_t consecutiveFailures = 0;
    std::uint64_t generation = 0;
    std::string compositorVersion;
    bool retriesSuspended = false;
    std::uint32_t recoveryAttempt = 0;
    core::RecoveryOutcome recovery = core::RecoveryOutcome::NotAttempted;
};

class CompositorAdapter {
public:
    using Completion = std::move_only_function<void(Result<void>)>;

    virtual ~CompositorAdapter() = default;
    // Use and destroy the adapter on the owning event loop thread.
    virtual const core::Observable<CompositorSnapshot>& state() const = 0;
    virtual const core::Observable<CompositorStatus>& status() const = 0;
    virtual const core::Observable<CompositorCapabilities>& capabilities() const = 0;
    // An immediate error means the request was not admitted.
    virtual Result<void> execute(CompositorAction action, Completion completion) = 0;
    virtual void outputsChanged() = 0;
    virtual void reconnectNow() = 0;
};

} // namespace jgt::platform
