#pragma once

#include <array>

#include <jgt/audio/service.hpp>
#include <jgt/core/subscription_hub.hpp>
#include <jgt/desktop/control_center.hpp>

namespace jgt::shell {

class DesktopServices {
public:
    using Report = std::function<void(ErrorCode)>;
    enum class Topic { Power, Audio, Network, Bluetooth, Media, Count };

    using RecoveryReport = std::function<void(ErrorCode, unsigned, core::RecoveryOutcome)>;
    DesktopServices(core::EventLoop&, core::Task changed, Report, RecoveryReport);
    void retryAudio() noexcept { if (audio_) audio_->retryConnection(); }
    Result<void> initialize(core::PolicySettings);
    void update(bool centerVisible, bool audioWidget, bool mediaWidget);
    void dispatch(const desktop::ControlAction&);
    desktop::ControlSnapshots snapshots() const;
    std::array<core::HealthReport, static_cast<std::size_t>(Topic::Count)> health() const;
    void shutdown() noexcept;
    std::size_t activeConsumers() const noexcept;
    std::size_t subscriptionCount() const noexcept;
    std::size_t systemMatches() const noexcept { return system_.matchCount(); }
    std::size_t sessionMatches() const noexcept { return session_.matchCount(); }

private:
    using State = std::variant<std::shared_ptr<const services::PowerState>,
        std::shared_ptr<const audio::AudioState>, std::shared_ptr<const services::NetworkState>,
        std::shared_ptr<const services::BluetoothState>, std::shared_ptr<const services::MediaState>>;
    using Hub = core::SubscriptionHub<Topic, State>;
    static constexpr auto topicCount = static_cast<std::size_t>(Topic::Count);

    template<class Module>
    Result<void> add(Topic, Module*&, std::unique_ptr<Module>);
    Result<core::Subscription> start(Topic, Hub::Emit);
    void complete(Result<void>);

    core::EventLoop& loop_;
    core::Task changed_;
    Report report_;
    RecoveryReport reportRecovery_;
    core::ResourcePolicy policy_;
    services::dbus::BusConnection system_;
    services::dbus::BusConnection session_;
    core::ModuleRegistry registry_;
    services::PowerService* power_ = nullptr;
    audio::AudioService* audio_ = nullptr;
    services::NetworkService* network_ = nullptr;
    services::BluetoothService* bluetooth_ = nullptr;
    services::MediaService* media_ = nullptr;
    Hub hub_;
    std::array<core::Subscription, topicCount> consumers_;
    std::array<bool, topicCount> demand_{};
    core::CapabilitySet capabilities_;
    core::TimerHandle retry_;
    std::optional<core::MonoTime> retryDeadline_;
    bool running_ = false;
    bool systemStarted_ = false;
    bool sessionStarted_ = false;
};

} // namespace jgt::shell
