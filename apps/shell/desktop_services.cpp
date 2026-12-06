#include "desktop_services.hpp"

#include <algorithm>
#include <cstdlib>

#include <jgt/audio/pw_cli_backend.hpp>

namespace jgt::shell {
namespace {

using Topic = DesktopServices::Topic;
using core::Availability;
using namespace std::chrono_literals;

constexpr std::array<const char*, 5> demandKeys{
    "desktop.power-visible", "desktop.audio-visible", "desktop.network-visible",
    "desktop.bluetooth-visible", "desktop.media-visible",
};

std::size_t index(Topic topic) {
    return static_cast<std::size_t>(topic);
}

class ConsumerModule final : public core::Module {
public:
    ConsumerModule(Topic topic, std::unique_ptr<core::Module> service)
        : topic_(topic), service_(std::move(service)) {}

    core::ModuleDescriptor descriptor() const override {
        auto result = service_->descriptor();
        result.requiredCapabilities.emplace_back(demandKeys[index(topic_)]);
        result.optionalCapabilities.push_back(topic_ == Topic::Audio ? "pipewire" :
                                             topic_ == Topic::Media ? "session-bus" : "system-bus");
        return result;
    }

    Result<void> initialize() override { return service_->initialize(); }
    Result<void> activate() override { return service_->activate(); }
    void deactivate() noexcept override { service_->deactivate(); }
    void shutdown() noexcept override { service_->shutdown(); }
    const core::Observable<core::HealthReport>& health() const noexcept override { return service_->health(); }
    core::ResourceUsage resources() const noexcept override { return service_->resources(); }

private:
    Topic topic_;
    std::unique_ptr<core::Module> service_;
};

audio::PwCliOptions audioOptions() {
    audio::PwCliOptions options;
    for (const auto* key : {"XDG_RUNTIME_DIR", "PIPEWIRE_RUNTIME_DIR", "PIPEWIRE_REMOTE",
                            "XDG_CONFIG_HOME", "HOME"}) {
        if (const auto* value = std::getenv(key); value && *value) {
            options.environment.push_back(std::string(key) + "=" + value);
        }
    }
    return options;
}

} // namespace

DesktopServices::DesktopServices(core::EventLoop& loop, core::Task changed, Report report, RecoveryReport recovery)
    : loop_(loop), changed_(std::move(changed)), report_(std::move(report)),
      reportRecovery_(std::move(recovery)),
      system_(loop, {services::dbus::BusKind::System, {}}),
      session_(loop, {services::dbus::BusKind::Session, {}}),
      registry_({2, 2s, 30s}), hub_([this](Topic topic, Hub::Emit emit) { return start(topic, std::move(emit)); }) {}

template<class Module>
Result<void> DesktopServices::add(Topic topic, Module*& target, std::unique_ptr<Module> service) {
    auto* pointer = service.get();
    auto result = registry_.add(std::make_unique<ConsumerModule>(topic, std::move(service)));
    if (result) target = pointer;
    return result;
}

Result<void> DesktopServices::initialize(core::PolicySettings settings) try {
    if (auto evaluated = policy_.evaluate({}, settings); !evaluated) {
        return std::unexpected(evaluated.error());
    }
    auto options = audioOptions();
    options.recovery = reportRecovery_;
    auto backend = audio::makePwCliBackend(loop_, std::move(options));
    if (!backend) return std::unexpected(backend.error());
    auto audio = audio::AudioService::create(std::move(*backend), {}, &policy_);
    if (!audio) return std::unexpected(audio.error());

    auto added = add(Topic::Power, power_, std::make_unique<services::PowerService>(system_))
        .and_then([&] { return add(Topic::Audio, audio_, std::move(*audio)); })
        .and_then([&] { return add(Topic::Network, network_, std::make_unique<services::NetworkService>(system_)); })
        .and_then([&] { return add(Topic::Bluetooth, bluetooth_, std::make_unique<services::BluetoothService>(system_)); })
        .and_then([&] { return add(Topic::Media, media_, std::make_unique<services::MediaService>(loop_, session_)); });
    if (!added) return added;

    for (const auto* key : demandKeys) capabilities_.emplace(key, Availability::Unavailable);
    registry_.setChangeHandler([this] { changed_(); });
    auto activated = registry_.activate(capabilities_);
    running_ = activated.has_value();
    return activated;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Could not register desktop services");
}

Result<core::Subscription> DesktopServices::start(Topic topic, Hub::Emit emit) {
    auto publish = [this, emit = std::move(emit)](const auto& revision) mutable {
        complete(emit(State{revision.value}));
    };
    auto observe = [&](const auto& service) {
        auto result = service.state().subscribe(std::move(publish));
        if (result) demand_[index(topic)] = true;
        return result;
    };
    Result<core::Subscription> upstream;
    switch (topic) {
    case Topic::Power: upstream = observe(*power_); break;
    case Topic::Audio: upstream = observe(*audio_); break;
    case Topic::Network: upstream = observe(*network_); break;
    case Topic::Bluetooth: upstream = observe(*bluetooth_); break;
    case Topic::Media: upstream = observe(*media_); break;
    case Topic::Count: return fail(ErrorCode::CC_001, "Unknown desktop service");
    }
    if (!upstream) return upstream;
    return core::Subscription([this, topic, upstream = std::move(*upstream)]() mutable noexcept {
        upstream.cancel();
        demand_[index(topic)] = false;
    });
}

void DesktopServices::update(bool centerVisible, bool audioWidget, bool mediaWidget) {
    if (!running_) return;
    const std::array desired{centerVisible, centerVisible || audioWidget, centerVisible,
                             centerVisible, centerVisible || mediaWidget};
    bool changed = false;
    for (std::size_t i = 0; i < desired.size(); ++i) {
        auto& consumer = consumers_[i];
        if (desired[i] && !consumer) {
            auto result = hub_.subscribe(static_cast<Topic>(i), [this](const auto&) { changed_(); });
            if (result) {
                consumer = std::move(*result);
                changed = true;
            } else {
                report_(result.error().code);
            }
        } else if (!desired[i] && consumer) {
            consumer.cancel();
            changed = true;
        }
    }

    if (centerVisible && !systemStarted_) {
        systemStarted_ = true;
        complete(system_.start());
    }
    if (demand_[index(Topic::Media)] && !sessionStarted_) {
        sessionStarted_ = true;
        complete(session_.start());
    }
    if (changed) {
        for (std::size_t i = 0; i < demand_.size(); ++i) {
            capabilities_.at(demandKeys[i]) = demand_[i] ? Availability::Available : Availability::Unavailable;
        }
    }
    registry_.update(capabilities_);
    if (!centerVisible && std::exchange(systemStarted_, false)) system_.stop();
    if (!demand_[index(Topic::Media)] && std::exchange(sessionStarted_, false)) session_.stop();

    const auto deadline = registry_.nextDeadline();
    if (!deadline || deadline == retryDeadline_) return;
    auto timer = loop_.at(*deadline, [this] {
        retryDeadline_.reset();
        changed_();
    });
    if (timer) {
        retry_ = std::move(*timer);
        retryDeadline_ = deadline;
    } else {
        report_(timer.error().code);
    }
}

std::array<core::HealthReport, static_cast<std::size_t>(DesktopServices::Topic::Count)>
DesktopServices::health() const {
    const auto report = [](const auto* service) {
        const auto snapshot = service ? service->health().snapshot().value : nullptr;
        return snapshot ? *snapshot : core::HealthReport{.state = core::LifecycleState::Unavailable,
            .reason = {}, .cause = core::HealthCause::Dependency};
    };
    return {report(power_), report(audio_), report(network_), report(bluetooth_), report(media_)};
}

desktop::ControlSnapshots DesktopServices::snapshots() const {
    if (!running_) return {};
    return {power_->state().snapshot().value.get(), audio_->state().snapshot().value.get(),
            network_->state().snapshot().value.get(), bluetooth_->state().snapshot().value.get(),
            media_->state().snapshot().value.get()};
}

std::size_t DesktopServices::activeConsumers() const noexcept {
    return static_cast<std::size_t>(std::ranges::count(demand_, true));
}

std::size_t DesktopServices::subscriptionCount() const noexcept {
    return static_cast<std::size_t>(std::ranges::count_if(consumers_, [](const auto& consumer) {
        return static_cast<bool>(consumer);
    }));
}

void DesktopServices::complete(Result<void> result) {
    if (!result) report_(result.error().code);
}

void DesktopServices::dispatch(const desktop::ControlAction& action) {
    if (!running_) return;
    using enum desktop::Control;
    using services::MediaTransport;
    const auto deadline = core::deadlineAfter(2s);
    const auto done = [this](Result<void> result) { complete(std::move(result)); };
    const auto state = snapshots();
    switch (action.kind) {
    case Wifi: return complete(network_->setWirelessEnabled(action.enabled, deadline, done));
    case WifiConnect:
        if (state.network && state.network->wifiProfileActivityKnown && state.network->wirelessDevice &&
            std::ranges::any_of(state.network->wifiProfiles, [&](const auto& profile) {
                return profile.path == action.target && !profile.activePath;
            })) {
            return complete(network_->activateConnection(action.target, *state.network->wirelessDevice, deadline, done));
        }
        break;
    case WifiDisconnect:
        if (state.network && state.network->wifiProfileActivityKnown &&
            std::ranges::any_of(state.network->wifiProfiles, [&](const auto& profile) {
                return profile.activePath == action.target;
            })) {
            return complete(network_->deactivateConnection(action.target, deadline, done));
        }
        break;
    case Bluetooth: return complete(bluetooth_->setPowered(action.target, action.enabled, deadline, done));
    case BluetoothConnect: return complete(bluetooth_->connect(action.target, deadline, done));
    case BluetoothDisconnect: return complete(bluetooth_->disconnect(action.target, deadline, done));
    case Profile: return complete(power_->setProfile(action.target, done));
    case Quieter:
    case Louder:
    case Mute:
        if (const auto sink = desktop::defaultSink(state.audio); sink && action.sink == sink->id) {
            if (action.kind == Mute) return complete(audio_->setMute(sink->id, action.enabled, done));
            const float step = action.kind == Louder ? 0.05F : -0.05F;
            return complete(audio_->setVolume(sink->id, std::clamp(sink->volume + step, 0.0F, 1.5F), done));
        }
        break;
    case Previous:
    case PlayPause:
    case Next: {
        const auto* player = desktop::activePlayer(state.media);
        if (!player || player->owner != action.target) break;
        const auto transport = action.kind == Previous ? MediaTransport::Previous :
            action.kind == Next ? MediaTransport::Next : MediaTransport::PlayPause;
        return complete(media_->dispatch(action.target, transport, deadline, done));
    }
    case DoNotDisturb: break; // Notification host wiring is owned by the adjacent package.
    }
    report_(ErrorCode::CC_001);
}

void DesktopServices::shutdown() noexcept {
    running_ = false;
    retry_.cancel();
    for (auto& consumer : consumers_) consumer.cancel();
    registry_.setChangeHandler({});
    registry_.shutdown();
    session_.stop();
    system_.stop();
}

} // namespace jgt::shell
