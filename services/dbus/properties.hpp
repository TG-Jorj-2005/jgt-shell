#pragma once

#include <jgt/services/dbus.hpp>

struct sd_bus_message;

namespace jgt::services::dbus::detail {

constexpr std::size_t maxString = 256;
constexpr std::size_t maxProfiles = 16;

inline auto invalidData() noexcept {
    return fail(ErrorCode::DBUS_003, "Invalid D-Bus payload");
}

bool validProfileName(std::string_view name) noexcept;
bool validProfiles(std::span<const std::string> names) noexcept;
bool hasProfile(std::span<const std::string> names, std::string_view name) noexcept;

const char* signature(BasicType type) noexcept;
bool hasSignature(sd_bus_message* message, const char* expected) noexcept;
Result<std::string_view> readString(sd_bus_message* message) noexcept;
Result<BasicValue> readBasic(sd_bus_message* message, BasicType type);
Result<ReplyValues> readReply(sd_bus_message* message, std::span<const BasicType> types);
Result<PropertyValue> readProperty(sd_bus_message* message, PropertyType type);
Result<PropertyMap> readProperties(sd_bus_message* message, const PropertySchema& schema);
Result<std::optional<PropertyChanges>> readChanges(sd_bus_message* message,
    std::string_view interface, const PropertySchema& schema);
int appendBasic(sd_bus_message* message, const BasicValue& value, bool variant = false) noexcept;

} // namespace jgt::services::dbus::detail
