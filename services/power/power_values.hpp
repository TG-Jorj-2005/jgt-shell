#pragma once

#include <cmath>

#include <jgt/services/power.hpp>

#include "../dbus/properties.hpp"

namespace jgt::services::detail {

template <class T>
const T* property(const dbus::PropertyMap& values, std::string_view key) noexcept {
    const auto found = values.find(key);
    return found == values.end() ? nullptr : std::get_if<T>(&found->second);
}

inline Result<std::optional<BatteryState>> battery(const dbus::PropertyMap& values) noexcept {
    const auto present = property<bool>(values, "IsPresent");
    if (!present) return dbus::detail::invalidData();
    if (!*present) return std::nullopt;

    const auto type = property<std::uint32_t>(values, "Type");
    const auto state = property<std::uint32_t>(values, "State");
    const auto percentage = property<double>(values, "Percentage");
    const auto empty = property<std::int64_t>(values, "TimeToEmpty");
    const auto full = property<std::int64_t>(values, "TimeToFull");
    if (!type || !state || *state > static_cast<std::uint32_t>(ChargeState::PendingDischarge) ||
        !percentage || !std::isfinite(*percentage) || *percentage < 0 || *percentage > 100 ||
        !empty || *empty < -1 || !full || *full < -1) return dbus::detail::invalidData();

    const auto duration = [](std::int64_t seconds) -> std::optional<std::chrono::seconds> {
        if (seconds <= 0) return {};
        return std::chrono::seconds(seconds);
    };
    return BatteryState{*type, static_cast<ChargeState>(*state), *percentage, duration(*empty), duration(*full)};
}

inline bool validProfileState(const dbus::PropertyMap& values) noexcept {
    const auto active = property<std::string>(values, "ActiveProfile");
    const auto profiles = property<std::vector<std::string>>(values, "Profiles");
    return active && profiles && dbus::detail::validProfiles(*profiles) &&
           (active->empty() || dbus::detail::hasProfile(*profiles, *active));
}

} // namespace jgt::services::detail
