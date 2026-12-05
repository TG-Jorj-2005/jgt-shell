#include <cstdlib>
#include <new>

#include <catch2/catch_test_macros.hpp>

#include "batch.hpp"

namespace {

thread_local std::size_t* allocationCount = nullptr;

struct CountAllocations {
    explicit CountAllocations(std::size_t& count) { allocationCount = &count; }
    ~CountAllocations() { allocationCount = nullptr; }
};

} // namespace

// The batch vectors use scalar operator new. Keep its replacement in this test binary.
void* operator new(std::size_t size) {
    if (allocationCount) {
        ++*allocationCount;
    }
    if (auto* memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc{};
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

TEST_CASE("GLES reuses geometry storage for repeated clipped draws", "[unit][gles]") {
    using namespace jgt::engine;
    using namespace jgt::gles::detail;

    constexpr PhysicalSize size{32, 32};
    constexpr LogicalRect rect{0, 0, 32, 32};
    constexpr FillRect fill{rect, {1, 1, 1, 1}};
    constexpr auto siblings = 2 * maxClipDepth;
    DrawList commands{PushClip{rect, 8}};
    for (std::size_t i = 0; i < siblings; ++i) {
        commands.emplace_back(PushClip{rect, 4});
        commands.emplace_back(fill);
        commands.emplace_back(PopClip{});
    }
    commands.emplace_back(PopClip{});

    Geometry geometry;
    jgt::Result<void> built;
    std::size_t cold = 0;
    {
        const CountAllocations count(cold);
        built = buildGeometry(geometry, commands, size, {});
    }
    REQUIRE(built);
    REQUIRE(cold > 0);

    std::size_t steady = 0;
    {
        const CountAllocations count(steady);
        for (int i = 0; i < 128 && built; ++i) {
            built = buildGeometry(geometry, commands, size, {});
        }
    }
    REQUIRE(built);
    CHECK(steady == 0);
    REQUIRE(geometry.batches.size() == siblings);
    REQUIRE(geometry.masks.size() == siblings + 1);
    CHECK(geometry.masks.front().parent == 0);
    for (std::size_t i = 0; i < siblings; ++i) {
        CHECK(geometry.batches[i].key.mask == i + 2);
        CHECK(geometry.masks[i + 1].parent == 1);
    }
}
