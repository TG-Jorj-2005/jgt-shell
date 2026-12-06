#include <jgt/desktop/control_center.hpp>
#include <jgt/desktop/views.hpp>

#include <algorithm>
#include <cmath>

namespace jgt::desktop {
namespace {

using core::Availability;
using services::PlaybackStatus;

void mediaRows(std::vector<ControlRow>& rows, const services::MediaState* state) {
    const auto* player = activePlayer(state);
    if (!player) {
        rows.push_back({state && state->availability == Availability::Available
                        ? "Media · No player" : "Media · Unavailable"});
        return;
    }
    const auto controls = mediaControls(state);
    rows.push_back({std::string("Media · ") + std::string(playbackLabel(controls.playback))});
    if (player->metadata) {
        if (player->metadata->title && !player->metadata->title->empty()) {
            rows.push_back({*player->metadata->title});
        }
        if (!player->metadata->artists.empty()) {
            rows.push_back({player->metadata->artists.front()});
        }
    }
    rows.push_back({"Previous track", ControlAction{Control::Previous, player->owner}, controls.previous});
    rows.push_back({controls.playback == PlaybackStatus::Playing ? "Pause" : "Play",
                    ControlAction{Control::PlayPause, player->owner}, controls.playPause});
    rows.push_back({"Next track", ControlAction{Control::Next, player->owner}, controls.next});
}

} // namespace

std::optional<SinkLevel> defaultSink(const audio::AudioState* state) {
    if (!state || state->stale || state->availability != Availability::Available || !state->defaultSink) {
        return {};
    }
    const auto sink = std::ranges::find(state->sinks, *state->defaultSink, &audio::AudioNode::id);
    if (sink == state->sinks.end() || !std::isfinite(sink->volume) || sink->volume < 0 ||
        sink->volume > 1.5F) {
        return {};
    }
    return SinkLevel{sink->id, sink->volume, sink->muted};
}

std::string volumeLabel(const SinkLevel& sink) {
    return sink.muted ? "Muted" : std::to_string(std::lround(sink.volume * 100)) + "%";
}

const services::MediaPlayer* activePlayer(const services::MediaState* state) {
    if (!state || state->availability != Availability::Available || !state->activeOwner) {
        return nullptr;
    }
    const auto player = std::ranges::find(state->players, *state->activeOwner, &services::MediaPlayer::owner);
    return player == state->players.end() ? nullptr : &*player;
}

MediaControls mediaControls(const services::MediaState* state) {
    const auto* player = activePlayer(state);
    if (!player) {
        return {};
    }
    const bool playPause = player->playback == PlaybackStatus::Playing ? player->canPause :
        player->playback != PlaybackStatus::Unknown && player->canPlay;
    return {true, player->canControl && player->canGoPrevious, player->canControl && playPause,
            player->canControl && player->canGoNext, player->playback};
}

std::string_view playbackLabel(PlaybackStatus state) {
    switch (state) {
    case PlaybackStatus::Playing: return "Playing";
    case PlaybackStatus::Paused: return "Paused";
    case PlaybackStatus::Stopped: return "Stopped";
    case PlaybackStatus::Unknown: return "Playback unknown";
    }
    return "Playback unknown";
}

std::vector<ControlRow> controlRows(const ControlSnapshots& snapshots) {
    std::vector<ControlRow> rows;
    const auto* net = snapshots.network;
    const auto* bt = snapshots.bluetooth;
    const bool wifi = net && net->availability == Availability::Available && net->manager;
    const bool bluetooth = bt && bt->availability == Availability::Available && !bt->adapters.empty();
    if (wifi) {
        const auto& manager = *net->manager;
        const bool available = manager.networkingEnabled && manager.wirelessHardwareEnabled;
        rows.push_back({available ? (manager.wirelessEnabled ? "Wi-Fi · On" : "Wi-Fi · Off") :
                        "Wi-Fi · Unavailable", ControlAction{Control::Wifi, {}, !manager.wirelessEnabled}, available});
    } else {
        rows.push_back({"Wi-Fi · Unavailable"});
    }
    if (bluetooth) {
        for (const auto& adapter : bt->adapters) {
            rows.push_back({std::string(adapter.powered ? "Bluetooth · On" : "Bluetooth · Off") +
                            (bt->adapters.size() > 1 ? " · " + adapter.alias : ""),
                            ControlAction{Control::Bluetooth, adapter.path, !adapter.powered}});
        }
    } else {
        rows.push_back({"Bluetooth · Unavailable"});
    }

    if (const auto sink = defaultSink(snapshots.audio)) {
        rows.push_back({"Volume · " + volumeLabel(*sink)});
        rows.push_back({"Decrease volume", ControlAction{.kind = Control::Quieter, .sink = sink->id}, sink->volume > 0});
        rows.push_back({"Increase volume", ControlAction{.kind = Control::Louder, .sink = sink->id}, sink->volume < 1.5F});
        rows.push_back({sink->muted ? "Unmute" : "Mute",
                        ControlAction{.kind = Control::Mute, .enabled = !sink->muted, .sink = sink->id}});
    } else {
        rows.push_back({"Volume · Unavailable"});
    }
    mediaRows(rows, snapshots.media);

    const auto* power = snapshots.power;
    if (power && power->upowerAvailability == Availability::Available && power->battery &&
        std::isfinite(power->battery->percentage)) {
        const auto battery = std::lround(std::clamp(power->battery->percentage, 0.0, 100.0));
        auto text = "Battery · " + std::to_string(battery) + "%";
        if (power->battery->state == services::ChargeState::Charging) text += " · Charging";
        if (power->battery->state == services::ChargeState::Discharging) text += " · Discharging";
        rows.push_back({std::move(text)});
    } else {
        rows.push_back({"Battery · Unavailable"});
    }
    if (power && power->profilesAvailability == Availability::Available && !power->profiles.empty()) {
        for (const auto& profile : power->profiles) {
            const bool active = power->activeProfile == profile;
            rows.push_back({"Power profile · " + profile + (active ? " · Active" : ""),
                            ControlAction{Control::Profile, profile}, !active});
        }
    } else {
        rows.push_back({"Power profiles · Unavailable"});
    }
    rows.push_back({"Do not disturb · Unavailable", ControlAction{Control::DoNotDisturb}, false});

    if (wifi) {
        const auto& manager = *net->manager;
        const bool wifiActions = net->wifiProfileActivityKnown && manager.networkingEnabled &&
            manager.wirelessHardwareEnabled && manager.wirelessEnabled;
        for (const auto& profile : net->wifiProfiles) {
            rows.push_back({profile.name + (profile.activePath ? " · Disconnect" : " · Connect"),
                            profile.activePath ? ControlAction{Control::WifiDisconnect, *profile.activePath} :
                            ControlAction{Control::WifiConnect, profile.path},
                            wifiActions && (profile.activePath.has_value() || net->wirelessDevice.has_value())});
        }
        for (const auto& point : net->accessPoints) {
            rows.push_back({point.displaySsid + " · " + std::to_string(point.strength) + "%"});
        }
    }
    if (bluetooth) {
        for (const auto& device : bt->devices) {
            const auto adapter = std::ranges::find(bt->adapters, device.adapter, &services::BluetoothAdapter::path);
            if (!device.paired) {
                rows.push_back({device.alias + " · Unpaired"});
            } else {
                rows.push_back({device.alias + (device.connected ? " · Disconnect" : " · Connect"),
                                ControlAction{device.connected ? Control::BluetoothDisconnect :
                                              Control::BluetoothConnect, device.path},
                                adapter != bt->adapters.end() && adapter->powered});
            }
        }
    }
    return rows;
}

ControlCenter::ControlCenter(const engine::TextShaper& shaper, const Style& style, ControlSink emit)
    : shaper_(shaper), labelStyle_(style.label("body")), buttonStyle_(style.button()), emit_(std::move(emit)) {
    setStyle(style.panel());
    const auto gap = style.metric("spacing", "sm");
    setPadding({gap, gap, gap, gap});
    auto column = std::make_unique<engine::Box>(engine::Direction::Column);
    auto heading = style.label("title");
    column->append(std::make_unique<engine::Label>(shaper_, "Control Center", heading));
    auto scroll = std::make_unique<engine::ScrollView>();
    scroll_ = scroll.get();
    scroll_->setFlexGrow(1);
    auto content = std::make_unique<engine::Box>(engine::Direction::Column);
    content_ = content.get();
    content_->setSpacing(2);
    scroll_->append(std::move(content));
    column->setSpacing(gap);
    column->append(std::move(scroll));
    append(std::move(column));
    labelStyle_.ellipsize = true;
}

void ControlCenter::update(std::vector<ControlRow> rows) {
    if (rows == rows_) {
        return;
    }
    // Keep focus on the same target across value changes. A different target
    // gets a fresh node so it cannot inherit a pending click or keyboard focus.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& action = rows[i].action;
        if (i < content_->children().size()) {
            const auto& previous = rows_[i].action;
            if ((!action && !previous) || (action && previous && action->kind == previous->kind &&
                                           action->target == previous->target && action->sink == previous->sink)) {
                continue;
            }
            content_->detach(*content_->children()[i]);
        }
        std::unique_ptr<engine::Node> node;
        if (action) {
            node = std::make_unique<engine::Button>([this, i] { emit_(*rows_[i].action); });
        } else {
            node = std::make_unique<engine::Label>(shaper_, "", labelStyle_);
        }
        content_->insert(i, std::move(node));
    }
    while (content_->children().size() > rows.size()) {
        content_->detach(*content_->children().back());
    }
    rows_ = std::move(rows);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        updateRow(*content_->children()[i], i);
    }
}

void ControlCenter::updateRow(engine::Node& node, std::size_t index) {
    const auto& row = rows_[index];
    if (!row.action) {
        static_cast<engine::Label&>(node).setText(row.text);
        return;
    }
    auto& button = static_cast<engine::Button&>(node);
    if (button.children().empty()) {
        button.setStyle(buttonStyle_);
        button.setPadding({8, 3, 8, 3});
        button.setFocusable(true);
        button.append(std::make_unique<engine::Label>(shaper_, "", labelStyle_));
    }
    button.setEnabled(row.enabled);
    static_cast<engine::Label&>(*button.children().front()).setText(row.text);
}

void ControlCenter::revealFocus(engine::NodeId focused) {
    const auto node = std::ranges::find_if(content_->children(), [focused](const auto& child) {
        return child->id() == focused;
    });
    if (node == content_->children().end()) return;
    const auto bounds = (*node)->bounds();
    auto offset = scroll_->scrollOffset();
    const auto height = scroll_->bounds().height;
    if (bounds.y < offset.y) offset.y = bounds.y;
    if (bounds.y + bounds.height > offset.y + height) offset.y = bounds.y + bounds.height - height;
    scroll_->scrollTo(offset);
}

void ControlCenter::scroll(float delta) {
    scroll_->scrollTo({0, scroll_->scrollOffset().y + delta});
}

} // namespace jgt::desktop
