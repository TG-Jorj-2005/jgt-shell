#pragma once

#include <jgt/core/module.hpp>
#include <jgt/services/dbus.hpp>

namespace jgt::services {

struct NetworkManagerState {
    std::uint32_t state, connectivity;
    bool wirelessEnabled, wirelessHardwareEnabled, networkingEnabled;
    bool operator==(const NetworkManagerState&) const = default;
};

struct NetworkConnection {
    std::string path, type, id;
    std::uint32_t state;
    bool operator==(const NetworkConnection&) const = default;
};

struct NetworkDevice {
    std::string path, interface;
    std::uint32_t type, state;
    bool operator==(const NetworkDevice&) const = default;
};

struct WifiAccessPoint {
    std::string path;
    dbus::Bytes ssid;
    std::string displaySsid;
    std::uint8_t strength;
    std::uint32_t flags, wpaFlags, rsnFlags;
    bool operator==(const WifiAccessPoint&) const = default;
};

struct SavedWifiProfile {
    std::string path, name;
    std::optional<std::string> activePath;
    bool operator==(const SavedWifiProfile&) const = default;
};

struct NetworkState {
    core::Availability availability = core::Availability::Unavailable;
    std::optional<NetworkManagerState> manager;
    std::optional<NetworkConnection> primary;
    std::vector<NetworkDevice> devices;
    std::optional<std::string> wirelessDevice;
    std::vector<WifiAccessPoint> accessPoints;
    dbus::ObjectPaths savedConnections, activeConnections;
    std::vector<SavedWifiProfile> wifiProfiles;
    bool wifiProfileActivityKnown = false;
    bool operator==(const NetworkState&) const = default;
};

class NetworkService final : public core::Module {
public:
    using Completion = dbus::BusConnection::Completion;
    explicit NetworkService(dbus::BusConnection& systemBus);
    ~NetworkService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;
    const core::Observable<NetworkState>& state() const noexcept;

    Result<void> setWirelessEnabled(bool, core::MonoTime deadline, Completion);
    Result<void> activateConnection(std::string_view saved, std::string_view device,
                                    core::MonoTime deadline, Completion);
    Result<void> deactivateConnection(std::string_view active, core::MonoTime deadline, Completion);
    Result<void> requestScan(core::MonoTime deadline, Completion);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
