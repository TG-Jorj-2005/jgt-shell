#include <jgt/core/module.hpp>

#include <algorithm>
#include <ranges>
#include <set>

namespace jgt::core {
namespace {

bool usable(LifecycleState state) noexcept {
    return state == LifecycleState::Ready || state == LifecycleState::Degraded;
}

Result<void> invokeLifecycle(Module& module, LifecycleOperation operation) noexcept {
    try {
        return operation == LifecycleOperation::Initialize ? module.initialize() : module.activate();
    } catch (...) {
        return fail(ErrorCode::CORE_001, "Module lifecycle callback threw");
    }
}

} // namespace

struct ModuleRegistry::State {
    struct Entry {
        explicit Entry(ModuleDescriptor description, std::unique_ptr<Module> implementation)
            : descriptor(std::move(description)), module(std::move(implementation)) {}

        ModuleDescriptor descriptor;
        std::unique_ptr<Module> module;
        Subscription tracking;
        HealthReport health;
        std::optional<MonoTime> retryAt;
        std::uint32_t attempts = 0;
        bool initialized = false;
        bool engaged = false;
        bool eligible = false;
    };

    State(RestartPolicy restart, MonotonicNow clock)
        : policy(restart), now(clock ? std::move(clock) : MonotonicNow(monoNow)) {}

    RestartPolicy policy;
    MonotonicNow now;
    std::move_only_function<void()> changed;
    std::uint32_t busy = 0;
    std::map<std::string, std::unique_ptr<Entry>, std::less<>> modules;
    std::vector<Entry*> order;
    bool sealed = false;
    bool running = false;
    bool closed = false;

    Result<void> sort() {
        struct Node {
            std::size_t dependencies = 0;
            std::vector<std::string_view> dependents;
        };
        std::map<std::string_view, Node> graph;
        for (const auto& [id, entry] : modules) {
            auto& node = graph[id];
            std::set<std::string_view> dependencies;
            for (const auto& dependency : entry->descriptor.requiredDependencies) {
                if (!modules.contains(dependency)) {
                    return fail(ErrorCode::CORE_005, "Required module dependency missing");
                }
                dependencies.insert(dependency);
            }
            for (const auto& dependency : entry->descriptor.optionalDependencies) {
                if (modules.contains(dependency)) {
                    dependencies.insert(dependency);
                }
            }
            node.dependencies = dependencies.size();
            for (auto dependency : dependencies) {
                graph[dependency].dependents.push_back(id);
            }
        }

        std::set<std::string_view> ready;
        for (const auto& [id, node] : graph) {
            if (node.dependencies == 0) {
                ready.insert(id);
            }
        }
        std::vector<Entry*> sorted;
        sorted.reserve(modules.size());
        while (!ready.empty()) {
            const auto id = *ready.begin();
            ready.erase(ready.begin());
            sorted.push_back(modules.find(id)->second.get());
            for (const auto dependent : graph.find(id)->second.dependents) {
                if (--graph.find(dependent)->second.dependencies == 0) {
                    ready.insert(dependent);
                }
            }
        }
        if (sorted.size() != modules.size()) {
            return fail(ErrorCode::CORE_004, "Module dependency cycle");
        }
        order = std::move(sorted);
        return {};
    }

    bool requirementsMet(const Entry& entry, const CapabilitySet& capabilities) const noexcept {
        return std::ranges::all_of(entry.descriptor.requiredCapabilities,
                                   [&](const auto& key) { return isAvailable(capabilities, key); })
            && std::ranges::all_of(entry.descriptor.requiredDependencies, [&](const auto& id) {
                const auto& dependency = *modules.find(id)->second;
                return dependency.eligible && dependency.engaged && usable(dependency.health.state);
            });
    }

    void report(Entry& entry, HealthReport report) noexcept {
        report.recoveryAttempt = entry.attempts;
        if (report.state == LifecycleState::Failed) {
            if (!entry.retryAt && entry.attempts < policy.maxAttempts) {
                entry.retryAt = deadlineAfter(retryDelay(entry.attempts), now());
            }
            report.recovery = entry.attempts > 0 ? RecoveryOutcome::Failed
                : entry.retryAt ? RecoveryOutcome::Deferred : RecoveryOutcome::NotAttempted;
        } else {
            entry.retryAt.reset();
            if (entry.attempts > 0 && usable(report.state)) {
                report.recovery = RecoveryOutcome::Succeeded;
            }
        }
        entry.health = report;
    }

    MonoDuration retryDelay(std::uint32_t attempt) const noexcept {
        const auto cap = std::max(policy.maxBackoff, MonoDuration::zero());
        auto delay = std::clamp(policy.backoff, MonoDuration::zero(), cap);
        for (std::uint32_t step = 0; step < attempt && delay < cap; ++step) {
            delay = delay > cap / 2 ? cap : delay * 2;
        }
        return delay;
    }

    struct Busy {
        explicit Busy(State& owner) noexcept : state(owner) { ++state.busy; }
        ~Busy() { --state.busy; }
        State& state;
    };

    static void stop(Entry& entry, bool releaseInitialization) noexcept {
        if (std::exchange(entry.engaged, false)) {
            entry.module->deactivate();
        }
        if (releaseInitialization && std::exchange(entry.initialized, false)) {
            entry.module->shutdown();
        }
    }

    void start(Entry& entry) noexcept {
        const bool restarting = entry.health.state == LifecycleState::Failed;
        if (restarting) {
            ++entry.attempts;
        }
        entry.retryAt.reset();
        entry.health = {restarting ? LifecycleState::Recovering : LifecycleState::Starting,
                        {}, restarting ? LifecycleOperation::Restart : LifecycleOperation::Initialize,
                        entry.attempts};
        entry.engaged = true;

        if (!entry.initialized) {
            entry.initialized = true;
            if (auto result = invokeLifecycle(*entry.module, LifecycleOperation::Initialize); !result) {
                report(entry, {LifecycleState::Failed, result.error().code, LifecycleOperation::Initialize});
            }
        }
        if (entry.health.state != LifecycleState::Failed) {
            if (auto result = invokeLifecycle(*entry.module, LifecycleOperation::Activate); !result) {
                report(entry, {LifecycleState::Failed, result.error().code, LifecycleOperation::Activate});
            }
        }
        if (entry.health.state == LifecycleState::Failed) {
            stop(entry, true);
        }
    }

    void stopAll(bool releaseInitialization) noexcept {
        for (auto entry : order | std::views::reverse) {
            stop(*entry, releaseInitialization);
            entry->eligible = false;
            entry->attempts = 0;
            entry->retryAt.reset();
            entry->health = {LifecycleState::Disabled, {}, releaseInitialization
                ? LifecycleOperation::Shutdown : LifecycleOperation::Deactivate};
        }
        running = false;
    }
};

ModuleRegistry::ModuleRegistry(RestartPolicy policy, MonotonicNow now)
    : state_(std::make_unique<State>(policy, std::move(now))) {}

ModuleRegistry::~ModuleRegistry() {
    shutdown();
}

Result<void> ModuleRegistry::add(std::unique_ptr<Module> module) {
    if (!module || state_->closed || state_->sealed) {
        return fail(ErrorCode::CORE_006, "Module registration is invalid or closed");
    }
    try {
        auto descriptor = module->descriptor();
        if (descriptor.id.empty() || descriptor.version.empty() || state_->modules.contains(descriptor.id)) {
            return fail(ErrorCode::CORE_006, "Missing or duplicate module identity");
        }
        auto entry = std::make_unique<State::Entry>(std::move(descriptor), std::move(module));
        auto tracking = entry->module->health().subscribe(
            [state = state_.get(), entry = entry.get()](const Revision<HealthReport>& revision) noexcept {
                if (!entry->engaged) {
                    return;
                }
                if (revision.value) {
                    state->report(*entry, *revision.value);
                } else {
                    state->report(*entry, {revision.availability == Availability::Unavailable
                        ? LifecycleState::Unavailable : LifecycleState::Starting, {},
                        LifecycleOperation::Run});
                }
                if (state->busy == 0 && state->changed) {
                    state->changed();
                }
            });
        if (!tracking) {
            return std::unexpected(tracking.error());
        }
        entry->tracking = std::move(*tracking);
        const auto id = entry->descriptor.id;
        state_->modules.emplace(id, std::move(entry));
        return {};
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not register module");
    } catch (...) {
        return fail(ErrorCode::CORE_006, "Could not read module descriptor");
    }
}

Result<void> ModuleRegistry::activate(const CapabilitySet& capabilities) {
    if (state_->closed) {
        return fail(ErrorCode::CORE_006, "Module registry is closed");
    }
    if (!state_->sealed) {
        try {
            if (auto sorted = state_->sort(); !sorted) {
                return std::unexpected(sorted.error());
            }
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not sort module graph");
        }
        state_->sealed = true;
    }
    state_->running = true;
    update(capabilities);
    return {};
}

void ModuleRegistry::update(const CapabilitySet& capabilities) noexcept {
    if (!state_->running) {
        return;
    }
    const State::Busy busy(*state_);
    for (auto* entry : state_->order) {
        entry->eligible = state_->requirementsMet(*entry, capabilities);
    }
    for (auto* entry : state_->order | std::views::reverse) {
        const bool failed = entry->health.state == LifecycleState::Failed;
        if (failed || !entry->eligible) {
            State::stop(*entry, failed);
        }
    }
    const auto now = state_->now();
    for (auto* entry : state_->order) {
        entry->eligible = state_->requirementsMet(*entry, capabilities);
        if (!entry->eligible || entry->engaged) {
            continue;
        }
        if (entry->health.state != LifecycleState::Failed || (entry->retryAt && *entry->retryAt <= now)) {
            state_->start(*entry);
        }
    }
}

void ModuleRegistry::deactivate() noexcept {
    if (state_->running) {
        const State::Busy busy(*state_);
        state_->stopAll(false);
    }
}

void ModuleRegistry::shutdown() noexcept {
    if (!std::exchange(state_->closed, true)) {
        const State::Busy busy(*state_);
        state_->changed = nullptr;
        state_->stopAll(true);
    }
}

std::optional<MonoTime> ModuleRegistry::nextDeadline() const noexcept {
    std::optional<MonoTime> earliest;
    for (const auto* entry : state_->order) {
        if (entry->eligible && entry->retryAt && (!earliest || *entry->retryAt < *earliest)) {
            earliest = entry->retryAt;
        }
    }
    return earliest;
}

void ModuleRegistry::setChangeHandler(std::move_only_function<void()> handler) noexcept {
    if (!state_->closed) {
        state_->changed = std::move(handler);
    }
}

Result<std::vector<ModuleStatus>> ModuleRegistry::snapshot() const {
    try {
        std::vector<ModuleStatus> result;
        result.reserve(state_->modules.size());
        for (const auto& [id, entry] : state_->modules) {
            auto health = entry->health;
            if (state_->running && !entry->eligible) {
                health = {LifecycleState::Unavailable, {}, LifecycleOperation::Activate, entry->attempts};
            }
            result.push_back({entry->descriptor, health, entry->module->resources(),
                              entry->eligible ? entry->retryAt : std::nullopt});
        }
        return result;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not snapshot module graph");
    }
}

} // namespace jgt::core
