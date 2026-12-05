#pragma once

#include <map>

#include <jgt/core/module.hpp>
#include <jgt/core/observable.hpp>
#include <jgt/diagnostics/logger.hpp>

namespace jgt::diagnostics {

enum class HealthState { Starting, Ready, Degraded, Unavailable, Recovering, Disabled, Failed };

constexpr HealthState toHealthState(core::LifecycleState state) noexcept {
    switch (state) {
    case core::LifecycleState::Starting: return HealthState::Starting;
    case core::LifecycleState::Ready: return HealthState::Ready;
    case core::LifecycleState::Degraded: return HealthState::Degraded;
    case core::LifecycleState::Unavailable: return HealthState::Unavailable;
    case core::LifecycleState::Recovering: return HealthState::Recovering;
    case core::LifecycleState::Disabled: return HealthState::Disabled;
    case core::LifecycleState::Failed: return HealthState::Failed;
    }
    return HealthState::Failed;
}

struct HealthReport {
    HealthState state = HealthState::Starting;
    std::optional<ErrorCode> reason;
    Operation operation = Operation::Initialize;
    std::uint32_t recoveryAttempt = 0;
    RecoveryResult recoveryResult = RecoveryResult::NotAttempted;
};

using HealthSnapshot = std::map<ModuleId, HealthReport>;

class HealthRegistry {
public:
    HealthRegistry();
    HealthRegistry(const HealthRegistry&) = delete;
    HealthRegistry& operator=(const HealthRegistry&) = delete;

    Result<core::Subscription> track(ModuleId module, const core::Observable<HealthReport>& source);
    const core::Observable<HealthSnapshot>& changes() const noexcept;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::diagnostics
