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
bool validText(std::string_view value) noexcept;
Result<std::string_view> readString(sd_bus_message* message) noexcept;
Result<BasicValue> readBasic(sd_bus_message* message, BasicType type);
Result<ReplyValues> readReply(sd_bus_message* message, std::span<const BasicType> types);
Result<PropertyValue> readProperty(sd_bus_message* message, PropertyType type);
Result<ObjectPath> readPath(sd_bus_message*);
Result<ObjectPaths> readPaths(sd_bus_message*, std::size_t limit);
Result<PropertyMap> readProperties(sd_bus_message*, const PropertySchema&,
                                  bool* malformed = nullptr);
bool skipBounded(sd_bus_message*, unsigned& budget) noexcept;
Result<std::optional<PropertyChanges>> readChanges(sd_bus_message* message,
    std::string_view interface, const PropertySchema& schema);
int appendBasic(sd_bus_message* message, const BasicValue& value, bool variant = false) noexcept;

template<class T>
const T* field(const PropertyMap& values, std::string_view key) {
    auto entry = values.find(key);
    return entry == values.end() ? nullptr : std::get_if<T>(&entry->second);
}

inline const std::string* textField(const PropertyMap& values, std::string_view name) {
    const auto* value = field<std::string>(values, name);
    return value && value->size() <= maxString && validText(*value) ? value : nullptr;
}

} // namespace jgt::services::dbus::detail
