#pragma once

#include <array>
#include <cstdint>

#include <jgt/core/observable.hpp>
#include <jgt/core/time.hpp>

namespace jgt::core {

enum class GraphicsProfile { Lite, Balanced, Ultra, Auto };
enum class EnergyMode { Eco, Balanced, Performance };
enum class MemoryPressure { Normal, Reduce };
enum class ShedStage { OptionalEffects, Transitions, Thumbnails, TextureCache, AtlasTrim };
enum class ShadowStyle { Simple, SignedDistanceField };

struct PolicyFacts {
    std::optional<std::uint64_t> totalRamBytes;
    std::optional<bool> softwareRenderer;
    std::optional<std::uint32_t> maxTextureSize;
    std::optional<bool> onAcPower;
};

struct PolicySettings {
    GraphicsProfile graphics = GraphicsProfile::Auto;
    std::optional<EnergyMode> energy;
};

struct ResourceLimits {
    std::uint64_t textureBytes;
    std::uint64_t glyphR8Bytes;
    std::uint64_t glyphRgbaBytes;
    std::uint64_t decodeBytes;
    unsigned workers;
    ShadowStyle shadows;
    bool compositorBlur;
    bool wallpaperTransitions;
    bool dynamicPalettes;
    std::optional<std::chrono::milliseconds> maxAnimation;
    std::optional<unsigned> maxVisualizerFps;
};

struct EffectivePolicy {
    GraphicsProfile graphics;
    EnergyMode energy;
    MemoryPressure pressure;
    ResourceLimits limits;
    std::optional<ErrorCode> pressureReason;
    bool memoryWarning = false;
};

// All updates and consumers run on one thread. Consumers must not reenter updates.
class ResourcePolicy {
public:
    using Consumer = std::move_only_function<void(MemoryPressure)>;

    ResourcePolicy();
    Result<EffectivePolicy> evaluate(const PolicyFacts& facts, const PolicySettings& settings);
    const Observable<EffectivePolicy>& current() const noexcept { return current_.observable(); }
    const EffectivePolicy& effective() const noexcept { return effective_; }
    Result<Subscription> subscribe(ShedStage stage, Consumer consumer);

    Result<void> psiTriggered();
    Result<void> samplePsi(double avg10, MonoTime now);
    Result<void> sampleMemAvailable(std::uint64_t available, std::uint64_t total);
    // A missing/unusable sample breaks the continuous PSI recovery interval.
    void resetPsiRecovery() noexcept { belowSince_.reset(); }

private:
    Result<void> setPressure(MemoryPressure pressure);
    EffectivePolicy effective_;
    std::optional<MonoTime> belowSince_;
    Publisher<EffectivePolicy> current_;
    std::array<Publisher<MemoryPressure>, 5> consumers_;
};

} // namespace jgt::core
