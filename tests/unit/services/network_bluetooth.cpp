#include <array>
#include <span>
#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>
#include <memory>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include "bluetooth/bluetooth_values.hpp"

#include <jgt/diagnostics/health.hpp>

TEST_CASE("Bluetooth health reports an absent optional adapter as unavailable", "[unit]") {
    jgt::services::BluetoothState model;
    model.availability = jgt::core::Availability::Available;
    jgt::core::HealthReport health{jgt::core::LifecycleState::Ready, {}};
    jgt::services::bluetooth_detail::applyAdapterHealth(health, model, true);
    CHECK(jgt::diagnostics::toHealthState(health.state) == jgt::diagnostics::HealthState::Unavailable);
    CHECK(health.cause == jgt::diagnostics::HealthCause::OptionalUnavailable);
}
#include "dbus/properties.hpp"
#include "foreign_endian.hpp"
#include "network/network_values.hpp"

using namespace jgt;
using namespace jgt::services;

namespace {

struct TestMessage {
    TestMessage() {
        int fds[2];
        REQUIRE(pipe(fds) == 0);
        os::UniqueFd input(fds[0]);
        os::UniqueFd output(fds[1]);
        sd_bus* connection = nullptr;
        REQUIRE(sd_bus_new(&connection) >= 0);
        bus.reset(connection);
        REQUIRE(sd_bus_set_fd(bus.get(), input.get(), output.get()) >= 0);
        (void)input.release();
        (void)output.release();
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

TEST_CASE("NetworkManager maps radio, device, and connection properties", "[unit][dbus-values]") {
    using namespace network_detail;
    const dbus::PropertyMap radio{{"State", 70U}, {"Connectivity", 4U}, {"WirelessEnabled", true},
        {"WirelessHardwareEnabled", true}, {"NetworkingEnabled", true}};
    auto mapped = manager(radio);
    REQUIRE(mapped);
    CHECK(mapped->connectivity == 4);
    CHECK(mapped->wirelessEnabled);

    auto wireless = device("/device", {{"Interface", std::string("wlan0")}, {"DeviceType", 2U}, {"State", 100U}});
    REQUIRE(wireless);
    CHECK(wireless->type == wifiType);

    dbus::PropertyMap values{{"Type", std::string("802-11-wireless")}, {"Id", std::string(256, 'x')}, {"State", 2U}};
    CHECK(connection("/active", values));
    SECTION("oversized identifier") { values["Id"] = std::string(257, 'x'); }
    SECTION("invalid UTF-8 identifier") { values["Id"] = std::string("\xc0\x80"); }
    SECTION("incorrect state type") { values["State"] = true; }
    auto invalid = connection("/active", values);
    REQUIRE_FALSE(invalid);
    CHECK(invalid.error().code == ErrorCode::DBUS_003);
}

TEST_CASE("NetworkManager maps bounded access-point bytes", "[unit][dbus-values]") {
    using namespace network_detail;
    dbus::PropertyMap values{{"Ssid", dbus::Bytes{0xc3, 0xa9}}, {"Strength", std::uint8_t{70}},
                              {"Flags", 1U}, {"WpaFlags", 0U}, {"RsnFlags", 8U}};
    auto point = accessPoint("/ap", values);
    REQUIRE(point);
    CHECK(point->displaySsid == "\xc3\xa9");
    values["Ssid"] = dbus::Bytes{0xff, 0x00, 0xa1};
    point = accessPoint("/ap", values);
    REQUIRE(point);
    CHECK(point->displaySsid == "0xff00a1");

    SECTION("oversized SSID") { values["Ssid"] = dbus::Bytes(33, 1); }
    SECTION("incorrect strength signature") { values["Strength"] = 70U; }
    SECTION("out-of-range strength") { values["Strength"] = std::uint8_t{101}; }
    auto invalid = accessPoint("/ap", values);
    REQUIRE_FALSE(invalid);
    CHECK(invalid.error().code == ErrorCode::DBUS_003);
}

TEST_CASE("NetworkManager reads bounded saved Wi-Fi names only", "[unit][dbus-values]") {
    TestMessage test;
    auto* msg = test.message.get();
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sa{sv}}") >= 0);
    std::string name = "Saved fixture";
    const char* type = "802-11-wireless";
    bool malformed = false;
    SECTION("Wi-Fi profile with irrelevant settings") {}
    SECTION("Ethernet profile") { type = "802-3-ethernet"; }
    SECTION("Oversized profile name") {
        name.assign(257, 'x');
        malformed = true;
    }
    REQUIRE(sd_bus_message_append(msg, "{sa{sv}}", "connection", 2,
                                  "id", "s", name.c_str(), "type", "s", type) >= 0);
    REQUIRE(sd_bus_message_append(msg, "{sa{sv}}", "802-11-wireless", 1, "mode", "s", "infrastructure") >= 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    auto profile = network_detail::readWifiProfile(test.seal());
    if (malformed) {
        REQUIRE_FALSE(profile);
        CHECK(profile.error().code == ErrorCode::DBUS_003);
    } else {
        REQUIRE(profile);
        if (std::string_view(type) == "802-11-wireless") CHECK(*profile == name);
        else CHECK_FALSE(*profile);
    }
}

TEST_CASE("NetworkManager reads a realistic saved Wi-Fi profile", "[unit][dbus-values]") {
    // Shaped like NetworkManager's GetSettings for a WPA-PSK profile, with the
    // connection group last so every other group is skipped first.
    TestMessage test;
    auto* msg = test.message.get();
    const std::array<std::uint8_t, 32> ssid{};
    const std::array<std::uint8_t, 4096> blob{};
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sa{sv}}") >= 0);
    const auto group = [&](const char* name, auto&& body) {
        REQUIRE(sd_bus_message_open_container(msg, 'e', "sa{sv}") >= 0);
        REQUIRE(sd_bus_message_append(msg, "s", name) >= 0);
        REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
        body();
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
    };
    const auto bytes = [&](const char* key, std::span<const std::uint8_t> value) {
        REQUIRE(sd_bus_message_open_container(msg, 'e', "sv") >= 0);
        REQUIRE(sd_bus_message_append(msg, "s", key) >= 0);
        REQUIRE(sd_bus_message_open_container(msg, 'v', "ay") >= 0);
        REQUIRE(sd_bus_message_append_array(msg, 'y', value.data(), value.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
    };
    const auto scalars = [&](const char* prefix, int count) {
        for (int n = 0; n < count; ++n) {
            const auto key = std::string(prefix) + std::to_string(n);
            REQUIRE(sd_bus_message_append(msg, "{sv}", key.c_str(), "u", std::uint32_t(n)) >= 0);
        }
    };
    group("802-11-wireless", [&] {
        bytes("ssid", ssid);
        bytes("mac-address", std::span(ssid).first(6));
        REQUIRE(sd_bus_message_append(msg, "{sv}", "seen-bssids", "as", 3,
                                      "00:00:00:00:00:01", "00:00:00:00:00:02", "00:00:00:00:00:03") >= 0);
        scalars("wireless-", 20);
    });
    group("802-11-wireless-security", [&] { scalars("security-", 15); });
    group("802-1x", [&] { bytes("ca-cert", blob); scalars("eap-", 10); });
    group("ipv4", [&] { scalars("ipv4-", 25); });
    group("ipv6", [&] { scalars("ipv6-", 25); });
    group("proxy", [&] { scalars("proxy-", 5); });
    REQUIRE(sd_bus_message_append(msg, "{sa{sv}}", "connection", 2,
                                  "id", "s", "Home", "type", "s", "802-11-wireless") >= 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    auto profile = network_detail::readWifiProfile(test.seal());
    REQUIRE(profile);
    REQUIRE(*profile);
    CHECK(**profile == "Home");
}

TEST_CASE("BlueZ maps adapter, device and battery independently", "[unit][dbus-values]") {
    using namespace bluetooth_detail;
    dbus::PropertyMap adapterValues{{"Alias", std::string(256, 'x')}, {"Powered", true},
        {"Discovering", false}, {"Pairable", true}};
    REQUIRE(adapter("/adapter", adapterValues));
    adapterValues["Alias"] = std::string(257, 'x');
    auto badAdapter = adapter("/adapter", adapterValues);
    REQUIRE_FALSE(badAdapter);
    CHECK(badAdapter.error().code == ErrorCode::DBUS_003);

    dbus::PropertyMap deviceValues{{"Alias", std::string("Headset")}, {"Paired", true},
        {"Connected", false}, {"Trusted", true}, {"Adapter", dbus::ObjectPath{"/adapter"}}};
    auto headset = device("/device", deviceValues);
    REQUIRE(headset);
    CHECK(headset->paired);
    CHECK(headset->icon.empty());
    deviceValues["Connected"] = std::uint32_t{0};
    auto badDevice = device("/device", deviceValues);
    REQUIRE_FALSE(badDevice);
    CHECK(badDevice.error().code == ErrorCode::DBUS_003);

    CHECK(battery({{"Percentage", std::uint8_t{100}}}) == 100);
    CHECK_FALSE(battery({{"Percentage", 100U}}));
    CHECK_FALSE(battery({{"Percentage", std::uint8_t{101}}}));
}

TEST_CASE("NetworkManager wire arrays validate object paths and SSID bytes", "[unit][dbus-values]") {
    TestMessage test;
    auto* msg = test.message.get();
    SECTION("reject duplicate saved or active paths") {
        REQUIRE(sd_bus_message_append(msg, "v", "ao", 2, "/same", "/same") >= 0);
        auto value = dbus::detail::readProperty(test.seal(), dbus::PropertyType::Paths);
        REQUIRE_FALSE(value);
        CHECK(value.error().code == ErrorCode::DBUS_003);
    }
    SECTION("accept empty SSID") {
        REQUIRE(sd_bus_message_append(msg, "v", "ay", 0) >= 0);
        auto value = dbus::detail::readProperty(test.seal(), dbus::PropertyType::Bytes);
        REQUIRE(value);
        CHECK(std::get<dbus::Bytes>(*value).empty());
    }
    SECTION("reject oversized SSID before copying") {
        const dbus::Bytes oversized(33, 1);
        REQUIRE(sd_bus_message_open_container(msg, 'v', "ay") >= 0);
        REQUIRE(sd_bus_message_append_array(msg, 'y', oversized.data(), oversized.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
        auto value = dbus::detail::readProperty(test.seal(), dbus::PropertyType::Bytes);
        REQUIRE_FALSE(value);
        CHECK(value.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("BlueZ ObjectManager bounds records and isolates invalid interfaces", "[unit][dbus-values]") {
    using namespace bluetooth_detail;
    TestMessage test;
    auto* msg = test.message.get();
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{oa{sa{sv}}}") >= 0);
    SECTION("a malformed battery leaves its device visible") {
        REQUIRE(sd_bus_message_append(msg, "{oa{sa{sv}}}", "/device", 2,
            batteryInterface, 1, "Percentage", "u", 50U,
            deviceInterface, 5, "Alias", "s", "headset", "Adapter", "o", "/adapter",
            "Paired", "b", 1, "Connected", "b", 0, "Trusted", "b", 0) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
        auto value = readManaged(test.seal());
        REQUIRE(value);
        CHECK(value->error == ErrorCode::DBUS_003);
        REQUIRE(value->model.devices.size() == 1);
        CHECK_FALSE(value->model.devices.front().batteryPercentage);
    }
    SECTION("cap adapters and devices independently") {
        for (std::size_t i = 0; i <= maxAdapters; ++i) {
            const auto path = "/adapter" + std::to_string(i);
            REQUIRE(sd_bus_message_append(msg, "{oa{sa{sv}}}", path.c_str(), 1,
                adapterInterface, 4, "Alias", "s", "adapter", "Powered", "b", 1,
                "Discovering", "b", 0, "Pairable", "b", 0) >= 0);
        }
        for (std::size_t i = 0; i <= maxDevices; ++i) {
            const auto path = "/device" + std::to_string(i);
            REQUIRE(sd_bus_message_append(msg, "{oa{sa{sv}}}", path.c_str(), 1,
                deviceInterface, 5, "Alias", "s", "headset", "Adapter", "o", "/adapter0",
                "Paired", "b", 1, "Connected", "b", 0, "Trusted", "b", 0) >= 0);
        }
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
        auto value = readManaged(test.seal());
        REQUIRE(value);
        CHECK(value->model.adapters.size() == maxAdapters);
        CHECK(value->model.devices.size() == maxDevices);
    }
}

TEST_CASE("D-Bus value skipping walks foreign-endian numeric arrays within the budget", "[unit][dbus-values]") {
    // sd-bus cannot point into a byte-swapped array of multi-byte elements; the skip walks it.
    jgt::test::ForeignWriter body;
    body.signature("au");
    const auto values = body.beginArray(4);
    for (std::uint32_t i = 0; i < 32; ++i) body.put(i);
    body.endArray(values);
    jgt::test::ForeignMessage message("v", body.bytes);
    unsigned budget = 64;
    bool expected = true;
    SECTION("within the budget") {}
    SECTION("past the budget") {
        budget = 16;
        expected = false;
    }
    CHECK(dbus::detail::skipBounded(message.message.get(), budget) == expected);
}
