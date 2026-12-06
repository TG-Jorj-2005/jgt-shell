#pragma once

#include <jgt/audio/visualizer.hpp>
#include <jgt/core/resource_policy.hpp>

namespace jgt::audio {

class AudioService final : public core::Module {
public:
    // The optional policy must outlive the service. All operations run on the owning loop.
    static Result<std::unique_ptr<AudioService>> create(std::unique_ptr<AudioBackend> backend,
        VisualizerConfig visualizer = {}, const core::ResourcePolicy* policy = nullptr);
    ~AudioService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;

    const core::Observable<AudioState>& state() const noexcept;
    void retryConnection() noexcept;
    // Keep a subscription while visible. Zero bands clears the previously published samples.
    Result<core::Subscription> subscribeVisualizer(core::Observable<VisualizerFrame>::Callback observer);
    core::Revision<VisualizerFrame> visualizerSnapshot() const;

    Result<void> setVolume(NodeId id, float value, AudioBackend::Completion done);
    Result<void> setMute(NodeId id, bool mute, AudioBackend::Completion done);
    Result<void> setDefault(NodeId id, AudioBackend::Completion done);

private:
    struct State;
    explicit AudioService(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace jgt::audio
