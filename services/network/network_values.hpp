#pragma once

#include "../dbus/properties.hpp"
#include <jgt/services/network.hpp>

namespace jgt::services::network_detail {

using dbus::detail::field;
using dbus::detail::invalidData;
using dbus::detail::textField;
using dbus::PropertyMap;
using P = dbus::PropertyType;

inline constexpr std::size_t maxAccessPoints = 128;
inline constexpr std::size_t maxDevices = 64;
inline constexpr std::size_t maxConnections = 256;
inline constexpr std::uint32_t wifiType = 2, activated = 100;

Result<std::optional<std::string>> readWifiProfile(sd_bus_message*);

inline const dbus::PropertySchema managerSchema{
    {"State", P::UInt32}, {"Connectivity", P::UInt32}, {"WirelessEnabled", P::Boolean},
    {"WirelessHardwareEnabled", P::Boolean}, {"NetworkingEnabled", P::Boolean}};
inline const dbus::PropertySchema deviceSchema{
    {"Interface", P::String}, {"DeviceType", P::UInt32}, {"State", P::UInt32}};
inline const dbus::PropertySchema connectionSchema{
    {"Type", P::String}, {"Id", P::String}, {"State", P::UInt32}};
inline const dbus::PropertySchema apSchema{
    {"Ssid", P::Bytes}, {"Strength", P::Byte}, {"Flags", P::UInt32},
    {"WpaFlags", P::UInt32}, {"RsnFlags", P::UInt32}};

inline Result<NetworkManagerState> manager(const PropertyMap& values) {
    const auto* state = field<std::uint32_t>(values, "State");
    const auto* connectivity = field<std::uint32_t>(values, "Connectivity");
    const auto* wifi = field<bool>(values, "WirelessEnabled");
    const auto* hardware = field<bool>(values, "WirelessHardwareEnabled");
    const auto* networking = field<bool>(values, "NetworkingEnabled");
    if (!state || !connectivity || !wifi || !hardware || !networking) return invalidData();
    return NetworkManagerState{*state, *connectivity, *wifi, *hardware, *networking};
}

inline Result<NetworkDevice> device(std::string path, const PropertyMap& values) {
    const auto* interface = textField(values, "Interface");
    const auto* type = field<std::uint32_t>(values, "DeviceType");
    const auto* state = field<std::uint32_t>(values, "State");
    if (!interface || !type || !state) return invalidData();
    return NetworkDevice{std::move(path), *interface, *type, *state};
}

inline Result<NetworkConnection> connection(std::string path, const PropertyMap& values) {
    const auto* type = textField(values, "Type");
    const auto* id = textField(values, "Id");
    const auto* state = field<std::uint32_t>(values, "State");
    if (!type || !id || !state) return invalidData();
    return NetworkConnection{std::move(path), *type, *id, *state};
}

inline Result<WifiAccessPoint> accessPoint(std::string path, const PropertyMap& values) {
    const auto* ssid = field<dbus::Bytes>(values, "Ssid");
    const auto* strength = field<std::uint8_t>(values, "Strength");
    const auto* flags = field<std::uint32_t>(values, "Flags");
    const auto* wpa = field<std::uint32_t>(values, "WpaFlags");
    const auto* rsn = field<std::uint32_t>(values, "RsnFlags");
    if (!ssid || ssid->size() > 32 || !strength || *strength > 100 || !flags || !wpa || !rsn) {
        return invalidData();
    }
    std::string display(ssid->begin(), ssid->end());
    if (!dbus::detail::validText(display)) {
        constexpr std::string_view hex = "0123456789abcdef";
        display = "0x";
        for (auto byte : *ssid) {
            display.push_back(hex[byte >> 4]);
            display.push_back(hex[byte & 15]);
        }
    }
    return WifiAccessPoint{std::move(path), *ssid, std::move(display), *strength, *flags, *wpa, *rsn};
}

} // namespace jgt::services::network_detail
