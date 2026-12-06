#pragma once

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <set>
#include <systemd/sd-bus.h>

#include "model.hpp"

namespace jgt::services::notifications {

inline Result<std::string_view> readText(sd_bus_message* message, char type, std::size_t limit) {
    const char* text{};
    if (sd_bus_message_read_basic(message, type, &text) <= 0) return invalid();
    const auto size = strnlen(text, limit + 1);
    const std::string_view value(text, size);
    if (!validText(value, limit)) return invalid();
    return value;
}

inline bool skipHintValue(sd_bus_message* message, unsigned& budget, unsigned depth = 0) {
    char type{};
    const char* signature{};
    if (budget == 0 || depth == 12 || sd_bus_message_peek_type(message, &type, &signature) <= 0) {
        return false;
    }
    --budget;
    if (type == 'h') return false;
    // Skipped values are never retained; sd-bus validated string encoding on receipt. A fixed-size
    // array (for example a deprecated icon_data byte array) is skipped as one value.
    if (!signature) {
        const char types[]{type, '\0'};
        return sd_bus_message_skip(message, types) > 0;
    }
    if (type == 'a' && signature[0] != '\0' && signature[1] == '\0' &&
        std::string_view("ybnqiuxtd").contains(signature[0])) {
        // sd_bus_message_skip walks array elements one by one; reading the fixed-size array
        // returns a pointer into the message in one step, so a large array costs one unit.
        // sd-bus cannot return a pointer into a foreign-endian array of multi-byte elements
        // (EOPNOTSUPP); such an array is walked below, one budget unit per element.
        const void* data{};
        std::size_t size{};
        const int read = sd_bus_message_read_array(message, signature[0], &data, &size);
        if (read != -EOPNOTSUPP) return read >= 0;
    }
    if (sd_bus_message_enter_container(message, type, signature) <= 0) return false;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (!skipHintValue(message, budget, depth + 1)) return false;
    }
    return end > 0 && sd_bus_message_exit_container(message) >= 0;
}

inline Result<std::shared_ptr<const NotificationImage>> readImage(sd_bus_message* message) {
    if (sd_bus_message_enter_container(message, 'v', "(iiibiiay)") <= 0 ||
        sd_bus_message_enter_container(message, 'r', "iiibiiay") <= 0) return invalid();
    ImageData input{};
    int alpha{};
    const void* bytes{};
    std::size_t size{};
    if (sd_bus_message_read(message, "iiibii", &input.width, &input.height, &input.rowstride,
                            &alpha, &input.bitsPerSample, &input.channels) <= 0 ||
        sd_bus_message_read_array(message, 'y', &bytes, &size) <= 0 ||
        sd_bus_message_exit_container(message) < 0 ||
        sd_bus_message_exit_container(message) < 0) return invalid();
    input.alpha = alpha != 0;
    input.bytes = {static_cast<const std::uint8_t*>(bytes), size};
    return decodeImage(input);
}

inline Result<void> readHints(sd_bus_message* message, Notification& value) {
    if (sd_bus_message_enter_container(message, 'a', "{sv}") <= 0) return invalid();
    std::set<std::string_view> known;
    unsigned budget = 512;
    int entry;
    while ((entry = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
        auto key = readText(message, 's', 128);
        if (!key || key->empty() || known.size() == maxHints || !known.insert(*key).second) return invalid();
        if (*key == "urgency") {
            std::uint8_t raw{};
            if (sd_bus_message_read(message, "v", "y", &raw) <= 0) return invalid();
            auto parsed = urgency(raw);
            if (!parsed) return invalid();
            value.urgency = *parsed;
        } else if (*key == "resident" || *key == "transient" || *key == "action-icons" ||
                   *key == "suppress-sound") {
            int flag{};
            if (sd_bus_message_read(message, "v", "b", &flag) <= 0) return invalid();
            if (*key == "resident") value.resident = flag != 0;
            if (*key == "transient") value.transient = flag != 0;
        } else if (*key == "image-data" || *key == "image_data" || *key == "icon_data") {
            if (value.image) return invalid();
            auto image = readImage(message);
            if (!image) return invalid();
            value.image = std::move(*image);
        } else if (*key == "category" || *key == "desktop-entry" || *key == "image-path" ||
                   *key == "image_path" || *key == "sound-file" || *key == "sound-name") {
            if (sd_bus_message_enter_container(message, 'v', "s") <= 0 ||
                !readText(message, 's', 512) || sd_bus_message_exit_container(message) < 0) return invalid();
        } else if (*key == "x" || *key == "y") {
            std::int32_t coordinate{};
            if (sd_bus_message_read(message, "v", "i", &coordinate) <= 0) return invalid();
        } else if (!skipHintValue(message, budget)) {
            return invalid();
        }
        if (sd_bus_message_exit_container(message) < 0) return invalid();
    }
    if (entry < 0 || sd_bus_message_exit_container(message) < 0) return invalid();
    return {};
}

struct NotifyRequest {
    Notification value;
    std::uint32_t replaces{};
    std::int32_t timeout{};
};

inline Result<NotifyRequest> readNotify(sd_bus_message* message) {
    if (sd_bus_message_has_signature(message, "susssasa{sv}i") <= 0) return invalid();
    NotifyRequest request;
    // Long display text is truncated, never rejected: a client must not lose a notification
    // because of its length. Only the abuse bound on the raw body rejects the request.
    auto app = readText(message, 's', maxWireBodyBytes);
    if (!app || sd_bus_message_read(message, "u", &request.replaces) <= 0) return invalid();
    auto icon = readText(message, 's', maxWireBodyBytes);
    auto summary = readText(message, 's', maxWireBodyBytes);
    auto body = readText(message, 's', maxWireBodyBytes);
    if (!icon || !summary || !body) return invalid();
    auto plain = plainBody(*body);
    if (!plain || sd_bus_message_enter_container(message, 'a', "s") <= 0) return invalid();
    request.value.appName = truncateText(*app, 128);
    // A cut icon name or path would be wrong, so an over-long one is dropped.
    request.value.appIcon = icon->size() > 512 ? std::string_view{} : *icon;
    request.value.summary = truncateText(*summary, 512);
    request.value.body = std::move(*plain);
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (request.value.actions.size() == maxActions) return invalid();
        auto key = readText(message, 's', maxActionKeyBytes);
        auto label = readText(message, 's', 256);
        if (!key || !label || key->empty() || std::ranges::any_of(request.value.actions,
            [&](const auto& action) { return action.key == *key; })) return invalid();
        request.value.actions.emplace_back(std::string(*key), std::string(*label));
    }
    if (end < 0 || sd_bus_message_exit_container(message) < 0 || !readHints(message, request.value) ||
        sd_bus_message_read(message, "i", &request.timeout) <= 0 || request.timeout < -1) return invalid();
    return request;
}

} // namespace jgt::services::notifications
