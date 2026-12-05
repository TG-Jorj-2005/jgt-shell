#include <catch2/catch_test_macros.hpp>

#include "batch.hpp"

using namespace jgt::engine;
using namespace jgt::gles::detail;

TEST_CASE("GLES batches adjacent compatible quads in painter order", "[unit][gles]") {
    const Color red{1, 0, 0, 1};
    const Color blue{0, 0, 1, 1};
    const LogicalRect rect{1, 2, 4, 6};
    const LogicalRect uv{0, 0, 1, 1};
    const DrawList commands{FillRect{rect, red}, FillRect{rect, blue}, Image{{7}, uv, rect, 0.5F},
                            Image{{7}, uv, rect, 1}, Image{{8}, uv, rect, 1}, FillRect{rect, red}};
    Geometry geometry;
    REQUIRE(buildGeometry(geometry, commands, {100, 100}, Scale{2, 1.5F}));
    REQUIRE(geometry.batches.size() == 4);
    CHECK(geometry.batches[0].indexCount == 12);
    CHECK(geometry.batches[1].key.texture == TextureId{7});
    CHECK(geometry.batches[1].firstIndex == 12);
    CHECK(geometry.batches[1].indexCount == 12);
    CHECK(geometry.batches[2].key.texture == TextureId{8});
    CHECK(geometry.batches[3].key.mode == Mode::Solid);
    REQUIRE(geometry.vertices.size() == 24);
    CHECK(geometry.vertices[0].pixel == LogicalPoint{2, 3});
    CHECK(geometry.vertices[2].pixel == LogicalPoint{10, 12});
    CHECK(geometry.vertices[4].color == blue);
    CHECK(geometry.vertices[8].color == Color{0.5F, 0.5F, 0.5F, 0.5F});
    CHECK(geometry.vertices[10].uv == LogicalPoint{1, 1});
    REQUIRE(geometry.indices.size() == 36);
    CHECK(geometry.indices[6] == 4);
    CHECK(geometry.indices[11] == 7);
}

TEST_CASE("GLES composes transforms and opacity and restores clip state", "[unit][gles]") {
    constexpr Color white{1, 1, 1, 1};
    constexpr LogicalRect rect{0, 0, 20, 20};
    const DrawList commands{
        PushClip{{0, 0, 18, 18}, 0}, PushTransform{{1, 0, 0, 1, 3, 5}},
        PushClip{{0, 0, 12, 12}, 3}, PushTransform{{2, 0, 0, 2, 1, 1}},
        PushOpacity{0.25F}, PushOpacity{0.5F}, FillRect{rect, white},
        PopOpacity{}, PopOpacity{}, PopTransform{}, PopClip{}, FillRect{rect, white},
        PopTransform{}, PopClip{}, FillRect{rect, white}
    };
    Geometry geometry;
    REQUIRE(buildGeometry(geometry, commands, {100, 100}, Scale{1}));
    REQUIRE(geometry.batches.size() == 3);
    const auto& rounded = geometry.batches[0].key;
    CHECK(rounded.scissor == PhysicalRect{3, 5, 12, 12});
    REQUIRE(rounded.mask == 1);
    REQUIRE(geometry.masks.size() == 1);
    CHECK(geometry.masks.front().pixelToLocal.map({5, 9}) == LogicalPoint{2, 4});
    CHECK(geometry.masks.front().radius == 3);
    CHECK(geometry.vertices[0].pixel == LogicalPoint{4, 6});
    CHECK(geometry.vertices[2].pixel == LogicalPoint{44, 46});
    CHECK(geometry.vertices[0].color == Color{0.125F, 0.125F, 0.125F, 0.125F});
    CHECK_FALSE(geometry.batches[1].key.mask);
    CHECK(geometry.batches[1].key.scissor == PhysicalRect{0, 0, 18, 18});
    CHECK(geometry.batches[2].key.scissor == PhysicalRect{0, 0, 100, 100});
}

TEST_CASE("GLES keeps every ancestor mask through the clip depth limit", "[unit][gles]") {
    constexpr PhysicalSize size{32, 32};
    constexpr LogicalRect rect{0, 0, 32, 32};
    constexpr FillRect fill{rect, {1, 1, 1, 1}};
    Geometry geometry;
    DrawList commands(maxClipDepth, PushClip{rect, 8});
    commands.push_back(PushClip{rect, 0});
    commands.insert(commands.end(), maxClipDepth + 1, PopClip{});
    CHECK_FALSE(buildGeometry(geometry, commands, size, {}));
    commands.resize(maxClipDepth);
    commands.push_back(fill);
    commands.push_back(PopClip{});
    commands.push_back(fill);
    commands.insert(commands.end(), maxClipDepth - 1, PopClip{});
    commands.push_back(fill);
    REQUIRE(buildGeometry(geometry, commands, size, {}));
    REQUIRE(geometry.batches.size() == 3);
    REQUIRE(geometry.masks.size() == maxClipDepth);
    CHECK(geometry.batches[0].key.mask == maxClipDepth);
    CHECK(geometry.batches[1].key.mask == maxClipDepth - 1);
    CHECK(geometry.batches[2].key.mask == 0);
    for (std::size_t i = 0; i < geometry.masks.size(); ++i) {
        CHECK(geometry.masks[i].parent == i);
    }
}

TEST_CASE("GLES rejects malformed command stacks and gradients", "[unit][gles]") {
    const PhysicalSize size{10, 10};
    Geometry geometry;
    CHECK_FALSE(buildGeometry(geometry, DrawList{PopOpacity{}}, size, {}));
    CHECK_FALSE(buildGeometry(geometry, DrawList{PushTransform{}}, size, {}));
    CHECK_FALSE(buildGeometry(geometry, DrawList{PushOpacity{2}, PopOpacity{}}, size, {}));
    LinearGradient gradient{};
    gradient.stops[0].offset = 0.8F;
    gradient.stops[1].offset = 0.3F;
    const DrawList unsorted{RoundedRect{{0, 0, 5, 5}, {}, gradient, 0, {}}};
    CHECK_FALSE(buildGeometry(geometry, unsorted, size, {}));
}

TEST_CASE("GLES damage rounds outward and uses the buffer's lower-left origin", "[unit][gles]") {
    const std::array<LogicalRect, 4> logical{{{-1, 2, 3.5F, 4.25F}, {7, 9, 8, 8},
                                             {100, 100, 2, 2}, {0.5F, 0.5F, 0, 2}}};
    std::array<PhysicalRect, maxDamageRects> storage;
    const auto damage = bufferDamage(storage, logical, {12, 20}, Scale{1.5F, 2});
    REQUIRE(damage.size() == 2);
    CHECK(damage[0] == PhysicalRect{0, 7, 4, 9});
    CHECK(damage[1] == PhysicalRect{10, 0, 2, 2});
}
