#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <string_view>

#include <systemd/sd-bus.h>
#include <jgt/services/media.hpp>

namespace jgt::services::media_detail {

constexpr std::size_t maxPlayers = 32;
constexpr std::size_t maxText = 512;
constexpr std::size_t maxArtists = 16;
constexpr std::size_t maxMetadataEntries = 64;
constexpr std::string_view playerPrefix = "org.mpris.MediaPlayer2.";

inline auto invalidData() noexcept {
    return fail(ErrorCode::DBUS_003, "Invalid MPRIS payload");
}

inline bool validText(std::string_view text) noexcept {
    if (text.size() > maxText) return false;
    while (!text.empty()) {
        const auto first = static_cast<unsigned char>(text.front());
        if (first == 0 || first > 0xF4 || (first >= 0x80 && first < 0xC2)) return false;
        const std::size_t size = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
        if (text.size() < size) return false;
        if (size > 1) {
            const auto second = static_cast<unsigned char>(text[1]);
            if ((first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0) ||
                (first == 0xF0 && second < 0x90) || (first == 0xF4 && second >= 0x90)) return false;
            for (std::size_t i = 1; i < size; ++i) {
                if ((static_cast<unsigned char>(text[i]) & 0xC0u) != 0x80u) return false;
            }
        }
        text.remove_prefix(size);
    }
    return true;
}

inline bool validOwner(const std::string& name) noexcept {
    return name.size() <= 255 && name.starts_with(':') &&
           name.find('\0') == std::string::npos && sd_bus_service_name_is_valid(name.c_str()) > 0;
}

inline bool validName(const std::string& name) noexcept {
    if (name.size() > 255 || !name.starts_with(playerPrefix) ||
        name.find('\0') != std::string::npos || sd_bus_service_name_is_valid(name.c_str()) <= 0) return false;
    const auto instance = std::string_view(name).substr(playerPrefix.size());
    return instance != "playerctld" && !instance.starts_with("playerctld.");
}

enum class MetadataField { TrackId, Title, Artist, Album, Length, ArtUrl };

struct MetadataKey {
    std::string_view name;
    const char* signature;
    MetadataField field;
};

inline constexpr std::array metadataKeys{
    MetadataKey{"mpris:trackid", "o", MetadataField::TrackId},
    MetadataKey{"xesam:title", "s", MetadataField::Title},
    MetadataKey{"xesam:artist", "as", MetadataField::Artist},
    MetadataKey{"xesam:album", "s", MetadataField::Album},
    MetadataKey{"mpris:length", "x", MetadataField::Length},
    MetadataKey{"mpris:artUrl", "s", MetadataField::ArtUrl},
};

struct ObjectPath { std::string_view text; };
using MetadataValue = std::variant<std::monostate, ObjectPath, std::string_view,
                                   std::vector<std::string_view>, std::int64_t>;
using MetadataEntry = std::pair<std::string_view, MetadataValue>;

inline Result<TrackMetadata> parseMetadata(std::span<const MetadataEntry> entries) {
    if (entries.size() > maxMetadataEntries) return invalidData();
    TrackMetadata result;
    std::array<bool, metadataKeys.size()> seen{};
    for (const auto& [key, value] : entries) {
        if (!validText(key)) return invalidData();
        const auto entry = std::ranges::find(metadataKeys, key, &MetadataKey::name);
        if (entry == metadataKeys.end()) continue;
        if (std::exchange(seen[static_cast<std::size_t>(entry->field)], true)) return invalidData();
        switch (entry->field) {
        case MetadataField::TrackId: {
            const auto* path = std::get_if<ObjectPath>(&value);
            if (!path || !validText(path->text)) return invalidData();
            std::string id(path->text);
            if (sd_bus_object_path_is_valid(id.c_str()) <= 0) return invalidData();
            result.trackId = std::move(id);
            break;
        }
        case MetadataField::Artist: {
            const auto* artists = std::get_if<std::vector<std::string_view>>(&value);
            if (!artists || artists->size() > maxArtists) return invalidData();
            for (const auto text : *artists) {
                if (!validText(text)) return invalidData();
                result.artists.emplace_back(text);
            }
            break;
        }
        case MetadataField::Length: {
            const auto* length = std::get_if<std::int64_t>(&value);
            if (!length || *length < 0) return invalidData();
            result.length = std::chrono::microseconds(*length);
            break;
        }
        case MetadataField::Title:
        case MetadataField::Album:
        case MetadataField::ArtUrl: {
            const auto* text = std::get_if<std::string_view>(&value);
            if (!text || !validText(*text)) return invalidData();
            if (entry->field == MetadataField::Title) result.title.emplace(*text);
            else if (entry->field == MetadataField::Album) result.album.emplace(*text);
            else if (text->starts_with("file://") || text->starts_with("https://")) result.artUrl.emplace(*text);
            break;
        }
        }
    }
    return result;
}

inline std::optional<PlaybackStatus> playback(std::string_view value) noexcept {
    if (value == "Playing") return PlaybackStatus::Playing;
    if (value == "Paused") return PlaybackStatus::Paused;
    if (value == "Stopped") return PlaybackStatus::Stopped;
    return {};
}

inline std::optional<LoopStatus> loopStatus(std::string_view value) noexcept {
    if (value == "None") return LoopStatus::None;
    if (value == "Track") return LoopStatus::Track;
    if (value == "Playlist") return LoopStatus::Playlist;
    return {};
}

struct SelectionRank {
    std::string_view owner;
    PlaybackStatus playback;
    std::uint64_t playingSince = 0;
    std::uint64_t changed = 0;
};

inline bool preferred(const SelectionRank& left, const SelectionRank& right) noexcept {
    const bool leftPlaying = left.playback == PlaybackStatus::Playing;
    const bool rightPlaying = right.playback == PlaybackStatus::Playing;
    if (leftPlaying != rightPlaying) return leftPlaying;
    if (leftPlaying && left.playingSince != right.playingSince) return left.playingSince > right.playingSince;
    if (left.changed != right.changed) return left.changed > right.changed;
    return left.owner < right.owner;
}

inline std::optional<std::chrono::microseconds> extrapolate(const MediaPlayer& player,
                                                          core::MonoTime now) noexcept {
    using Position = std::chrono::microseconds;
    if (!player.position) return {};
    auto cap = player.metadata ? player.metadata->length.value_or(Position::max()) : Position::max();
    cap = std::max(Position::zero(), cap);
    const auto base = std::clamp(player.position->value, Position::zero(), cap);
    if (player.playback != PlaybackStatus::Playing || now <= player.position->sampledAt ||
        !std::isfinite(player.rate) || player.rate == 0) return base;

    using Precise = std::chrono::duration<long double, std::micro>;
    const auto passed = Precise(now.time_since_epoch()) - Precise(player.position->sampledAt.time_since_epoch());
    const auto advanced = passed.count() * static_cast<long double>(player.rate);
    if (advanced >= static_cast<long double>((cap - base).count())) return cap;
    if (advanced <= -static_cast<long double>(base.count())) return Position::zero();
    return base + Position(static_cast<Position::rep>(advanced));
}

} // namespace jgt::services::media_detail
