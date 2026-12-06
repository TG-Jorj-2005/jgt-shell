#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>
#include <unistd.h>

#include "media/media_wire.hpp"

using namespace jgt;
using namespace jgt::services;
using namespace jgt::services::media_detail;
using namespace std::chrono_literals;

namespace {

struct TestMessage {
    TestMessage() {
        int fds[2];
        REQUIRE(pipe(fds) == 0);
        os::UniqueFd input(fds[0]);
        os::UniqueFd output(fds[1]);
        sd_bus* connection = nullptr;
        REQUIRE(sd_bus_new(&connection) >= 0);
        bus.reset(connection);
        REQUIRE(sd_bus_set_fd(bus.get(), input.get(), output.get()) >= 0);
        (void)input.release();
        (void)output.release();
        // A pipe-backed sd-bus instance builds wire messages without a bus connection.
        REQUIRE(dbus::detail::startWithoutFds(bus.get()) >= 0);
        sd_bus_message* raw = nullptr;
        REQUIRE(sd_bus_message_new_signal(bus.get(), &raw, playerPath, properties, "PropertiesChanged") >= 0);
        message.reset(raw);
    }

    sd_bus_message* seal() {
        REQUIRE(sd_bus_message_seal(message.get(), 1, 0) >= 0);
        REQUIRE(sd_bus_message_rewind(message.get(), true) > 0);
        return message.get();
    }

    std::unique_ptr<sd_bus, decltype(&sd_bus_close_unref)> bus{nullptr, sd_bus_close_unref};
    std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)> message{nullptr, sd_bus_message_unref};
};

} // namespace

TEST_CASE("MPRIS metadata validates known fields and keeps permitted art URLs", "[media]") {
    const std::array entries{
        MetadataEntry{"mpris:trackid", ObjectPath{"/track/one"}},
        MetadataEntry{"xesam:title", std::string_view("title")},
        MetadataEntry{"xesam:artist", std::vector<std::string_view>{"artist", "é"}},
        MetadataEntry{"xesam:album", std::string_view("album")},
        MetadataEntry{"mpris:length", std::int64_t(1500000)},
        MetadataEntry{"mpris:artUrl", std::string_view("https://example.invalid/art")},
        MetadataEntry{"ignored:key", {}},
    };
    const auto parsed = parseMetadata(entries);
    REQUIRE(parsed);
    CHECK(parsed->trackId == "/track/one");
    CHECK(parsed->title == "title");
    CHECK(parsed->artists.size() == 2);
    CHECK(parsed->album == "album");
    CHECK(parsed->length == 1500ms);
    CHECK(parsed->artUrl == "https://example.invalid/art");

    auto art = entries;
    art[5].second = std::string_view("file:///media/art");
    CHECK(parseMetadata(art)->artUrl == "file:///media/art");
    art[5].second = std::string_view("http://example.invalid/art");
    CHECK_FALSE(parseMetadata(art)->artUrl);
}

TEST_CASE("MPRIS metadata rejects wrong types, duplicates, malformed text and over-limit values", "[media]") {
    const auto invalid = [](std::initializer_list<MetadataEntry> entries) {
        const auto result = parseMetadata(std::span(entries.begin(), entries.size()));
        REQUIRE_FALSE(result);
        CHECK(result.error().code == ErrorCode::DBUS_003);
    };
    const std::string exact(maxText, 'x');
    const std::string oversized(maxText + 1, 'x');
    const std::array boundary{MetadataEntry{"xesam:title", std::string_view(exact)}};
    CHECK(parseMetadata(boundary));
    invalid({{"xesam:title", std::string_view(oversized)}});
    invalid({{"xesam:title", std::string_view("\xED\xA0\x80")}});
    invalid({{"xesam:artist", std::vector<std::string_view>(maxArtists + 1, "artist")}});
    invalid({{"xesam:artist", std::string_view("artist")}});
    invalid({{"mpris:trackid", std::string_view("/track/one")}});
    invalid({{"mpris:trackid", ObjectPath{"/bad-path"}}});
    invalid({{"mpris:length", std::int64_t(-1)}});
    invalid({{"xesam:title", std::string_view("one")}, {"xesam:title", std::string_view("two")}});
}

TEST_CASE("MPRIS wire parser isolates malformed metadata from other player properties", "[media]") {
    TestMessage test;
    auto* msg = test.message.get();
    SECTION("valid metadata can contain unknown nested variants") {
        REQUIRE(sd_bus_message_append(msg, "a{sv}", 2,
            "Metadata", "a{sv}", 4, "mpris:trackid", "o", "/track/one", "xesam:title", "s", "title",
            "xesam:artist", "as", 2, "artist", "é", "unknown:key", "a{sv}", 1, "nested", "au", 1, 1U,
            "CanSeek", "b", 1) >= 0);
        const auto patch = readProperties(test.seal(), Domain::Player);
        REQUIRE(patch);
        const auto& metadata = patch->at(Field::Metadata);
        CHECK_FALSE(metadata.malformed);
        REQUIRE(std::holds_alternative<TrackMetadata>(metadata.value));
        const auto& track = std::get<TrackMetadata>(metadata.value);
        CHECK(track.trackId == "/track/one");
        CHECK(track.title == "title");
        CHECK((track.artists == std::vector<std::string>{"artist", "é"}));
        CHECK(std::get<bool>(patch->at(Field::CanSeek).value));
    }
    SECTION("a wrong nested variant rejects metadata and preserves capabilities") {
        REQUIRE(sd_bus_message_append(msg, "a{sv}", 2,
            "Metadata", "a{sv}", 1, "xesam:title", "u", 1U, "CanSeek", "b", 1) >= 0);
        const auto patch = readProperties(test.seal(), Domain::Player);
        REQUIRE(patch);
        CHECK(patch->at(Field::Metadata).malformed);
        CHECK(std::holds_alternative<std::monostate>(patch->at(Field::Metadata).value));
        CHECK(std::get<bool>(patch->at(Field::CanSeek).value));
    }
    SECTION("long display text is truncated, long URLs dropped and long unknown keys skipped") {
        // 511 ASCII bytes then a two-byte character: the cut must not split it.
        const std::string title = std::string(maxText - 1, 'a') + "\xC3\xA9" + "tail";
        const std::string artist(maxText + 100, 'b');
        const std::string url = "https://example.invalid/" + std::string(maxText, 'c');
        const std::string lyrics(64 * 1024, 'l');
        REQUIRE(sd_bus_message_append(msg, "a{sv}", 2,
            "Metadata", "a{sv}", 4, "xesam:title", "s", title.c_str(), "xesam:artist", "as", 1, artist.c_str(),
            "mpris:artUrl", "s", url.c_str(), "xesam:asText", "s", lyrics.c_str(), "CanSeek", "b", 1) >= 0);
        const auto patch = readProperties(test.seal(), Domain::Player);
        REQUIRE(patch);
        const auto& metadata = patch->at(Field::Metadata);
        CHECK_FALSE(metadata.malformed);
        REQUIRE(std::holds_alternative<TrackMetadata>(metadata.value));
        const auto& track = std::get<TrackMetadata>(metadata.value);
        CHECK(track.title == std::string(maxText - 1, 'a'));
        CHECK((track.artists == std::vector<std::string>{std::string(maxText, 'b')}));
        CHECK_FALSE(track.artUrl);
        CHECK(std::get<bool>(patch->at(Field::CanSeek).value));
    }
}

TEST_CASE("MPRIS selection prefers recent playback then recent change and stable owner order", "[media]") {
    const SelectionRank older{":1.1", PlaybackStatus::Playing, 1, 25};
    const SelectionRank newer{":1.2", PlaybackStatus::Playing, 2, 20};
    const SelectionRank paused{":1.3", PlaybackStatus::Paused, 5, 30};
    const SelectionRank stopped{":1.4", PlaybackStatus::Stopped, 6, 27};
    CHECK(preferred(newer, older));
    CHECK(preferred(older, paused));
    CHECK(preferred(paused, stopped));
    CHECK(preferred(paused, {":1.9", PlaybackStatus::Paused, 5, 30}));
    CHECK_FALSE(preferred(older, older));
    CHECK(playback("Playing") == PlaybackStatus::Playing);
    CHECK_FALSE(playback("invalid"));
    CHECK(loopStatus("Playlist") == LoopStatus::Playlist);
    CHECK_FALSE(loopStatus("invalid"));
    CHECK(validName("org.mpris.MediaPlayer2.mock.instance1"));
    CHECK_FALSE(validName("org.mpris.MediaPlayer2.playerctld"));
}

TEST_CASE("MPRIS position uses monotonic elapsed time, playback rate and track bounds", "[media]") {
    MediaPlayer model;
    const auto sampledAt = core::MonoTime(10s);
    CHECK_FALSE(model.positionAt(sampledAt));
    model.position = MediaPosition{3s, sampledAt};
    model.playback = PlaybackStatus::Playing;
    CHECK(model.positionAt(sampledAt - 2s) == 3s);
    CHECK(model.positionAt(sampledAt + 2s) == 5s);
    model.rate = 2;
    CHECK(model.positionAt(sampledAt + 2s) == 7s);
    model.metadata.emplace().length = 8s;
    CHECK(model.positionAt(sampledAt + 3s) == 8s);
    model.rate = -2;
    CHECK(model.positionAt(sampledAt + 1s) == 1s);
    CHECK(model.positionAt(sampledAt + 2s) == 0us);
    model.playback = PlaybackStatus::Paused;
    CHECK(model.positionAt(sampledAt + 6s) == 3s);
    model.metadata.reset();
    model.playback = PlaybackStatus::Playing;
    model.rate = 1;
    model.position = MediaPosition{std::chrono::microseconds::max() - 1us, sampledAt};
    CHECK(model.positionAt(sampledAt + 2s) == std::chrono::microseconds::max());
}
