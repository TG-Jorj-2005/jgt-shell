#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <jgt/core/capabilities.hpp>
#include <jgt/core/time.hpp>

namespace jgt::core {

enum class LifecycleState { Starting, Ready, Degraded, Unavailable, Recovering, Disabled, Failed };
enum class LifecycleOperation { Initialize, Activate, Run, Deactivate, Shutdown, Restart };
enum class RecoveryOutcome { NotAttempted, Succeeded, Failed, Deferred };
enum class HealthCause { None, OptionalUnavailable, Dependency, Failure };

struct HealthReport {
    LifecycleState state = LifecycleState::Starting;
    std::optional<ErrorCode> reason;
    LifecycleOperation operation = LifecycleOperation::Initialize;
    std::uint32_t recoveryAttempt = 0;
    RecoveryOutcome recovery = RecoveryOutcome::NotAttempted;
    HealthCause cause = HealthCause::None;
};

struct ModuleDescriptor {
    std::string id;
    std::string version;
    std::string configSchemaId;
    std::vector<std::string> requiredDependencies;
    std::vector<std::string> optionalDependencies;
    std::vector<std::string> requiredCapabilities;
    std::vector<std::string> optionalCapabilities;
    std::vector<std::string> ownedResourceClasses;
};

struct ResourceUsage {
    std::uint64_t bytes = 0;
    std::uint64_t fds = 0;
    std::uint64_t threads = 0;
    std::uint64_t subscriptions = 0;
};

class Module {
public:
    virtual ~Module() = default;
    virtual ModuleDescriptor descriptor() const = 0;
    virtual Result<void> initialize() = 0;
    virtual Result<void> activate() = 0;
    // Both operations must tolerate repeated calls and partial initialization.
    virtual void deactivate() noexcept = 0;
    virtual void shutdown() noexcept = 0;
    virtual const Observable<HealthReport>& health() const noexcept = 0;
    virtual ResourceUsage resources() const noexcept { return {}; }
};

struct RestartPolicy {
    std::uint32_t maxAttempts = 2;
    // Retry n (0-based) waits min(backoff * 2^n, maxBackoff).
    MonoDuration backoff = std::chrono::seconds(2);
    MonoDuration maxBackoff = std::chrono::seconds(30);
};

struct ModuleStatus {
    ModuleDescriptor descriptor;
    HealthReport health;
    ResourceUsage resources;
    std::optional<MonoTime> nextRestart;
};

class ModuleRegistry {
public:
    explicit ModuleRegistry(RestartPolicy policy = {}, MonotonicNow now = monoNow);
    ~ModuleRegistry();
    ModuleRegistry(const ModuleRegistry&) = delete;
    ModuleRegistry& operator=(const ModuleRegistry&) = delete;

    Result<void> add(std::unique_ptr<Module> module);
    // Graph errors are returned before startup. Individual startup failures appear in the snapshot.
    Result<void> activate(const CapabilitySet& capabilities);
    // Drive on the main loop when inputs change and at deadlines from the snapshot.
    // Lifecycle methods and health observers must not reenter registry mutations.
    void update(const CapabilitySet& capabilities) noexcept;
    // Deactivation allows a fresh activation campaign. Shutdown permanently closes the registry.
    void deactivate() noexcept;
    void shutdown() noexcept;
    Result<std::vector<ModuleStatus>> snapshot() const;
    // Earliest pending restart deadline; call update() when it passes.
    std::optional<MonoTime> nextDeadline() const noexcept;
    // Runs after a module reports health outside a registry call, so the host can post an
    // update() to its loop. The handler must not call registry methods synchronously.
    void setChangeHandler(std::move_only_function<void()> handler) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace jgt::core
