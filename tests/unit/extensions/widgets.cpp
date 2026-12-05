#include <catch2/catch_test_macros.hpp>
#include <jgt/extensions/launcher_provider.hpp>
#include <jgt/extensions/widget_registry.hpp>

using namespace jgt;
using namespace jgt::core;
using namespace jgt::extensions;

namespace {

class TestWidget final : public Module {
public:
    ModuleDescriptor descriptor() const override {
        ModuleDescriptor value;
        value.id = "test-widget";
        value.version = "1";
        return value;
    }
    Result<void> initialize() override { return {}; }
    Result<void> activate() override { return {}; }
    void deactivate() noexcept override {}
    void shutdown() noexcept override {}
    const Observable<HealthReport>& health() const noexcept override { return health_.observable(); }

private:
    Publisher<HealthReport> health_;
};

} // namespace

TEST_CASE("Widget registry reports typed refusal before invoking a factory", "[unit]") {
    WidgetRegistry registry;
    WidgetDescriptor descriptor;
    descriptor.id = "battery";
    descriptor.requiredServices = {"power"};
    descriptor.requiredCapabilities = {"battery"};
    descriptor.optionalCapabilities = {"lux"};
    descriptor.configOptions = {{"format", "format.v1"}};
    descriptor.stateTopics = {"power.charge"};
    descriptor.size.minWidth = 20;
    descriptor.size.maxWidth = 80;
    int creations = 0;
    REQUIRE(registry.add(descriptor, [&]() -> Result<std::unique_ptr<Module>> {
        ++creations;
        return std::make_unique<TestWidget>();
    }));

    auto instance = registry.create("absent", {}, {});
    REQUIRE_FALSE(instance);
    CHECK(instance.error().reason == WidgetRefusalReason::UnknownWidget);
    instance = registry.create("battery", {}, {{"battery", Availability::Available}});
    REQUIRE_FALSE(instance);
    CHECK(instance.error().reason == WidgetRefusalReason::ServiceUnavailable);
    CHECK(instance.error().requirement == "power");

    const CapabilitySet services{{"power", Availability::Available}};
    instance = registry.create("battery", services, {{"battery", Availability::Unknown}});
    REQUIRE_FALSE(instance);
    CHECK(instance.error().reason == WidgetRefusalReason::CapabilityUnavailable);
    CHECK(instance.error().requirement == "battery");
    CHECK(creations == 0);

    instance = registry.create("battery", services, {{"battery", Availability::Available}});
    REQUIRE(instance);
    CHECK(creations == 1);
    REQUIRE(registry.descriptor("battery"));
    CHECK(registry.descriptor("battery")->size.maxWidth == 80);
    CHECK(registry.descriptor("battery")->configOptions.front().schemaId == "format.v1");
}

TEST_CASE("Widget registry preserves a factory failure as typed error", "[unit]") {
    WidgetRegistry registry;
    WidgetDescriptor descriptor;
    descriptor.id = "broken";
    REQUIRE(registry.add(descriptor, []() -> Result<std::unique_ptr<Module>> {
        return fail(ErrorCode::EXT_001, "Test failure");
    }));
    const auto instance = registry.create("broken", {}, {});
    REQUIRE_FALSE(instance);
    CHECK(instance.error().reason == WidgetRefusalReason::FactoryFailed);
    REQUIRE(instance.error().error);
    CHECK(instance.error().error->code == ErrorCode::EXT_001);
}
