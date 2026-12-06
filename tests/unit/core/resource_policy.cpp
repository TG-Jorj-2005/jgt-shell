#include <catch2/catch_test_macros.hpp>
#include <jgt/core/resource_policy.hpp>

using namespace jgt;
using namespace jgt::core;

TEST_CASE("Resource policy selects Auto profiles from available facts", "[unit]") {
    constexpr std::uint64_t mib = 1024 * 1024;
    constexpr auto sixGiB = 6 * 1024 * mib;
    ResourcePolicy policy;
    auto effective = policy.evaluate({sixGiB, false, 4096, true}, {});
    REQUIRE(effective);
    CHECK(effective->graphics == GraphicsProfile::Balanced);
    CHECK(effective->energy == EnergyMode::Balanced);
    CHECK(effective->limits.textureBytes == 32 * mib);
    CHECK(effective->limits.glyphR8Bytes == 2 * mib);
    CHECK(effective->limits.glyphRgbaBytes == 4 * mib);
    CHECK(effective->limits.decodeBytes == 48 * mib);
    CHECK(effective->limits.workers == 3);

    SECTION("Lower total RAM") {
        effective = policy.evaluate({sixGiB - 1, false, 4096, false}, {});
    }
    SECTION("Software renderer") {
        effective = policy.evaluate({sixGiB, true, 4096, false}, {});
    }
    SECTION("Small texture limit") {
        effective = policy.evaluate({sixGiB, false, 4095, false}, {});
    }
    REQUIRE(effective);
    CHECK(effective->graphics == GraphicsProfile::Lite);
    CHECK(effective->energy == EnergyMode::Eco);
    CHECK(effective->limits.textureBytes == 16 * mib);
    CHECK(effective->limits.glyphR8Bytes == mib);
    CHECK(effective->limits.glyphRgbaBytes == 2 * mib);
    CHECK(effective->limits.decodeBytes == 24 * mib);
    CHECK(effective->limits.workers == 2);
    CHECK(effective->limits.shadows == ShadowStyle::Simple);
    CHECK_FALSE(effective->limits.compositorBlur);
    CHECK_FALSE(effective->limits.wallpaperTransitions);
    CHECK(effective->limits.maxAnimation == std::chrono::milliseconds(150));
    CHECK(effective->limits.maxVisualizerFps == 30);
}

TEST_CASE("Resource policy keeps explicit graphics and energy inputs independent", "[unit]") {
    constexpr std::uint64_t mib = 1024 * 1024;
    ResourcePolicy policy;
    REQUIRE(policy.evaluate({}, {})->graphics == GraphicsProfile::Balanced);
    const auto effective = policy.evaluate({}, {GraphicsProfile::Ultra, EnergyMode::Performance});
    REQUIRE(effective);
    CHECK(effective->graphics == GraphicsProfile::Ultra);
    CHECK(effective->energy == EnergyMode::Performance);
    CHECK(effective->limits.textureBytes == 64 * mib);
    CHECK(effective->limits.glyphR8Bytes == 4 * mib);
    CHECK(effective->limits.glyphRgbaBytes == 8 * mib);
    CHECK(effective->limits.decodeBytes == 96 * mib);
    CHECK(effective->limits.workers == 4);
    CHECK(effective->limits.dynamicPalettes);
    CHECK(policy.current().snapshot().value->energy == EnergyMode::Performance);
}

TEST_CASE("Resource policy sheds in order and applies strict MemAvailable thresholds", "[unit]") {
    ResourcePolicy policy;
    constexpr std::array order{ShedStage::OptionalEffects, ShedStage::Transitions, ShedStage::Thumbnails,
                               ShedStage::TextureCache, ShedStage::AtlasTrim};
    std::vector<std::pair<ShedStage, MemoryPressure>> changes;
    std::vector<Subscription> consumers;
    for (auto stage = order.rbegin(); stage != order.rend(); ++stage) {
        auto subscriber = policy.subscribe(*stage, [&, stage = *stage](MemoryPressure pressure) {
            changes.emplace_back(stage, pressure);
        });
        REQUIRE(subscriber);
        consumers.push_back(std::move(*subscriber));
    }

    REQUIRE(policy.sampleMemAvailable(10, 100));
    CHECK(changes.empty());
    REQUIRE(policy.sampleMemAvailable(9, 100));
    REQUIRE(changes.size() == order.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        CHECK(changes[index] == std::pair{order[index], MemoryPressure::Reduce});
    }
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    CHECK(policy.effective().pressureReason == ErrorCode::RES_001);
    CHECK(policy.effective().limits.textureBytes == 16u * 1024 * 1024);
    CHECK_FALSE(policy.effective().limits.compositorBlur);

    REQUIRE(policy.sampleMemAvailable(15, 100));
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    REQUIRE(policy.sampleMemAvailable(16, 100));
    CHECK(policy.effective().pressure == MemoryPressure::Normal);
    CHECK_FALSE(policy.effective().pressureReason);
    REQUIRE(changes.size() == order.size() * 2);
    for (std::size_t index = 0; index < order.size(); ++index) {
        CHECK(changes[order.size() + index] == std::pair{order[index], MemoryPressure::Normal});
    }
}

TEST_CASE("Memory warning and critical shedding restore above the hysteresis boundary", "[unit]") {
    ResourcePolicy policy;
    REQUIRE(policy.sampleMemAvailable(14, 100));
    CHECK(policy.effective().memoryWarning);
    CHECK(policy.effective().pressure == MemoryPressure::Normal);
    REQUIRE(policy.sampleMemAvailable(9, 100));
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    CHECK_FALSE(policy.effective().limits.wallpaperTransitions);
    REQUIRE(policy.sampleMemAvailable(15, 100));
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    REQUIRE(policy.sampleMemAvailable(16, 100));
    CHECK(policy.effective().pressure == MemoryPressure::Normal);
    CHECK(policy.effective().limits.wallpaperTransitions);
    CHECK_FALSE(policy.effective().memoryWarning);
}
