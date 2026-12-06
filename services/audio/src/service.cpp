#include <jgt/audio/service.hpp>

#include <jgt/core/subscription_hub.hpp>

namespace jgt::audio {
namespace {

enum class Topic { Visualizer };
using Hub = core::SubscriptionHub<Topic, VisualizerFrame>;
constexpr CaptureFormat captureFormat{};

} // namespace

struct AudioService::State {
    struct Stream {
        Hub::Emit emit;
        AudioBackend::CaptureHandle capture;
        std::optional<NodeId> target;
        std::string name;
        bool visible = true;
        bool hasSamples = false;
    };

    State(std::unique_ptr<AudioBackend> audioBackend, Visualizer dsp, const core::ResourcePolicy* limits)
        : backend(std::move(audioBackend)), visualizer(std::move(dsp)), policy(limits),
          hub([this](const Topic&, Hub::Emit emit) { return startStream(std::move(emit)); }) {}

    std::unique_ptr<AudioBackend> backend;
    Visualizer visualizer;
    const core::ResourcePolicy* policy;
    core::Subscription policyObserver;
    core::Publisher<AudioState> audio;
    core::Publisher<core::HealthReport> health;
    std::weak_ptr<Stream> stream;
    std::shared_ptr<unsigned> subscribers = std::make_shared<unsigned>();
    bool active = false;
    unsigned recoveryAttempt = 0;
    Hub hub;

    Result<core::Subscription> startStream(Hub::Emit emit) {
        auto current = std::make_shared<Stream>();
        current->emit = std::move(emit);
        core::Subscription handle([current]() noexcept {
            current->visible = false;
            current->capture.cancel();
        });
        visualizer.reset();
        stream = current;
        reconcile();
        return handle;
    }

    void clear(Stream& current) noexcept {
        visualizer.reset();
        if (std::exchange(current.hasSamples, false)) {
            (void)current.emit({});
        }
    }

    void reconcile() noexcept {
        auto current = stream.lock();
        if (!current || !current->visible) {
            return;
        }

        const auto snapshot = audio.observable().snapshot();
        const AudioNode* sink = nullptr;
        if (active && snapshot.value && !snapshot.value->stale && snapshot.value->defaultSink) {
            for (const auto& node : snapshot.value->sinks) {
                if (node.id == *snapshot.value->defaultSink) {
                    sink = &node;
                    break;
                }
            }
        }
        if (sink ? current->target == sink->id && current->name == sink->name : !current->target) {
            return;
        }

        current->capture.cancel();
        current->target.reset();
        current->name.clear();
        try {
            if (sink) {
                current->name = sink->name;
                current->target = sink->id;
            }
            clear(*current);
            if (!sink || !active || !current->visible || current->target != sink->id ||
                current->name != sink->name || current->capture) {
                return;
            }

            const auto weak = std::weak_ptr(current);
            auto started = backend->startCapture(sink->id, captureFormat,
                [this, weak](std::span<const float> samples) {
                    if (auto owner = weak.lock(); owner && owner->visible && active) {
                        if (auto frame = visualizer.push(samples, core::monoNow())) {
                            owner->hasSamples = true;
                            (void)owner->emit(*frame);
                        }
                    }
                },
                [this, weak] {
                    if (auto owner = weak.lock(); owner && owner->visible) {
                        owner->capture.cancel();
                        clear(*owner);
                    }
                });
            if (started && active && current->visible && current->target == sink->id &&
                current->name == sink->name) {
                current->capture = std::move(*started);
            } else if (!started && active && current->visible) {
                fault(ErrorCode::AUDIO_002, 0);
            }
        } catch (const std::bad_alloc&) {
            clear(*current);
            fault(ErrorCode::AUDIO_002, 0);
        }
    }

    void update(AudioState next) {
        const bool available = next.availability == core::Availability::Available && !next.stale;
        if (available) {
            const auto previous = audio.observable().snapshot();
            if (previous.availability != core::Availability::Available) {
                (void)health.publish({core::LifecycleState::Ready, {}, core::LifecycleOperation::Run,
                    recoveryAttempt, recoveryAttempt ? core::RecoveryOutcome::Succeeded
                                                     : core::RecoveryOutcome::NotAttempted});
                recoveryAttempt = 0;
            }
            (void)audio.publish(std::move(next));
        } else {
            (void)audio.publish(nullptr, core::Availability::Unavailable);
        }
        reconcile();
    }

    void fault(ErrorCode code, unsigned attempt) noexcept {
        if (code == ErrorCode::AUDIO_001 || code == ErrorCode::AUDIO_004) {
            const bool stopped = code == ErrorCode::AUDIO_004;
            recoveryAttempt = stopped ? attempt : attempt + 1;
            (void)health.publish({stopped ? core::LifecycleState::Degraded : core::LifecycleState::Unavailable,
                code, core::LifecycleOperation::Run, attempt,
                stopped ? core::RecoveryOutcome::Failed : core::RecoveryOutcome::Deferred,
                core::HealthCause::Dependency});
        } else if (audio.observable().snapshot().availability == core::Availability::Available) {
            (void)health.publish({core::LifecycleState::Degraded, code, core::LifecycleOperation::Run});
        }
    }

    Result<void> activate() {
        if (active) {
            return {};
        }
        if (policy) {
            visualizer.setFpsCap(policy->effective().limits.maxVisualizerFps);
            auto observer = policy->current().subscribe([this](const auto& revision) {
                if (revision.value) {
                    visualizer.setFpsCap(revision.value->limits.maxVisualizerFps);
                }
            });
            if (!observer) {
                return std::unexpected(observer.error());
            }
            policyObserver = std::move(*observer);
        }
        active = true;
        (void)health.publish({core::LifecycleState::Starting, {}, core::LifecycleOperation::Activate});
        try {
            auto result = backend->start(
                [this](AudioState value) { if (active) { update(std::move(value)); } },
                [this](ErrorCode code, unsigned attempt) { if (active) { fault(code, attempt); } });
            if (result) {
                return {};
            }
            deactivate();
            return std::unexpected(result.error());
        } catch (const std::bad_alloc&) {
            deactivate();
            return fail(ErrorCode::AUDIO_001, "Could not activate audio service");
        }
    }

    void deactivate() noexcept {
        if (std::exchange(active, false)) {
            backend->stop();
            policyObserver.cancel();
            recoveryAttempt = 0;
            update({});
            (void)health.publish({core::LifecycleState::Disabled, {}, core::LifecycleOperation::Deactivate});
        }
    }
};

AudioService::AudioService(std::unique_ptr<State> state) : state_(std::move(state)) {}
AudioService::~AudioService() { shutdown(); }

Result<std::unique_ptr<AudioService>> AudioService::create(std::unique_ptr<AudioBackend> backend,
    VisualizerConfig config, const core::ResourcePolicy* policy) {
    if (!backend) {
        return fail(ErrorCode::CORE_003, "Missing audio backend");
    }
    auto visualizer = Visualizer::create(config, captureFormat);
    if (!visualizer) {
        return std::unexpected(visualizer.error());
    }
    try {
        return std::unique_ptr<AudioService>(
            new AudioService(std::make_unique<State>(std::move(backend), std::move(*visualizer), policy)));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate audio service");
    }
}

core::ModuleDescriptor AudioService::descriptor() const {
    return {.id = "audio", .version = "1", .configSchemaId = {},
        .requiredDependencies = {}, .optionalDependencies = {}, .requiredCapabilities = {},
        .optionalCapabilities = {}, .ownedResourceClasses = {"pipewire-processes", "visualizer-subscriptions"}};
}

Result<void> AudioService::initialize() {
    return state_->audio.publish(nullptr, core::Availability::Unavailable);
}
Result<void> AudioService::activate() { return state_->activate(); }
void AudioService::deactivate() noexcept { state_->deactivate(); }
void AudioService::shutdown() noexcept { deactivate(); }
const core::Observable<core::HealthReport>& AudioService::health() const noexcept {
    return state_->health.observable();
}
const core::Observable<AudioState>& AudioService::state() const noexcept {
    return state_->audio.observable();
}
void AudioService::retryConnection() noexcept { state_->backend->retryConnection(); }
core::ResourceUsage AudioService::resources() const noexcept {
    auto usage = state_->backend->resources();
    usage.subscriptions += *state_->subscribers + static_cast<unsigned>(bool(state_->policyObserver));
    return usage;
}

Result<core::Subscription> AudioService::subscribeVisualizer(core::Observable<VisualizerFrame>::Callback observer) {
    auto handle = state_->hub.subscribe(Topic::Visualizer, std::move(observer));
    if (!handle) {
        return std::unexpected(handle.error());
    }
    try {
        core::Subscription counted([subscription = std::move(*handle), count = state_->subscribers]() mutable noexcept {
            --*count;
            subscription.cancel();
        });
        ++*state_->subscribers;
        return counted;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not retain visualizer subscription");
    }
}

core::Revision<VisualizerFrame> AudioService::visualizerSnapshot() const {
    return state_->hub.snapshot(Topic::Visualizer);
}

Result<void> AudioService::setVolume(NodeId id, float value, AudioBackend::Completion done) {
    return state_->backend->setVolume(id, value, std::move(done));
}
Result<void> AudioService::setMute(NodeId id, bool mute, AudioBackend::Completion done) {
    return state_->backend->setMute(id, mute, std::move(done));
}
Result<void> AudioService::setDefault(NodeId id, AudioBackend::Completion done) {
    return state_->backend->setDefault(id, std::move(done));
}

} // namespace jgt::audio
