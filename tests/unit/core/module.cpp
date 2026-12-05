#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <jgt/core/module.hpp>
#include <jgt/diagnostics/health.hpp>

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::core;

namespace {

class TestModule final : public Module {
public:
    TestModule(std::string id, std::vector<std::string>& calls)
        : calls_(calls) {
        description.id = std::move(id);
        description.version = "1";
        description.configSchemaId = "test.v1";
        description.ownedResourceClasses = {"feature"};
    }

    ModuleDescriptor descriptor() const override { return description; }

    Result<void> initialize() override {
        record("init");
        initialized_ = true;
        if (failInit) {
            return fail(ErrorCode::CORE_003, "Test initialization failure");
        }
        return {};
    }

    Result<void> activate() override {
        record("activate");
        active_ = true;
        if (failActivate) {
            return fail(ErrorCode::CORE_003, "Test activation failure");
        }
        return publish(initialState);
    }

    void deactivate() noexcept override {
        record("deactivate");
        active_ = false;
    }

    void shutdown() noexcept override {
        record("shutdown");
        initialized_ = false;
    }

    const Observable<HealthReport>& health() const noexcept override { return publisher_.observable(); }

    ResourceUsage resources() const noexcept override {
        return {initialized_ ? 1024u : 0u, initialized_ ? 1u : 0u,
                active_ ? 1u : 0u, active_ ? 2u : 0u};
    }

    Result<void> publish(LifecycleState state) {
        return publisher_.publish({state, {}, LifecycleOperation::Run});
    }

    ModuleDescriptor description;
    LifecycleState initialState = LifecycleState::Ready;
    bool failInit = false;
    bool failActivate = false;

private:
    void record(std::string_view action) { calls_.push_back(description.id + "." + std::string(action)); }

    std::vector<std::string>& calls_;
    Publisher<HealthReport> publisher_;
    bool initialized_ = false;
    bool active_ = false;
};

const ModuleStatus& status(const std::vector<ModuleStatus>& snapshot, std::string_view id) {
    const auto found = std::ranges::find_if(snapshot, [id](const ModuleStatus& module) {
        return module.descriptor.id == id;
    });
    REQUIRE(found != snapshot.end());
    return *found;
}

} // namespace

TEST_CASE("Module registry orders dependencies and tears down in reverse", "[unit]") {
    std::vector<std::string> calls;
    ModuleRegistry registry;
    auto leaf = std::make_unique<TestModule>("a-leaf", calls);
    leaf->description.requiredDependencies = {"z-root"};
    leaf->description.optionalDependencies = {"b-optional", "absent"};
    auto optional = std::make_unique<TestModule>("b-optional", calls);
    REQUIRE(registry.add(std::move(leaf)));
    REQUIRE(registry.add(std::make_unique<TestModule>("z-root", calls)));
    REQUIRE(registry.add(std::move(optional)));
    REQUIRE(registry.activate({}));
    CHECK(calls == std::vector<std::string>{"b-optional.init", "b-optional.activate",
                                          "z-root.init", "z-root.activate", "a-leaf.init", "a-leaf.activate"});

    const auto snapshot = registry.snapshot();
    REQUIRE(snapshot);
    const auto& leafStatus = status(*snapshot, "a-leaf");
    CHECK(leafStatus.health.state == LifecycleState::Ready);
    CHECK(leafStatus.descriptor.ownedResourceClasses == std::vector<std::string>{"feature"});
    CHECK(leafStatus.resources.bytes == 1024);
    CHECK(leafStatus.resources.fds == 1);
    CHECK(leafStatus.resources.threads == 1);
    CHECK(leafStatus.resources.subscriptions == 2);

    calls.clear();
    registry.deactivate();
    registry.deactivate();
    registry.shutdown();
    registry.shutdown();
    CHECK(calls == std::vector<std::string>{"a-leaf.deactivate", "z-root.deactivate", "b-optional.deactivate",
                                          "a-leaf.shutdown", "z-root.shutdown", "b-optional.shutdown"});
}

TEST_CASE("Module registry rejects invalid graphs before lifecycle calls", "[unit]") {
    std::vector<std::string> calls;
    ModuleRegistry registry;
    auto first = std::make_unique<TestModule>("first", calls);
    first->description.requiredDependencies = {"second"};
    REQUIRE(registry.add(std::move(first)));
    auto activated = registry.activate({});
    REQUIRE_FALSE(activated);
    CHECK(activated.error().code == ErrorCode::CORE_005);

    auto second = std::make_unique<TestModule>("second", calls);
    second->description.optionalDependencies = {"first"};
    REQUIRE(registry.add(std::move(second)));
    activated = registry.activate({});
    REQUIRE_FALSE(activated);
    CHECK(activated.error().code == ErrorCode::CORE_004);
    CHECK(calls.empty());
}

TEST_CASE("Module registry gates capabilities and the readiness of required dependencies", "[unit]") {
    std::vector<std::string> calls;
    ModuleRegistry registry;
    auto dependency = std::make_unique<TestModule>("service", calls);
    auto* service = dependency.get();
    dependency->description.requiredCapabilities = {"required"};
    dependency->description.optionalCapabilities = {"optional"};
    dependency->initialState = LifecycleState::Starting;
    auto consumer = std::make_unique<TestModule>("consumer", calls);
    consumer->description.requiredDependencies = {"service"};
    auto dependent = std::make_unique<TestModule>("dependent", calls);
    dependent->description.requiredDependencies = {"consumer"};
    REQUIRE(registry.add(std::move(dependency)));
    REQUIRE(registry.add(std::move(consumer)));
    REQUIRE(registry.add(std::move(dependent)));

    CapabilitySet capabilities{{"required", Availability::Unknown}};
    REQUIRE(registry.activate(capabilities));
    CHECK(calls.empty());
    const auto blocked = registry.snapshot();
    REQUIRE(blocked);
    CHECK(status(*blocked, "service").health.state == LifecycleState::Unavailable);
    CHECK(diagnostics::toHealthState(status(*blocked, "consumer").health.state)
          == diagnostics::HealthState::Unavailable);

    capabilities["required"] = Availability::Available;
    registry.update(capabilities);
    CHECK(calls == std::vector<std::string>{"service.init", "service.activate"});
    REQUIRE(service->publish(LifecycleState::Degraded));
    registry.update(capabilities);
    CHECK(calls == std::vector<std::string>{"service.init", "service.activate", "consumer.init",
                                          "consumer.activate", "dependent.init", "dependent.activate"});

    calls.clear();
    capabilities.clear();
    registry.update(capabilities);
    CHECK(calls == std::vector<std::string>{"dependent.deactivate", "consumer.deactivate", "service.deactivate"});
}

TEST_CASE("Module registry bounds retries and handles partial lifecycle calls", "[unit]") {
    std::vector<std::string> calls;
    MonoTime now{};
    ModuleRegistry registry({2, 2s}, [&]() noexcept { return now; });
    auto module = std::make_unique<TestModule>("module", calls);
    auto* instance = module.get();
    SECTION("Initialization fails") { module->failInit = true; }
    SECTION("Activation fails") { module->failActivate = true; }
    const auto attemptsPerStart = module->failInit ? 3u : 4u;
    REQUIRE(registry.add(std::move(module)));
    REQUIRE(registry.activate({}));
    CHECK(calls.size() == attemptsPerStart);
    CHECK(calls[calls.size() - 2] == "module.deactivate");
    CHECK(calls.back() == "module.shutdown");

    const auto firstFailure = registry.snapshot();
    REQUIRE(firstFailure);
    CHECK(firstFailure->front().health.state == LifecycleState::Failed);
    CHECK(firstFailure->front().nextRestart == now + 2s);
    CHECK(firstFailure->front().resources.bytes == 0);

    now += 1s;
    registry.update({});
    CHECK(calls.size() == attemptsPerStart);
    now += 1s;
    registry.update({});
    CHECK(calls.size() == attemptsPerStart * 2);
    // The second retry backs off exponentially: 2 s * 2^1.
    CHECK(registry.nextDeadline() == now + 4s);
    now += 2s;
    registry.update({});
    CHECK(calls.size() == attemptsPerStart * 2);
    now += 2s;
    registry.update({});
    CHECK(calls.size() == attemptsPerStart * 3);
    const auto exhausted = registry.snapshot();
    REQUIRE(exhausted);
    CHECK(exhausted->front().health.recoveryAttempt == 2);
    CHECK(exhausted->front().health.recovery == RecoveryOutcome::Failed);
    CHECK_FALSE(exhausted->front().nextRestart);

    instance->failInit = false;
    instance->failActivate = false;
    now += 1h;
    registry.update({});
    registry.deactivate();
    registry.shutdown();
    CHECK(calls.size() == attemptsPerStart * 3);
}

TEST_CASE("A successful restart preserves the campaign limit after a runtime failure", "[unit]") {
    std::vector<std::string> calls;
    MonoTime now{};
    ModuleRegistry registry({1, 1s}, [&]() noexcept { return now; });
    auto module = std::make_unique<TestModule>("module", calls);
    auto* instance = module.get();
    REQUIRE(registry.add(std::move(module)));
    REQUIRE(registry.activate({}));
    REQUIRE(instance->publish(LifecycleState::Failed));
    registry.update({});
    CHECK(calls.back() == "module.shutdown");

    now += 1s;
    registry.update({});
    CHECK(calls.back() == "module.activate");
    auto snapshot = registry.snapshot();
    REQUIRE(snapshot);
    CHECK(snapshot->front().health.recovery == RecoveryOutcome::Succeeded);

    REQUIRE(instance->publish(LifecycleState::Failed));
    now += 1s;
    registry.update({});
    snapshot = registry.snapshot();
    REQUIRE(snapshot);
    CHECK(snapshot->front().health.recoveryAttempt == 1);
    CHECK_FALSE(snapshot->front().nextRestart);
    CHECK(calls.back() == "module.shutdown");
}

TEST_CASE("Module registry caps backoff and signals health changes outside its own calls", "[unit]") {
    std::vector<std::string> calls;
    MonoTime now{};
    ModuleRegistry registry({8, 10s, 25s}, [&]() noexcept { return now; });
    auto module = std::make_unique<TestModule>("module", calls);
    auto* instance = module.get();
    int changes = 0;
    registry.setChangeHandler([&] { ++changes; });
    REQUIRE(registry.add(std::move(module)));
    REQUIRE(registry.activate({}));
    CHECK(changes == 0);
    CHECK_FALSE(registry.nextDeadline());

    REQUIRE(instance->publish(LifecycleState::Degraded));
    CHECK(changes == 1);
    instance->failActivate = true;
    REQUIRE(instance->publish(LifecycleState::Failed));
    CHECK(changes == 2);
    CHECK(registry.nextDeadline() == now + 10s);
    std::vector<MonoDuration> delays;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto deadline = registry.nextDeadline();
        REQUIRE(deadline);
        delays.push_back(*deadline - now);
        now = *deadline;
        registry.update({});
    }
    CHECK(delays == std::vector<MonoDuration>{10s, 20s, 25s, 25s});
    CHECK(changes == 2);

    registry.shutdown();
    CHECK_FALSE(registry.nextDeadline());
}
