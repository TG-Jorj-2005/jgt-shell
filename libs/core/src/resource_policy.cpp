#include <jgt/core/resource_policy.hpp>

#include <cmath>

namespace jgt::core {
namespace {

using namespace std::chrono_literals;
constexpr std::uint64_t mib = 1024 * 1024;

GraphicsProfile selectProfile(const PolicyFacts& facts, GraphicsProfile requested) noexcept {
    if (requested != GraphicsProfile::Auto) {
        return requested;
    }
    const bool lowMemory = facts.totalRamBytes && *facts.totalRamBytes < 6 * 1024 * mib;
    const bool smallTextures = facts.maxTextureSize && *facts.maxTextureSize < 4096;
    if (lowMemory || smallTextures || facts.softwareRenderer.value_or(false)) {
        return GraphicsProfile::Lite;
    }
    return GraphicsProfile::Balanced;
}

ResourceLimits limitsFor(GraphicsProfile profile, MemoryPressure pressure) noexcept {
    ResourceLimits limits{32 * mib, 2 * mib, 4 * mib, 48 * mib, 3,
                          ShadowStyle::SignedDistanceField, true, true, false, {}, {}};
    if (profile == GraphicsProfile::Lite) {
        limits = {16 * mib, mib, 2 * mib, 24 * mib, 2,
                  ShadowStyle::Simple, false, false, false, 150ms, 30};
    } else if (profile == GraphicsProfile::Ultra) {
        limits = {64 * mib, 4 * mib, 8 * mib, 96 * mib, 4,
                  ShadowStyle::SignedDistanceField, true, true, true, {}, {}};
    }
    if (pressure == MemoryPressure::Reduce) {
        limits.textureBytes /= 2;
        limits.glyphR8Bytes /= 2;
        limits.glyphRgbaBytes /= 2;
        limits.compositorBlur = false;
        limits.wallpaperTransitions = false;
        limits.dynamicPalettes = false;
    }
    return limits;
}

} // namespace

ResourcePolicy::ResourcePolicy()
    : effective_{GraphicsProfile::Balanced, EnergyMode::Balanced, MemoryPressure::Normal,
                 limitsFor(GraphicsProfile::Balanced, MemoryPressure::Normal), {}} {
    (void)current_.publish(effective_);
}

Result<EffectivePolicy> ResourcePolicy::evaluate(const PolicyFacts& facts, const PolicySettings& settings) {
    const auto graphics = selectProfile(facts, settings.graphics);
    const auto energy = settings.energy.value_or(facts.onAcPower.value_or(true)
        ? EnergyMode::Balanced : EnergyMode::Eco);
    if (graphics != effective_.graphics || energy != effective_.energy) {
        effective_.graphics = graphics;
        effective_.energy = energy;
        effective_.limits = limitsFor(graphics, effective_.pressure);
        if (auto published = current_.publish(effective_); !published) {
            return std::unexpected(published.error());
        }
    }
    return effective_;
}

Result<Subscription> ResourcePolicy::subscribe(ShedStage stage, Consumer consumer) {
    const auto index = static_cast<std::size_t>(stage);
    if (index >= consumers_.size() || !consumer) {
        return fail(ErrorCode::CORE_003, "Invalid pressure consumer");
    }
    try {
        return consumers_[index].observable().subscribe(
            [callback = std::move(consumer)](const Revision<MemoryPressure>& revision) mutable {
                callback(*revision.value);
            });
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not register pressure consumer");
    }
}

Result<void> ResourcePolicy::setPressure(MemoryPressure pressure) {
    if (effective_.pressure == pressure) {
        return {};
    }
    effective_.pressure = pressure;
    effective_.memoryWarning = pressure == MemoryPressure::Reduce;
    effective_.limits = limitsFor(effective_.graphics, pressure);
    effective_.pressureReason = pressure == MemoryPressure::Reduce
        ? std::optional(ErrorCode::RES_001) : std::nullopt;
    Result<void> result;
    for (auto& consumers : consumers_) {
        if (auto notified = consumers.publish(pressure); !notified && result) {
            result = std::unexpected(notified.error());
        }
    }
    auto published = current_.publish(effective_);
    return result ? published : result;
}

Result<void> ResourcePolicy::psiTriggered() {
    resetPsiRecovery();
    return setPressure(MemoryPressure::Reduce);
}

Result<void> ResourcePolicy::samplePsi(double avg10, MonoTime now) {
    if (effective_.pressure != MemoryPressure::Reduce) {
        return {};
    }
    if (!std::isfinite(avg10) || avg10 < 0 || avg10 >= 2.0) {
        resetPsiRecovery();
        return {};
    }
    if (!belowSince_ || now < *belowSince_) {
        belowSince_ = now;
    }
    if (now >= deadlineAfter(120s, *belowSince_)) {
        resetPsiRecovery();
        return setPressure(MemoryPressure::Normal);
    }
    return {};
}

Result<void> ResourcePolicy::sampleMemAvailable(std::uint64_t available, std::uint64_t total) {
    resetPsiRecovery();
    if (total == 0 || available > total) {
        return {};
    }
    const auto ceilTenPercent = total / 10 + (total % 10 != 0 ? 1 : 0);
    const auto floorFifteenPercent = total / 20 * 3 + total % 20 * 3 / 20;
    if (available < ceilTenPercent) {
        return setPressure(MemoryPressure::Reduce);
    }
    if (available > floorFifteenPercent) {
        if (effective_.pressure == MemoryPressure::Reduce) return setPressure(MemoryPressure::Normal);
        if (!effective_.memoryWarning) return {};
        effective_.memoryWarning = false;
        return current_.publish(effective_);
    }
    if (effective_.memoryWarning) return {};
    effective_.memoryWarning = true;
    return current_.publish(effective_);
}

} // namespace jgt::core
