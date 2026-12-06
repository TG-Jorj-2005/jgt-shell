#pragma once

#include "../dbus/properties.hpp"
#include <jgt/services/bluetooth.hpp>

namespace jgt::services::bluetooth_detail {

using dbus::detail::field;
using dbus::detail::invalidData;
using dbus::detail::textField;
using dbus::PropertyMap;
using P = dbus::PropertyType;

inline constexpr std::size_t maxAdapters = 16, maxDevices = 256;
inline constexpr const char* adapterInterface = "org.bluez.Adapter1";
inline constexpr const char* deviceInterface = "org.bluez.Device1";
inline constexpr const char* batteryInterface = "org.bluez.Battery1";

inline const dbus::PropertySchema adapterSchema{
    {"Alias", P::String}, {"Powered", P::Boolean}, {"Discovering", P::Boolean}, {"Pairable", P::Boolean}};
inline const dbus::PropertySchema deviceSchema{
    {"Adapter", P::Path}, {"Alias", P::String}, {"Icon", P::String},
    {"Connected", P::Boolean}, {"Paired", P::Boolean}, {"Trusted", P::Boolean}};
inline const dbus::PropertySchema batterySchema{{"Percentage", P::Byte}};

struct Managed {
    BluetoothState model;
    std::optional<ErrorCode> error;
};

Result<Managed> readManaged(sd_bus_message*);

inline void applyAdapterHealth(core::HealthReport& report, const BluetoothState& model,
                               bool providerPresent) noexcept {
    if (!providerPresent || (model.availability == core::Availability::Available && model.adapters.empty())) {
        report.state = core::LifecycleState::Unavailable;
        report.cause = core::HealthCause::OptionalUnavailable;
    }
}

inline Result<BluetoothAdapter> adapter(std::string path, const PropertyMap& values) {
    const auto* alias = textField(values, "Alias");
    const auto* powered = field<bool>(values, "Powered");
    const auto* discovering = field<bool>(values, "Discovering");
    const auto* pairable = field<bool>(values, "Pairable");
    if (!alias || !powered || !discovering || !pairable) return invalidData();
    return BluetoothAdapter{std::move(path), *alias, *powered, *discovering, *pairable};
}

inline Result<BluetoothDevice> device(std::string path, const PropertyMap& values) {
    const auto* alias = textField(values, "Alias");
    const auto* parent = field<dbus::ObjectPath>(values, "Adapter");
    const auto* icon = textField(values, "Icon");
    const auto* paired = field<bool>(values, "Paired");
    const auto* connected = field<bool>(values, "Connected");
    const auto* trusted = field<bool>(values, "Trusted");
    if (!alias || !parent || (values.contains("Icon") && !icon) || !paired || !connected || !trusted) {
        return invalidData();
    }
    return BluetoothDevice{std::move(path), parent->value, *alias, icon ? *icon : std::string{},
                           *paired, *connected, *trusted, {}};
}

inline Result<std::uint8_t> battery(const PropertyMap& values) {
    const auto* percentage = field<std::uint8_t>(values, "Percentage");
    if (!percentage || *percentage > 100) return invalidData();
    return *percentage;
}

} // namespace jgt::services::bluetooth_detail
