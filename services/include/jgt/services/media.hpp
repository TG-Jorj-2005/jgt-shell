#pragma once

#include <jgt/core/module.hpp>
#include <jgt/services/dbus.hpp>

namespace jgt::services {

enum class PlaybackStatus { Unknown, Stopped, Paused, Playing };
enum class LoopStatus { None, Track, Playlist };

struct TrackMetadata {
    std::optional<std::string> trackId;
    std::optional<std::string> title;
    std::vector<std::string> artists;
    std::optional<std::string> album;
    std::optional<std::chrono::microseconds> length;
    std::optional<std::string> artUrl;
    bool operator==(const TrackMetadata&) const = default;
};

struct MediaPosition {
    std::chrono::microseconds value{};
    core::MonoTime sampledAt{};
    bool operator==(const MediaPosition&) const = default;
};

struct MediaPlayer {
    std::string owner;
    std::optional<std::string> identity;
    std::optional<std::string> desktopEntry;
    PlaybackStatus playback = PlaybackStatus::Unknown;
    std::optional<LoopStatus> loop;
    std::optional<bool> shuffle;
    std::optional<double> volume; // Normalized to [0, 1].
    double rate = 1.0;
    bool canPlay = false;
    bool canPause = false;
    bool canGoNext = false;
    bool canGoPrevious = false;
    bool canSeek = false;
    bool canControl = false;
    std::optional<TrackMetadata> metadata;
    std::optional<MediaPosition> position;

    std::optional<std::chrono::microseconds> positionAt(core::MonoTime now) const noexcept;
    bool operator==(const MediaPlayer&) const = default;
};

struct MediaState {
    core::Availability availability = core::Availability::Unavailable;
    std::vector<MediaPlayer> players;
    std::optional<std::string> activeOwner;
    bool operator==(const MediaState&) const = default;
};

enum class MediaTransport { PlayPause, Play, Pause, Next, Previous };
struct MediaSeek { std::chrono::microseconds offset; };
struct MediaSetPosition { std::string trackId; std::chrono::microseconds position; };
struct MediaSetVolume { double volume; };
using MediaAction = std::variant<MediaTransport, MediaSeek, MediaSetPosition, MediaSetVolume>;

class MediaService final : public core::Module {
public:
    using PositionUpdate = std::optional<MediaPosition>;
    using Completion = dbus::BusConnection::Completion;

    // The host owns the loop and the started session bus. Both outlive the module.
    MediaService(core::EventLoop&, dbus::BusConnection& sessionBus);
    ~MediaService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;

    const core::Observable<MediaState>& state() const noexcept;
    // Polls this unique owner only while at least one consumer holds a subscription.
    Result<core::Subscription> subscribePosition(std::string_view owner,
        core::Observable<PositionUpdate>::Callback);
    // One in-flight action per service. Immediate errors do not call the completion.
    Result<void> dispatch(std::string_view owner, const MediaAction&, core::MonoTime deadline, Completion);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
