#pragma once

#include <jgt/audio/backend.hpp>
#include <jgt/engine/widgets.hpp>
#include <jgt/services/bluetooth.hpp>
#include <jgt/services/media.hpp>
#include <jgt/services/network.hpp>
#include <jgt/services/power.hpp>

namespace jgt::desktop {

class Style;

struct SinkLevel {
    audio::NodeId id;
    float volume;
    bool muted;
    bool operator==(const SinkLevel&) const = default;
};

std::optional<SinkLevel> defaultSink(const audio::AudioState*);
std::string volumeLabel(const SinkLevel&);

struct MediaControls {
    bool present = false;
    bool previous = false;
    bool playPause = false;
    bool next = false;
    services::PlaybackStatus playback = services::PlaybackStatus::Unknown;
    bool operator==(const MediaControls&) const = default;
};

const services::MediaPlayer* activePlayer(const services::MediaState*);
MediaControls mediaControls(const services::MediaState*);
std::string_view playbackLabel(services::PlaybackStatus);

enum class Control {
    Wifi, WifiConnect, WifiDisconnect, Bluetooth, BluetoothConnect, BluetoothDisconnect,
    Profile, Quieter, Louder, Mute, Previous, PlayPause, Next, DoNotDisturb,
};

struct ControlAction {
    Control kind;
    std::string target{};
    bool enabled = false; // Desired state for toggles.
    std::optional<audio::NodeId> sink{};
    bool operator==(const ControlAction&) const = default;
};

using ControlSink = std::function<void(ControlAction)>;

struct ControlRow {
    std::string text;
    std::optional<ControlAction> action{};
    bool enabled = true;
    bool operator==(const ControlRow&) const = default;
};

struct ControlSnapshots {
    const services::PowerState* power = nullptr;
    const audio::AudioState* audio = nullptr;
    const services::NetworkState* network = nullptr;
    const services::BluetoothState* bluetooth = nullptr;
    const services::MediaState* media = nullptr;
};

std::vector<ControlRow> controlRows(const ControlSnapshots&);

class ControlCenter final : public engine::Container {
public:
    ControlCenter(const engine::TextShaper&, const Style&, ControlSink);
    void update(std::vector<ControlRow>);
    void revealFocus(engine::NodeId);
    void scroll(float delta);

private:
    void updateRow(engine::Node&, std::size_t index);

    const engine::TextShaper& shaper_;
    engine::LabelStyle labelStyle_;
    engine::ButtonStyle buttonStyle_;
    ControlSink emit_;
    engine::ScrollView* scroll_;
    engine::Box* content_;
    std::vector<ControlRow> rows_;
};

} // namespace jgt::desktop
