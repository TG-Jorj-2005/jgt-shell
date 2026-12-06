#pragma once

#include <jgt/core/module.hpp>
#include <jgt/services/dbus.hpp>

namespace jgt::services {

struct BluetoothAdapter {
    std::string path, alias;
    bool powered, discovering, pairable;
    bool operator==(const BluetoothAdapter&) const = default;
};

struct BluetoothDevice {
    std::string path, adapter, alias, icon;
    bool paired, connected, trusted;
    std::optional<std::uint8_t> batteryPercentage;
    bool operator==(const BluetoothDevice&) const = default;
};

struct BluetoothState {
    core::Availability availability = core::Availability::Unavailable;
    std::vector<BluetoothAdapter> adapters;
    std::vector<BluetoothDevice> devices;
    bool operator==(const BluetoothState&) const = default;
};

class BluetoothService final : public core::Module {
public:
    using Completion = dbus::BusConnection::Completion;
    explicit BluetoothService(dbus::BusConnection& systemBus);
    ~BluetoothService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;
    const core::Observable<BluetoothState>& state() const noexcept;

    // The start deadline also ends this client's discovery session. Stop can end it earlier.
    Result<void> setPowered(std::string_view adapter, bool, core::MonoTime deadline, Completion);
    Result<void> startDiscovery(std::string_view adapter, core::MonoTime deadline, Completion);
    Result<void> stopDiscovery(std::string_view adapter, core::MonoTime deadline, Completion);
    Result<void> connect(std::string_view pairedDevice, core::MonoTime deadline, Completion);
    Result<void> disconnect(std::string_view pairedDevice, core::MonoTime deadline, Completion);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
