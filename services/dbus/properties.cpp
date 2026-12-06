#include "properties.hpp"

#include <algorithm>
#include <cerrno>
#include <string_view>
#include <array>
#include <cmath>
#include <cstring>
#include <systemd/sd-bus.h>

namespace jgt::services::dbus::detail {
namespace {

constexpr std::size_t maxProperties = 128;
constexpr std::size_t maxProfileFields = 16;
constexpr unsigned maxIgnoredValues = 512;

const char* signature(PropertyType type) noexcept {
    constexpr std::array signatures{"b", "u", "x", "d", "s", "aa{sv}", "o", "ao", "y", "ay"};
    const auto index = static_cast<std::size_t>(type);
    return index < signatures.size() ? signatures[index] : nullptr;
}

// Walk ignored variants without allocating and cap nested arrays as well.
bool skipValue(sd_bus_message* message, unsigned& budget, unsigned depth = 0) noexcept {
    char type{};
    const char* contents{};
    if (budget == 0 || depth == 16 || sd_bus_message_peek_type(message, &type, &contents) <= 0) {
        return false;
    }
    --budget;
    if (contents == nullptr) {
        if (type == 's') return readString(message).has_value();
        if (type == 'o' || type == 'g') {
            const char* text{};
            return sd_bus_message_read_basic(message, type, &text) > 0 &&
                   strnlen(text, maxString + 1) <= maxString;
        }
        if (type == 'h') return false;
        const char types[]{type, '\0'};
        return sd_bus_message_skip(message, types) > 0;
    }
    // An array of fixed-size elements (SSIDs, MAC addresses, certificate blobs)
    // is read in one O(1) step, so it costs one unit instead of one per element.
    if (type == 'a' && contents[0] != '\0' && contents[1] == '\0' &&
        std::string_view("ybnqiuxtd").contains(contents[0])) {
        // A foreign-endian array of multi-byte elements cannot be read in place (EOPNOTSUPP);
        // it is walked below, one budget unit per element.
        const void* data{};
        std::size_t size{};
        const int read = sd_bus_message_read_array(message, contents[0], &data, &size);
        if (read != -EOPNOTSUPP) return read >= 0;
    }
    if (sd_bus_message_enter_container(message, type, contents) <= 0) return false;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (!skipValue(message, budget, depth + 1)) return false;
    }
    return end > 0 && sd_bus_message_exit_container(message) >= 0;
}

Result<std::vector<std::string>> readProfiles(sd_bus_message* message) {
    std::vector<std::string> names;
    if (sd_bus_message_enter_container(message, 'a', "a{sv}") <= 0) return invalidData();
    int entry;
    unsigned budget = maxIgnoredValues;
    while ((entry = sd_bus_message_enter_container(message, 'a', "{sv}")) > 0) {
        if (names.size() == maxProfiles) return invalidData();
        std::optional<std::string> name;
        std::size_t fields = 0;
        int field;
        while ((field = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
            if (++fields > maxProfileFields) return invalidData();
            auto key = readString(message);
            if (!key) return invalidData();
            if (*key == "Profile") {
                if (name || sd_bus_message_enter_container(message, 'v', "s") <= 0) return invalidData();
                auto value = readString(message);
                if (!value || !validProfileName(*value) ||
                    sd_bus_message_exit_container(message) < 0) return invalidData();
                name.emplace(*value);
            } else if (!skipValue(message, budget)) {
                return invalidData();
            }
            if (sd_bus_message_exit_container(message) < 0) return invalidData();
        }
        if (field < 0 || !name || sd_bus_message_exit_container(message) < 0) return invalidData();
        names.push_back(std::move(*name));
    }
    if (entry < 0 || sd_bus_message_exit_container(message) < 0 || !validProfiles(names)) {
        return invalidData();
    }
    return names;
}

template <class T>
Result<BasicValue> readNumber(sd_bus_message* message, char type) noexcept {
    T number{};
    if (sd_bus_message_read_basic(message, type, &number) <= 0) return invalidData();
    if constexpr (std::is_same_v<T, int>) return BasicValue{number != 0};
    else {
        if constexpr (std::is_same_v<T, double>) {
            if (!std::isfinite(number)) return invalidData();
        }
        return BasicValue{number};
    }
}

} // namespace

bool validProfileName(std::string_view name) noexcept {
    return !name.empty() && name.size() <= maxString &&
           std::ranges::none_of(name, [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; });
}

bool validProfiles(std::span<const std::string> names) noexcept {
    if (names.size() > maxProfiles) return false;
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto previous = names.first(i);
        if (!validProfileName(names[i]) || std::ranges::find(previous, names[i]) != previous.end()) {
            return false;
        }
    }
    return true;
}

bool hasProfile(std::span<const std::string> names, std::string_view name) noexcept {
    return validProfileName(name) && std::ranges::find(names, name) != names.end();
}

const char* signature(BasicType type) noexcept {
    constexpr std::array signatures{"b", "u", "x", "d", "s"};
    const auto index = static_cast<std::size_t>(type);
    return index < signatures.size() ? signatures[index] : "";
}

bool hasSignature(sd_bus_message* message, const char* expected) noexcept {
    return sd_bus_message_has_signature(message, expected) > 0;
}

bool validText(std::string_view value) noexcept {
    // Text consumers require NUL-free UTF-8. Binary SSIDs with NUL retain their byte display.
    for (std::size_t offset = 0; offset < value.size();) {
        const auto first = static_cast<unsigned char>(value[offset++]);
        if (first < 0x80) {
            if (first == 0) return false;
            continue;
        }
        if (first < 0xc2 || first > 0xf4) return false;
        const std::size_t count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (value.size() - offset < count) return false;
        const auto second = static_cast<unsigned char>(value[offset]);
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
        for (std::size_t i = 0; i < count; ++i) {
            if ((static_cast<unsigned char>(value[offset++]) & 0xc0) != 0x80) return false;
        }
    }
    return true;
}

Result<std::string_view> readString(sd_bus_message* message) noexcept {
    const char* text{};
    if (sd_bus_message_read_basic(message, 's', &text) <= 0) return invalidData();
    const auto size = strnlen(text, maxString + 1);
    if (size > maxString) return invalidData();
    const std::string_view value(text, size);
    if (!validText(value)) return invalidData();
    return value;
}

Result<BasicValue> readBasic(sd_bus_message* message, BasicType type) {
    switch (type) {
    case BasicType::Boolean: return readNumber<int>(message, 'b');
    case BasicType::UInt32: return readNumber<std::uint32_t>(message, 'u');
    case BasicType::Int64: return readNumber<std::int64_t>(message, 'x');
    case BasicType::Double: return readNumber<double>(message, 'd');
    case BasicType::String: {
        auto value = readString(message);
        if (!value) return invalidData();
        return BasicValue{std::string(*value)};
    }
    }
    return invalidData();
}

Result<ReplyValues> readReply(sd_bus_message* message, std::span<const BasicType> types) {
    std::string expected;
    for (auto type : types) expected += signature(type);
    if (!hasSignature(message, expected.c_str())) return invalidData();
    ReplyValues values;
    values.reserve(types.size());
    for (auto type : types) {
        auto value = readBasic(message, type);
        if (!value) return std::unexpected(value.error());
        values.push_back(std::move(*value));
    }
    return values;
}

bool skipBounded(sd_bus_message* message, unsigned& budget) noexcept {
    return skipValue(message, budget);
}

Result<ObjectPath> readPath(sd_bus_message* message) {
    const char* path{};
    if (sd_bus_message_read_basic(message, 'o', &path) <= 0 ||
        strnlen(path, maxString + 1) > maxString || sd_bus_object_path_is_valid(path) <= 0) {
        return invalidData();
    }
    return ObjectPath{path};
}

Result<ObjectPaths> readPaths(sd_bus_message* message, std::size_t limit) {
    if (sd_bus_message_enter_container(message, 'a', "o") <= 0) return invalidData();
    ObjectPaths paths;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (paths.size() == limit) return invalidData();
        auto path = readPath(message);
        if (!path || std::ranges::find(paths, *path) != paths.end()) return invalidData();
        paths.push_back(std::move(*path));
    }
    if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    return paths;
}

Result<PropertyValue> readProperty(sd_bus_message* message, PropertyType type) {
    const auto* expected = signature(type);
    if (!expected || sd_bus_message_enter_container(message, 'v', expected) <= 0) return invalidData();
    if (type == PropertyType::Profiles) {
        auto profiles = readProfiles(message);
        if (!profiles || sd_bus_message_exit_container(message) < 0) return invalidData();
        return PropertyValue{std::move(*profiles)};
    }
    if (type == PropertyType::Path || type == PropertyType::Paths) {
        Result<PropertyValue> result;
        if (type == PropertyType::Path) {
            result = readPath(message).transform([](auto path) { return PropertyValue{std::move(path)}; });
        } else {
            result = readPaths(message, 256).transform([](auto paths) { return PropertyValue{std::move(paths)}; });
        }
        if (sd_bus_message_exit_container(message) < 0) return invalidData();
        return result;
    }
    if (type == PropertyType::Byte) {
        std::uint8_t byte{};
        if (sd_bus_message_read_basic(message, 'y', &byte) <= 0 ||
            sd_bus_message_exit_container(message) < 0) return invalidData();
        return PropertyValue{byte};
    }
    if (type == PropertyType::Bytes) {
        const void* data{};
        std::size_t size{};
        if (sd_bus_message_read_array(message, 'y', &data, &size) <= 0 || size > 32 ||
            sd_bus_message_exit_container(message) < 0) return invalidData();
        if (size == 0) return PropertyValue{Bytes{}};
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        return PropertyValue{Bytes(bytes, bytes + size)};
    }
    auto value = readBasic(message, static_cast<BasicType>(type));
    if (sd_bus_message_exit_container(message) < 0 || !value) return invalidData();
    return std::visit([](auto&& item) -> PropertyValue { return std::move(item); }, std::move(*value));
}

Result<PropertyMap> readProperties(sd_bus_message* message, const PropertySchema& schema, bool* malformed) {
    if (sd_bus_message_enter_container(message, 'a', "{sv}") <= 0) return invalidData();
    PropertyMap properties;
    std::size_t count = 0;
    unsigned budget = maxIgnoredValues;
    int entry;
    while ((entry = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
        if (++count > maxProperties) return invalidData();
        auto key = readString(message);
        if (!key) return invalidData();
        if (auto expected = schema.find(*key); expected != schema.end()) {
            char type{};
            const char* contents{};
            if (malformed && sd_bus_message_peek_type(message, &type, &contents) > 0 &&
                type == 'v' && std::string_view(contents) != signature(expected->second)) {
                if (!skipValue(message, budget)) return invalidData();
                *malformed = true;
            } else {
                auto value = readProperty(message, expected->second);
                if (!value || !properties.emplace(expected->first, std::move(*value)).second) {
                    if (!malformed) return invalidData();
                    *malformed = true;
                }
            }
        } else if (!skipValue(message, budget)) {
            return invalidData();
        }
        if (sd_bus_message_exit_container(message) < 0) return invalidData();
    }
    if (entry < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    return properties;
}

Result<std::optional<PropertyChanges>> readChanges(sd_bus_message* message,
    std::string_view interface, const PropertySchema& schema) {
    if (!hasSignature(message, "sa{sv}as")) return invalidData();
    auto reportedInterface = readString(message);
    if (!reportedInterface) return invalidData();
    if (*reportedInterface != interface) return std::nullopt;
    auto changed = readProperties(message, schema);
    if (!changed || sd_bus_message_enter_container(message, 'a', "s") <= 0) return invalidData();
    PropertyChanges result{std::move(*changed), {}};
    std::size_t count = 0;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (++count > maxProperties) return invalidData();
        auto name = readString(message);
        if (!name) return invalidData();
        if (!schema.contains(*name)) continue;
        if (result.changed.contains(*name) ||
            std::ranges::find(result.invalidated, *name) != result.invalidated.end()) return invalidData();
        result.invalidated.emplace_back(*name);
    }
    if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    return result;
}

int appendBasic(sd_bus_message* message, const BasicValue& value, bool variant) noexcept {
    const auto* type = signature(static_cast<BasicType>(value.index()));
    if (variant) {
        const int opened = sd_bus_message_open_container(message, 'v', type);
        if (opened < 0) return opened;
    }
    const int written = std::visit([&](const auto& item) -> int {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::string>) {
            if (item.size() > maxString || item.find('\0') != std::string::npos) return -EINVAL;
            return sd_bus_message_append_basic(message, 's', item.c_str());
        } else if constexpr (std::is_same_v<T, bool>) {
            const int boolean = item;
            return sd_bus_message_append_basic(message, 'b', &boolean);
        } else {
            return sd_bus_message_append_basic(message, *type, &item);
        }
    }, value);
    return written >= 0 && variant ? sd_bus_message_close_container(message) : written;
}

} // namespace jgt::services::dbus::detail
