#pragma once

#include <memory>
#include <span>
#include <string>
#include <vector>

#include <jgt/core/module.hpp>

namespace jgt::audio {

using NodeId = std::uint32_t;
enum class NodeKind { Sink, Source };

struct AudioNode {
    NodeId id = 0;
    std::string name;
    std::string description;
    NodeKind kind = NodeKind::Sink;
    // Perceptual (cubic) scale, 0..1.5: the cube root of PipeWire's linear channel gain, as wpctl
    // reports and accepts it. setVolume() takes the same scale.
    float volume = 1.0F;
    bool muted = false;
    unsigned channels = 0;
    bool operator==(const AudioNode&) const = default;
};

struct AudioState {
    core::Availability availability = core::Availability::Unavailable;
    // Unavailable snapshots invalidate identifiers and carry no devices or defaults.
    bool stale = true;
    std::vector<AudioNode> sinks;
    std::vector<AudioNode> sources;
    std::optional<NodeId> defaultSink;
    std::optional<NodeId> defaultSource;
    bool operator==(const AudioState&) const = default;
};

struct CaptureFormat {
    unsigned rate = 48000;
    unsigned channels = 2;
};

// All methods, callbacks and handle cancellation belong to the owning loop.
// Callback invocations must be serialized. Stop cancels outstanding operations.
class AudioBackend {
public:
    using StateUpdate = std::move_only_function<void(AudioState)>;
    using Fault = std::move_only_function<void(ErrorCode, unsigned recoveryAttempt)>;
    using Completion = std::move_only_function<void(Result<void>)>;
    // Each callback receives whole interleaved frames. The span expires on return.
    using Frames = std::move_only_function<void(std::span<const float>)>;
    using CaptureHandle = core::Subscription;

    virtual ~AudioBackend() = default;
    virtual Result<void> start(StateUpdate update, Fault fault) = 0;
    virtual void stop() noexcept = 0;
    virtual void retryConnection() noexcept {}
    // The returned result is admission. Accepted actions complete once unless stopped.
    virtual Result<void> setVolume(NodeId id, float volume, Completion done) = 0;
    virtual Result<void> setMute(NodeId id, bool mute, Completion done) = 0;
    virtual Result<void> setDefault(NodeId id, Completion done) = 0;
    // Admit only an unambiguous sink. Release the handle to stop capture.
    // Runtime failure or loss of the target identity stops capture and invokes failed.
    virtual Result<CaptureHandle> startCapture(NodeId sink, CaptureFormat format, Frames frames,
                                                core::Task failed) = 0;
    virtual core::ResourceUsage resources() const noexcept = 0;
};

} // namespace jgt::audio
