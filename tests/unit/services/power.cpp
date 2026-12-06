#include <limits>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

#include "power/power_values.hpp"

using jgt::ErrorCode;
using namespace jgt::services;

namespace {

struct TestMessage {
    TestMessage() {
        int fds[2];
        REQUIRE(pipe(fds) == 0);
        jgt::os::UniqueFd input(fds[0]);
        jgt::os::UniqueFd output(fds[1]);
        sd_bus* connection = nullptr;
        REQUIRE(sd_bus_new(&connection) >= 0);
        bus.reset(connection);
        REQUIRE(sd_bus_set_fd(bus.get(), input.get(), output.get()) >= 0);
        (void)input.release();
        (void)output.release();
        // Local pipes let sd-bus construct messages without connecting to a bus daemon.
        REQUIRE(dbus::detail::startWithoutFds(bus.get()) >= 0);
        sd_bus_message* raw = nullptr;
        REQUIRE(sd_bus_message_new_signal(bus.get(), &raw, "/test", "org.jgt.Test", "Payload") >= 0);
        message.reset(raw);
    }

    sd_bus_message* seal() {
        REQUIRE(sd_bus_message_seal(message.get(), 1, 0) >= 0);
        REQUIRE(sd_bus_message_rewind(message.get(), true) > 0);
        return message.get();
    }

    std::unique_ptr<sd_bus, decltype(&sd_bus_close_unref)> bus{nullptr, sd_bus_close_unref};
    std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)> message{nullptr, sd_bus_message_unref};
};

} // namespace

TEST_CASE("Power battery validation accepts present and absent devices", "[unit][dbus-values]") {
    using namespace std::chrono_literals;
    dbus::PropertyMap values{
        {"IsPresent", true}, {"Type", std::uint32_t{2}}, {"State", std::uint32_t{2}},
        {"Percentage", 61.5}, {"TimeToEmpty", std::int64_t{720}}, {"TimeToFull", std::int64_t{0}},
    };
    auto battery = detail::battery(values);
    REQUIRE(battery);
    REQUIRE(*battery);
    CHECK((**battery == BatteryState{2, ChargeState::Discharging, 61.5, 720s, {}}));

    battery = detail::battery({{"IsPresent", false}});
    REQUIRE(battery);
    CHECK_FALSE(*battery);
}

TEST_CASE("Power battery validation rejects incomplete and invalid data", "[unit][dbus-values]") {
    dbus::PropertyMap values{
        {"IsPresent", true}, {"Type", std::uint32_t{2}}, {"State", std::uint32_t{2}},
        {"Percentage", 100.0}, {"TimeToEmpty", std::int64_t{-1}}, {"TimeToFull", std::int64_t{1}},
    };
    SECTION("out of range percentage") { values["Percentage"] = 100.1; }
    SECTION("non-finite percentage") { values["Percentage"] = std::numeric_limits<double>::quiet_NaN(); }
    SECTION("incorrect numeric type") { values["Type"] = std::int64_t{2}; }
    SECTION("unknown charge state") { values["State"] = std::uint32_t{7}; }
    SECTION("negative time") { values["TimeToEmpty"] = std::int64_t{-2}; }
    SECTION("missing property") { values.erase("TimeToFull"); }
    auto battery = detail::battery(values);
    REQUIRE_FALSE(battery);
    CHECK(battery.error().code == ErrorCode::DBUS_003);
}

TEST_CASE("Power profile validation enforces bounds and advertised membership", "[unit][dbus-values]") {
    using dbus::detail::hasProfile;
    using dbus::detail::validProfileName;
    using dbus::detail::validProfiles;
    const std::vector<std::string> names{"power-saver", "balanced", "performance"};
    CHECK(validProfiles(names));
    CHECK(validProfileName(std::string(256, 'x')));
    CHECK_FALSE(validProfileName(std::string(257, 'x')));
    CHECK_FALSE(validProfileName(""));
    CHECK_FALSE(validProfileName(std::string_view("a\0b", 3)));
    CHECK_FALSE(validProfileName("bad\nname"));
    CHECK(hasProfile(names, "balanced"));
    CHECK_FALSE(hasProfile(names, "turbo"));
    CHECK_FALSE(validProfiles(std::vector<std::string>{"balanced", "balanced"}));

    auto maximum = names;
    while (maximum.size() < 16) maximum.push_back(std::to_string(maximum.size()));
    CHECK(validProfiles(maximum));
    maximum.push_back("extra");
    CHECK_FALSE(validProfiles(maximum));

    dbus::PropertyMap values{{"ActiveProfile", std::string("balanced")}, {"Profiles", names}};
    CHECK(detail::validProfileState(values));
    values["ActiveProfile"] = std::string("turbo");
    CHECK_FALSE(detail::validProfileState(values));
    values["ActiveProfile"] = true;
    CHECK_FALSE(detail::validProfileState(values));
}

TEST_CASE("D-Bus PropertiesChanged validates wire types and invalidations", "[unit][dbus-values]") {
    TestMessage test;
    auto* msg = test.message.get();
    const dbus::PropertySchema schema{{"Percentage", dbus::PropertyType::Double},
                                      {"State", dbus::PropertyType::UInt32}};
    SECTION("accept a typed update and invalidation") {
        REQUIRE(sd_bus_message_append(msg, "sa{sv}as", "org.jgt.Test", 1,
            "Percentage", "d", 62.0, 1, "State") >= 0);
        auto changes = dbus::detail::readChanges(test.seal(), "org.jgt.Test", schema);
        REQUIRE(changes);
        REQUIRE(*changes);
        CHECK(std::get<double>((**changes).changed.at("Percentage")) == 62.0);
        CHECK((**changes).invalidated == std::vector<std::string>{"State"});
    }
    SECTION("reject a wrong variant type") {
        REQUIRE(sd_bus_message_append(msg, "sa{sv}as", "org.jgt.Test", 1,
            "Percentage", "s", "62.0", 0) >= 0);
        auto changes = dbus::detail::readChanges(test.seal(), "org.jgt.Test", schema);
        REQUIRE_FALSE(changes);
        CHECK(changes.error().code == ErrorCode::DBUS_003);
    }
    SECTION("reject duplicate invalidations") {
        REQUIRE(sd_bus_message_append(msg, "sa{sv}as", "org.jgt.Test", 0, 2, "State", "State") >= 0);
        CHECK_FALSE(dbus::detail::readChanges(test.seal(), "org.jgt.Test", schema));
    }
}

TEST_CASE("D-Bus profile wire parser bounds arrays and reads only Profile", "[unit][dbus-values]") {
    TestMessage test;
    auto* msg = test.message.get();
    std::size_t count = 2;
    std::string first = "balanced";
    bool valid = true;
    SECTION("accept profile entries with nested unknown fields") {}
    SECTION("reject oversized profile arrays") { count = 17; valid = false; }
    SECTION("reject oversized profile names") { first.assign(257, 'p'); valid = false; }
    REQUIRE(sd_bus_message_open_container(msg, 'v', "aa{sv}") >= 0);
    REQUIRE(sd_bus_message_open_container(msg, 'a', "a{sv}") >= 0);
    for (std::size_t i = 0; i < count; ++i) {
        const auto name = i == 0 ? first : std::to_string(i);
        REQUIRE(sd_bus_message_append(msg, "a{sv}", 3, "Profile", "s", name.c_str(),
            "Driver", "s", "mock", "Ignored", "a{sv}", 1, "nested", "au", 1, 7U) >= 0);
    }
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    auto profiles = dbus::detail::readProperty(test.seal(), dbus::PropertyType::Profiles);
    CHECK(profiles.has_value() == valid);
    if (profiles) {
        CHECK((std::get<std::vector<std::string>>(*profiles) == std::vector<std::string>{"balanced", "1"}));
    } else {
        CHECK(profiles.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("D-Bus reports an invalid explicit address without opening the default bus", "[unit][dbus-values]") {
    auto loop = jgt::os::EventLoop::create();
    REQUIRE(loop);
    dbus::BusConnection bus(**loop, {dbus::BusKind::System, std::string{}});
    PowerService power(bus);
    REQUIRE(power.initialize());
    REQUIRE(power.activate());
    REQUIRE(bus.start());
    const auto status = bus.status().snapshot().value;
    REQUIRE(status);
    CHECK_FALSE(status->ready);
    CHECK(status->retrying);
    CHECK(status->failures == 1);
    CHECK(status->reason == ErrorCode::DBUS_001);
    CHECK(bus.fdCount() == 0);

    const auto health = power.health().snapshot().value;
    REQUIRE(health);
    CHECK(health->state == jgt::core::LifecycleState::Unavailable);
    CHECK(health->reason == ErrorCode::DBUS_001);
    power.deactivate();
    power.deactivate();
    CHECK(power.resources().subscriptions == 0);
    bus.stop();
    CHECK_FALSE(bus.status().snapshot().value->retrying);
}
