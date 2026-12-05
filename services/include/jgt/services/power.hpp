#pragma once

#include <jgt/core/module.hpp>
#include <jgt/services/dbus.hpp>

namespace jgt::services {

enum class ChargeState : std::uint32_t {
    Unknown, Charging, Discharging, Empty, FullyCharged, PendingCharge, PendingDischarge
};

struct BatteryState {
    std::uint32_t type; // UPower device type
    ChargeState state;
    double percentage;
    std::optional<std::chrono::seconds> timeToEmpty;
    std::optional<std::chrono::seconds> timeToFull;
    bool operator==(const BatteryState&) const = default;
};

struct PowerState {
    core::Availability upowerAvailability = core::Availability::Unavailable;
    core::Availability profilesAvailability = core::Availability::Unavailable;
    std::optional<BatteryState> battery;
    std::optional<bool> onBattery;
    std::vector<std::string> profiles;
    std::optional<std::string> activeProfile;
    bool operator==(const PowerState&) const = default;
};

class PowerService final : public core::Module {
public:
    using Completion = dbus::BusConnection::Completion;

    // The host owns and starts the system bus, which outlives the module.
    explicit PowerService(dbus::BusConnection& systemBus);
    ~PowerService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;

    const core::Observable<PowerState>& state() const noexcept;
    // One explicit action at a time. An owner or connection change cancels pending delivery
    // from the old provider and completes the action with an error.
    Result<void> setProfile(std::string_view name, Completion completion);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
