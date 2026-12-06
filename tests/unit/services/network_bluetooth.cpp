#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>
#include <memory>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include "bluetooth/bluetooth_values.hpp"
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
