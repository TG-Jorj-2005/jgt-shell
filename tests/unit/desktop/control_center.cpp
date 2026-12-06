#include <jgt/desktop/control_center.hpp>
#include <jgt/desktop/media_widget.hpp>
#include <jgt/desktop/views.hpp>

#include <algorithm>
#include <limits>

#include <catch2/catch_test_macros.hpp>

using namespace jgt;
using namespace jgt::desktop;
using core::Availability;

namespace {

const ControlRow& rowFor(const std::vector<ControlRow>& rows, Control control) {
    auto row = std::ranges::find_if(rows, [control](const auto& candidate) {
        return candidate.action && candidate.action->kind == control;
    });
    REQUIRE(row != rows.end());
    return *row;
}

} // namespace

TEST_CASE("Control Center maps eligible saved and paired devices", "[unit][desktop]") {
    services::NetworkState network;
    network.availability = Availability::Available;
    network.manager = services::NetworkManagerState{70, 4, true, true, true};
    network.wirelessDevice = "/wireless";
    network.wifiProfiles = {{"/saved", "Saved WiFi", {}}, {"/used", "Current WiFi", "/active"}};
    network.wifiProfileActivityKnown = true;
    network.activeConnections = {{"/active"}, {"/ethernet"}};
    network.accessPoints = {{"/beacon", {}, "Unknown WiFi", 30, 0, 0, 0}};

    services::BluetoothState bluetooth;
    bluetooth.availability = Availability::Available;
    bluetooth.adapters = {{"/adapter", "Adapter", true, false, false}};
    bluetooth.devices = {{"/new", "/adapter", "Nearby", "", false, false, false, {}},
                         {"/paired", "/adapter", "Headphones", "", true, true, true, {}}};

    auto rows = controlRows({.network = &network, .bluetooth = &bluetooth});
    CHECK(rowFor(rows, Control::Wifi).enabled);
    CHECK_FALSE(rowFor(rows, Control::Wifi).action->enabled);
    CHECK(rowFor(rows, Control::WifiConnect).enabled);
    CHECK(rowFor(rows, Control::WifiConnect).action->target == "/saved");
    CHECK(rowFor(rows, Control::WifiDisconnect).action->target == "/active");
    CHECK(rowFor(rows, Control::WifiDisconnect).enabled);
    CHECK(rowFor(rows, Control::BluetoothDisconnect).action->target == "/paired");
    CHECK(std::ranges::none_of(rows, [](const auto& row) {
        return row.action && (row.action->target == "/new" || row.action->target == "/ethernet" ||
                              row.action->target == "/beacon");
    }));

    network.wifiProfileActivityKnown = false;
    rows = controlRows({.network = &network, .bluetooth = &bluetooth});
    CHECK_FALSE(rowFor(rows, Control::WifiConnect).enabled);
    CHECK_FALSE(rowFor(rows, Control::WifiDisconnect).enabled);

    network.manager->wirelessHardwareEnabled = false;
    network.manager->wirelessEnabled = false;
    bluetooth.adapters.front().powered = false;
    rows = controlRows({.network = &network, .bluetooth = &bluetooth});
    CHECK_FALSE(rowFor(rows, Control::Wifi).enabled);
    CHECK_FALSE(rowFor(rows, Control::WifiConnect).enabled);
    CHECK_FALSE(rowFor(rows, Control::BluetoothDisconnect).enabled);
    CHECK_FALSE(rowFor(rows, Control::DoNotDisturb).enabled);
}

TEST_CASE("Desktop media controls use the active player's current transport capabilities", "[unit][desktop]") {
    services::MediaState media;
    media.availability = Availability::Available;
    media.activeOwner = ":1.2";
    services::MediaPlayer player;
    player.owner = ":1.2";
    player.playback = services::PlaybackStatus::Playing;
    player.canControl = true;
    player.canPlay = true;
    player.canGoPrevious = true;
    media.players.push_back(player);

    theme::ThemeEngine themes;
    engine::TextShaper shaper;
    MediaWidget widget(shaper, Style(themes.active()), [](auto) {});
    const engine::Constraints bounds{{}, {400, 40}};
    CHECK_FALSE(widget.visible());
    CHECK(widget.measure(bounds).width == 0);
    widget.update(&media);
    CHECK(widget.visible());
    CHECK(widget.measure(bounds).width > 0);

    auto controls = mediaControls(&media);
    CHECK(controls.present);
    CHECK(controls.previous);
    CHECK_FALSE(controls.next);
    CHECK_FALSE(controls.playPause);
    auto rows = controlRows({.media = &media});
    CHECK_FALSE(rowFor(rows, Control::PlayPause).enabled);

    media.players[0].playback = services::PlaybackStatus::Paused;
    rows = controlRows({.media = &media});
    CHECK(rowFor(rows, Control::PlayPause).enabled);
    CHECK(rowFor(rows, Control::PlayPause).action->target == ":1.2");

    media.players[0].canControl = false;
    CHECK_FALSE(mediaControls(&media).playPause);
    media.activeOwner = ":1.3";
    CHECK_FALSE(mediaControls(&media).present);
    widget.update(&media);
    CHECK_FALSE(widget.visible());
    CHECK(widget.measure(bounds).width == 0);
}

TEST_CASE("Control Center uses the valid default sink and current power profiles", "[unit][desktop]") {
    audio::AudioState audio;
    audio.availability = Availability::Available;
    audio.defaultSink = 2;
    audio.sinks = {{1, {}, {}, audio::NodeKind::Sink, 0.3F, false, 2},
                   {2, {}, {}, audio::NodeKind::Sink, 0.75F, true, 2}};
    CHECK_FALSE(defaultSink(&audio));
    audio.stale = false;
    REQUIRE(defaultSink(&audio));
    CHECK(defaultSink(&audio)->id == 2);
    CHECK(volumeLabel(*defaultSink(&audio)) == "Muted");

    services::PowerState power;
    power.profilesAvailability = Availability::Available;
    power.profiles = {"balanced", "power-saver"};
    power.activeProfile = "balanced";
    const auto rows = controlRows({.power = &power, .audio = &audio});
    CHECK_FALSE(rowFor(rows, Control::Mute).action->enabled);
    CHECK(rowFor(rows, Control::Mute).action->sink == 2);
    CHECK(rowFor(rows, Control::Louder).action->sink == 2);
    CHECK_FALSE(rowFor(rows, Control::Profile).enabled);
    CHECK(std::ranges::any_of(rows, [](const auto& row) {
        return row.enabled && row.action == ControlAction{Control::Profile, "power-saver"};
    }));
    audio.sinks[1].volume = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(defaultSink(&audio));
}
