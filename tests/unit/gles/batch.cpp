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
    const auto built = buildGeometry(commands, {100, 100}, Scale{2, 1.5F});
    REQUIRE(built);
    REQUIRE(built->batches.size() == 4);
    CHECK(built->batches[0].indexCount == 12);
    CHECK(built->batches[1].key.texture == TextureId{7});
    CHECK(built->batches[1].firstIndex == 12);
    CHECK(built->batches[1].indexCount == 12);
    CHECK(built->batches[2].key.texture == TextureId{8});
    CHECK(built->batches[3].key.mode == Mode::Solid);
    REQUIRE(built->vertices.size() == 24);
    CHECK(built->vertices[0].pixel == LogicalPoint{2, 3});
    CHECK(built->vertices[2].pixel == LogicalPoint{10, 12});
    CHECK(built->vertices[4].color == blue);
    CHECK(built->vertices[8].color == Color{0.5F, 0.5F, 0.5F, 0.5F});
    CHECK(built->vertices[10].uv == LogicalPoint{1, 1});
    REQUIRE(built->indices.size() == 36);
    CHECK(built->indices[6] == 4);
    CHECK(built->indices[11] == 7);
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
    const auto built = buildGeometry(commands, {100, 100}, Scale{1});
    REQUIRE(built);
    REQUIRE(built->batches.size() == 3);
    const auto& rounded = built->batches[0].key;
    CHECK(rounded.scissor == PhysicalRect{3, 5, 12, 12});
    REQUIRE(rounded.mask);
    CHECK(rounded.mask->pixelToLocal.map({5, 9}) == LogicalPoint{2, 4});
    CHECK(rounded.mask->radius == 3);
    CHECK(built->vertices[0].pixel == LogicalPoint{4, 6});
    CHECK(built->vertices[2].pixel == LogicalPoint{44, 46});
    CHECK(built->vertices[0].color == Color{0.125F, 0.125F, 0.125F, 0.125F});
    CHECK_FALSE(built->batches[1].key.mask);
    CHECK(built->batches[1].key.scissor == PhysicalRect{0, 0, 18, 18});
    CHECK(built->batches[2].key.scissor == PhysicalRect{0, 0, 100, 100});
}

TEST_CASE("GLES rejects malformed command stacks and gradients", "[unit][gles]") {
    const PhysicalSize size{10, 10};
    CHECK_FALSE(buildGeometry(DrawList{PopOpacity{}}, size, {}));
    CHECK_FALSE(buildGeometry(DrawList{PushTransform{}}, size, {}));
    CHECK_FALSE(buildGeometry(DrawList{PushOpacity{2}, PopOpacity{}}, size, {}));
    LinearGradient gradient{};
    gradient.stops[0].offset = 0.8F;
    gradient.stops[1].offset = 0.3F;
    const DrawList unsorted{RoundedRect{{0, 0, 5, 5}, {}, gradient, 0, {}}};
    CHECK_FALSE(buildGeometry(unsorted, size, {}));
}

TEST_CASE("GLES damage rounds outward and uses the buffer's lower-left origin", "[unit][gles]") {
    const std::array<LogicalRect, 4> logical{{{-1, 2, 3.5F, 4.25F}, {7, 9, 8, 8},
                                             {100, 100, 2, 2}, {0.5F, 0.5F, 0, 2}}};
    const auto damage = bufferDamage(logical, {12, 20}, Scale{1.5F, 2});
    REQUIRE(damage.size() == 2);
    CHECK(damage[0] == PhysicalRect{0, 7, 4, 9});
    CHECK(damage[1] == PhysicalRect{10, 0, 2, 2});
}
