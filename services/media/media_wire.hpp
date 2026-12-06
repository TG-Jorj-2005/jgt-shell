#pragma once

#include "media_values.hpp"

#include <cstring>

namespace jgt::services::media_detail {

inline constexpr char root[] = "org.mpris.MediaPlayer2";
inline constexpr char player[] = "org.mpris.MediaPlayer2.Player";
inline constexpr char playerPath[] = "/org/mpris/MediaPlayer2";
inline constexpr char properties[] = "org.freedesktop.DBus.Properties";
inline const dbus::Endpoint daemon{"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus"};

inline bool signature(sd_bus_message* message, const char* expected) noexcept {
    return sd_bus_message_has_signature(message, expected) > 0;
}

// Read only up to the application limit before copying a string out of sd-bus.
inline Result<std::string_view> readText(sd_bus_message* message, char type = 's') noexcept {
    const char* text{};
    if (sd_bus_message_read_basic(message, type, &text) <= 0) return invalidData();
    const auto size = strnlen(text, maxText + 1);
    const std::string_view view(text, size);
    if (!validText(view)) return invalidData();
    return view;
}

// Display text is cut at a code-point boundary instead of rejected: lyrics, long titles or
// comments must not hide the rest of the track. A cut URL would be wrong, so URLs are dropped.
enum class LongText { Truncate, Drop };
inline Result<std::string_view> readDisplayText(sd_bus_message* message, LongText policy) noexcept {
    const char* text{};
    if (sd_bus_message_read_basic(message, 's', &text) <= 0) return invalidData();
    auto size = strnlen(text, maxText + 1);
    if (size > maxText) {
        if (policy == LongText::Drop) return std::string_view{};
        size = maxText;
        while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u) --size;
    }
    const std::string_view view(text, size);
    if (!validText(view)) return invalidData();
    return view;
}

inline bool skipValue(sd_bus_message* message, unsigned& budget, unsigned depth = 0) noexcept {
    char type{};
    const char* contents{};
    if (budget == 0 || depth == 16 || sd_bus_message_peek_type(message, &type, &contents) <= 0) return false;
    --budget;
    if (!contents) {
        // Skipped values are never retained, so their length is irrelevant. sd-bus has already
        // validated string encoding when the message was received.
        const char types[]{type, '\0'};
        return sd_bus_message_skip(message, types) > 0;
    }
    if (sd_bus_message_enter_container(message, type, contents) <= 0) return false;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (!skipValue(message, budget, depth + 1)) return false;
    }
    return end > 0 && sd_bus_message_exit_container(message) >= 0;
}

inline bool variantHas(sd_bus_message* message, std::string_view expected) noexcept {
    char kind{};
    const char* contents{};
    return sd_bus_message_peek_type(message, &kind, &contents) > 0 &&
           kind == 'v' && contents && expected == contents;
}

inline Result<MetadataValue> readMetadataValue(sd_bus_message* message, const MetadataKey& key,
                                               unsigned& budget) {
    if (!variantHas(message, key.signature)) {
        if (!skipValue(message, budget)) return invalidData();
        return MetadataValue{};
    }
    if (sd_bus_message_enter_container(message, 'v', key.signature) <= 0) return invalidData();
    MetadataValue value;
    switch (key.field) {
    case MetadataField::Length: {
        std::int64_t length{};
        if (sd_bus_message_read_basic(message, 'x', &length) <= 0) return invalidData();
        value = length;
        break;
    }
    case MetadataField::Artist: {
        if (sd_bus_message_enter_container(message, 'a', "s") <= 0) return invalidData();
        std::vector<std::string_view> artists;
        bool valid = true;
        int end;
        while ((end = sd_bus_message_at_end(message, 0)) == 0) {
            if (budget == 0) return invalidData();
            --budget;
            auto artist = readDisplayText(message, LongText::Truncate);
            if (!artist || artists.size() == maxArtists) valid = false;
            else artists.push_back(*artist);
        }
        if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
        if (valid) value = std::move(artists);
        break;
    }
    default: {
        const auto text = key.field == MetadataField::TrackId ? readText(message, key.signature[0])
            : readDisplayText(message, key.field == MetadataField::ArtUrl ? LongText::Drop : LongText::Truncate);
        if (text) {
            if (key.field == MetadataField::TrackId) value = ObjectPath{*text};
            else value = *text;
        }
    }
    }
    if (sd_bus_message_exit_container(message) < 0) return invalidData();
    return value;
}

// A disengaged result value represents malformed metadata whose enclosing property
// was consumed. Other properties in the same message can still be applied.
inline Result<std::optional<TrackMetadata>> readMetadata(sd_bus_message* message, unsigned& budget) {
    if (sd_bus_message_enter_container(message, 'a', "{sv}") <= 0) return invalidData();
    std::vector<MetadataEntry> entries;
    std::size_t count = 0;
    bool valid = true;
    int entry;
    while ((entry = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
        if (budget == 0) return invalidData();
        --budget;
        const auto name = readText(message);
        const auto key = name ? std::ranges::find(metadataKeys, *name, &MetadataKey::name) : metadataKeys.end();
        if (!name || ++count > maxMetadataEntries) valid = false;
        if (valid && key != metadataKeys.end()) {
            auto value = readMetadataValue(message, *key, budget);
            if (!value) return invalidData();
            entries.emplace_back(*name, std::move(*value));
        } else if (!skipValue(message, budget)) {
            return invalidData();
        }
        if (sd_bus_message_exit_container(message) < 0) return invalidData();
    }
    if (entry < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    if (!valid) return std::nullopt;
    auto parsed = parseMetadata(entries);
    if (!parsed) return std::nullopt;
    return std::move(*parsed);
}

enum class Domain { Root, Player };
enum class Field {
    Identity, DesktopEntry, Playback, Loop, Shuffle, Volume, Rate, CanPlay, CanPause,
    CanNext, CanPrevious, CanSeek, CanControl, Metadata, Count
};
struct Property {
    std::string_view name;
    const char* signature;
    Field field;
    Domain domain = Domain::Player;
};
inline constexpr std::array fields{
    Property{"Identity", "s", Field::Identity, Domain::Root},
    Property{"DesktopEntry", "s", Field::DesktopEntry, Domain::Root},
    Property{"PlaybackStatus", "s", Field::Playback},
    Property{"LoopStatus", "s", Field::Loop},
    Property{"Shuffle", "b", Field::Shuffle},
    Property{"Volume", "d", Field::Volume},
    Property{"Rate", "d", Field::Rate},
    Property{"CanPlay", "b", Field::CanPlay},
    Property{"CanPause", "b", Field::CanPause},
    Property{"CanGoNext", "b", Field::CanNext},
    Property{"CanGoPrevious", "b", Field::CanPrevious},
    Property{"CanSeek", "b", Field::CanSeek},
    Property{"CanControl", "b", Field::CanControl},
    Property{"Metadata", "a{sv}", Field::Metadata},
};

using Value = std::variant<std::monostate, std::string, bool, double, PlaybackStatus, LoopStatus, TrackMetadata>;
struct Change {
    Value value;
    bool malformed = false;
};
using Patch = std::map<Field, Change>;

inline const Property* findProperty(std::string_view key, Domain domain) noexcept {
    const auto found = std::ranges::find(fields, key, &Property::name);
    return found != fields.end() && found->domain == domain ? &*found : nullptr;
}

inline Result<Value> readPropertyValue(sd_bus_message* message, const Property& property,
                                       unsigned& budget) {
    if (!variantHas(message, property.signature)) {
        if (!skipValue(message, budget)) return invalidData();
        return Value{};
    }
    if (sd_bus_message_enter_container(message, 'v', property.signature) <= 0) return invalidData();
    Value value;
    switch (property.signature[0]) {
    case 'b': {
        int flag{};
        if (sd_bus_message_read_basic(message, 'b', &flag) <= 0) return invalidData();
        value = flag != 0;
        break;
    }
    case 'd': {
        double number{};
        if (sd_bus_message_read_basic(message, 'd', &number) <= 0) return invalidData();
        if (std::isfinite(number) && (property.field != Field::Rate || number != 0)) value = number;
        break;
    }
    case 's': {
        if (auto text = readText(message)) {
            if (property.field == Field::Playback) {
                if (auto status = playback(*text)) value = *status;
            } else if (property.field == Field::Loop) {
                if (auto status = loopStatus(*text)) value = *status;
            } else {
                value = std::string(*text);
            }
        }
        break;
    }
    case 'a': {
        auto metadata = readMetadata(message, budget);
        if (!metadata) return invalidData();
        if (*metadata) value = std::move(**metadata);
        break;
    }
    }
    if (sd_bus_message_exit_container(message) < 0) return invalidData();
    return value;
}

inline Result<Patch> readProperties(sd_bus_message* message, Domain domain) {
    if (sd_bus_message_enter_container(message, 'a', "{sv}") <= 0) return invalidData();
    Patch changes;
    std::size_t count = 0;
    unsigned budget = 512;
    int entry;
    while ((entry = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
        if (++count > 128) return invalidData();
        const auto name = readText(message);
        if (!name) return invalidData();
        if (const auto* property = findProperty(*name, domain)) {
            auto value = readPropertyValue(message, *property, budget);
            if (!value) return invalidData();
            const bool malformed = std::holds_alternative<std::monostate>(*value);
            if (!changes.emplace(property->field, Change{std::move(*value), malformed}).second) {
                changes[property->field] = Change{.value = {}, .malformed = true};
            }
        } else if (!skipValue(message, budget)) {
            return invalidData();
        }
        if (sd_bus_message_exit_container(message) < 0) return invalidData();
    }
    if (entry < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    return changes;
}

inline Result<bool> readInvalidated(sd_bus_message* message, Domain domain, Patch& changes) {
    if (sd_bus_message_enter_container(message, 'a', "s") <= 0) return invalidData();
    std::size_t count = 0;
    bool refresh = false;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (++count > 128) return invalidData();
        const auto name = readText(message);
        if (!name) return invalidData();
        if (const auto* property = findProperty(*name, domain)) {
            const bool inserted = changes.emplace(property->field, Change{}).second;
            if (inserted) refresh = true;
            else changes[property->field] = Change{.value = {}, .malformed = true};
        }
    }
    if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    return refresh;
}

} // namespace jgt::services::media_detail
