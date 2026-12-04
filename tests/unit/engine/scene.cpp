#include <jgt/engine/widgets.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>

using namespace jgt::engine;
using namespace std::chrono_literals;

namespace {

class MeasuredNode : public Node {
public:
    explicit MeasuredNode(LogicalSize desired) : desired_(desired) {}
    int measured = 0;
    int arranged = 0;

private:
    LogicalSize onMeasure(Constraints) override {
        ++measured;
        return desired_;
    }

    void onArrange(LogicalSize) override { ++arranged; }
    LogicalSize desired_;
};

std::unique_ptr<Node> fixed(float width, float height) {
    auto node = std::make_unique<Node>();
    node->setFixedSize(LogicalSize{width, height});
    return node;
}

void emit(SceneRoot& scene) {
    DrawList commands;
    REQUIRE(scene.emit(commands));
}

KeyEvent key(KeySymbol symbol, bool shift = false) {
    return {static_cast<std::uint32_t>(symbol), {}, {shift}, true, false};
}

} // namespace

TEST_CASE("Engine node dirtiness follows ownership and layout skips clean subtrees", "[engine]") {
    auto row = std::make_unique<Box>();
    auto first = std::make_unique<MeasuredNode>(LogicalSize{12, 12});
    auto second = std::make_unique<MeasuredNode>(LogicalSize{20, 20});
    auto& a = *first;
    auto& b = *second;
    row->append(std::move(first));
    row->append(std::move(second));
    SceneRoot scene(std::move(row));
    scene.layout({100, 30});
    emit(scene);
    REQUIRE_FALSE(scene.needsFrame());
    const auto measured = b.measured;
    const auto arranged = b.arranged;

    a.invalidate(DirtyFlags::Paint);
    CHECK(hasDirty(scene.node().dirty(), DirtyFlags::Paint));
    scene.layout({100, 30});
    emit(scene);
    CHECK(b.measured == measured);
    CHECK(b.arranged == arranged);

    a.invalidate(DirtyFlags::Layout);
    CHECK(hasDirty(scene.node().dirty(), DirtyFlags::Layout));
    scene.layout({100, 30});
    emit(scene);
    CHECK(b.measured == measured);
    CHECK(b.arranged == arranged);

    const auto stale = a.id();
    auto detached = scene.node().detach(stale);
    REQUIRE(detached);
    CHECK_FALSE(detached->id());
    CHECK(detached->parent() == nullptr);
    CHECK(scene.find(stale) == nullptr);
    CHECK(hasDirty(scene.node().dirty(), DirtyFlags::Children));
    auto& reinserted = scene.node().insert(0, std::move(detached));
    CHECK(reinserted.id() != stale);
    CHECK(reinserted.id().generation == stale.generation);
    CHECK(reinserted.parent() == &scene.node());
    SceneRoot other(std::make_unique<Node>());
    CHECK(other.find(reinserted.id()) == nullptr);
}

TEST_CASE("Engine box lays out padding spacing flex and limits on either axis", "[engine]") {
    const auto direction = GENERATE(Direction::Row, Direction::Column);
    auto box = std::make_unique<Box>(direction);
    box->setPadding({5, 5, 5, 5});
    box->setSpacing(4);
    box->setAlignment(MainAlign::Start, CrossAlign::Center);
    auto& first = box->append(fixed(10, 10));
    auto& second = box->append(std::make_unique<Node>());
    auto& third = box->append(std::make_unique<Node>());
    second.setFlexGrow(1);
    third.setFlexGrow(2);
    second.setSizeLimits({{10, 10}, {20, 20}});
    third.setSizeLimits({{10, 10}, {80, 80}});
    SceneRoot scene(std::move(box));

    if (direction == Direction::Row) {
        scene.layout({100, 30});
        CHECK(first.bounds() == LogicalRect{5, 10, 10, 10});
        CHECK(second.bounds() == LogicalRect{19, 10, 20, 10});
        CHECK(third.bounds() == LogicalRect{43, 10, 52, 10});
    } else {
        scene.layout({30, 100});
        CHECK(first.bounds() == LogicalRect{10, 5, 10, 10});
        CHECK(second.bounds() == LogicalRect{10, 19, 10, 20});
        CHECK(third.bounds() == LogicalRect{10, 43, 10, 52});
    }
    CHECK(second.measure({}) == LogicalSize{10, 10});
    CHECK(second.measure({{90, 90}, {100, 100}}) == LogicalSize{90, 90});
    CHECK(first.measure({{}, {5, 5}}) == LogicalSize{5, 5});
}

TEST_CASE("Engine stack measures padding and aligns overlapping children", "[engine]") {
    auto stack = std::make_unique<Stack>();
    stack->setPadding({3, 5, 7, 9});
    stack->setAlignment(CrossAlign::Center, CrossAlign::End);
    auto& first = stack->append(fixed(20, 10));
    auto& second = stack->append(fixed(10, 30));
    CHECK(stack->measure({}) == LogicalSize{30, 44});

    SceneRoot scene(std::move(stack));
    scene.layout({60, 50});
    CHECK(first.bounds() == LogicalRect{18, 31, 20, 10});
    CHECK(second.bounds() == LogicalRect{23, 11, 10, 30});
    CHECK(scene.hitTest({25, 35}) == second.id());
}

TEST_CASE("Engine hit testing uses paint order affine transforms and rounded clips", "[engine]") {
    auto stack = std::make_unique<Stack>();
    auto& lower = stack->append(fixed(80, 80));
    auto clip = std::make_unique<Stack>();
    clip->setFixedSize(LogicalSize{30, 30});
    clip->setOffset({10, 10});
    clip->setClipToBounds(true, 10);
    auto child = fixed(30, 30);
    child->setTransform({0, -1, 1, 0, 25, 0});
    auto& upper = clip->append(std::move(child));
    auto& clippedParent = stack->append(std::move(clip));
    SceneRoot scene(std::move(stack));
    scene.layout({80, 80});
    CHECK(scene.hitTest({20, 20}) == upper.id());
    CHECK(scene.hitTest({11, 11}) == lower.id());
    CHECK(scene.hitTest({41, 25}) == lower.id());
    CHECK(scene.hitTest({38, 25}) == clippedParent.id());
    upper.setEnabled(false);
    CHECK(scene.hitTest({20, 20}) == clippedParent.id());
}

TEST_CASE("Engine focus traversal wraps and skips disabled or hidden subtrees", "[engine]") {
    auto box = std::make_unique<Box>();
    auto& first = box->append(std::make_unique<Button>());
    auto& disabled = box->append(std::make_unique<Button>());
    auto& hiddenParent = box->append(std::make_unique<Stack>());
    auto& hidden = hiddenParent.append(std::make_unique<Button>());
    auto& last = box->append(std::make_unique<Button>());
    disabled.setEnabled(false);
    hiddenParent.setVisible(false);
    SceneRoot scene(std::move(box));
    scene.layout({200, 30});
    CHECK_FALSE(scene.focus(hidden.id()));
    REQUIRE(scene.dispatch(key(KeySymbol::Tab)));
    CHECK(scene.focused() == first.id());
    REQUIRE(scene.dispatch(key(KeySymbol::Tab)));
    CHECK(scene.focused() == last.id());
    REQUIRE(scene.dispatch(key(KeySymbol::Tab)));
    CHECK(scene.focused() == first.id());
    REQUIRE(scene.dispatch(key(KeySymbol::Tab, true)));
    CHECK(scene.focused() == last.id());
    auto detached = scene.node().detach(last.id());
    REQUIRE(detached);
    CHECK_FALSE(scene.focused());
}

TEST_CASE("Engine button activates through child hit capture and keyboard", "[engine]") {
    int activated = 0;
    auto stack = std::make_unique<Stack>();
    auto button = std::make_unique<Button>([&] { ++activated; });
    button->setFixedSize(LogicalSize{60, 40});
    auto& icon = button->append(std::make_unique<Icon>());
    auto& target = stack->append(std::move(button));
    SceneRoot scene(std::move(stack));
    scene.layout({120, 80});

    scene.dispatch(PointerEnter{{30, 20}});
    CHECK(scene.hovered() == icon.id());
    CHECK(target.hovered());
    REQUIRE(scene.dispatch(PointerButton{PointerButtonKind::Primary, true}));
    CHECK(scene.captured() == icon.id());
    CHECK(target.pressed());
    CHECK(scene.focused() == target.id());
    scene.dispatch(PointerMotion{{90, 70}});
    CHECK(scene.captured() == icon.id());
    scene.dispatch(PointerButton{PointerButtonKind::Primary, false});
    CHECK_FALSE(scene.captured());
    CHECK_FALSE(target.pressed());
    CHECK(activated == 0);

    scene.dispatch(PointerMotion{{30, 20}});
    scene.dispatch(PointerButton{PointerButtonKind::Primary, true});
    scene.dispatch(PointerLeave{});
    CHECK(scene.captured() == icon.id());
    scene.dispatch(PointerEnter{{30, 20}});
    scene.dispatch(PointerButton{PointerButtonKind::Primary, false});
    CHECK(activated == 1);
    REQUIRE(scene.dispatch(key(KeySymbol::Enter)));
    REQUIRE(scene.dispatch(key(KeySymbol::Space)));
    auto repeated = key(KeySymbol::Space);
    repeated.repeat = true;
    REQUIRE(scene.dispatch(repeated));
    CHECK(activated == 3);
    scene.dispatch(PointerButton{PointerButtonKind::Primary, true});
    const auto id = target.id();
    auto detached = scene.node().detach(id);
    REQUIRE(detached);
    CHECK_FALSE(scene.captured());
    CHECK_FALSE(scene.focused());
    scene.dispatch(PointerButton{PointerButtonKind::Primary, false});
    CHECK(activated == 3);
}

TEST_CASE("Engine scroll view clips and clamps axis scroll and content resize", "[engine]") {
    auto stack = std::make_unique<Stack>();
    auto scroll = std::make_unique<ScrollView>(true, true);
    auto& content = scroll->append(fixed(100, 120));
    scroll->setFixedSize(LogicalSize{40, 50});
    auto& viewport = static_cast<ScrollView&>(stack->append(std::move(scroll)));
    SceneRoot scene(std::move(stack));
    scene.layout({200, 200});
    CHECK(viewport.scrollLimit() == LogicalPoint{60, 70});
    CHECK(scene.hitTest({41, 20}) == scene.node().id());
    scene.dispatch(PointerEnter{{10, 10}});
    REQUIRE(scene.dispatch(PointerAxis{{100, 100}}));
    CHECK(viewport.scrollOffset() == LogicalPoint{60, 70});
    scene.layout({200, 200});
    CHECK(content.bounds() == LogicalRect{-60, -70, 100, 120});
    CHECK_FALSE(scene.dispatch(PointerAxis{{1, 1}}));
    REQUIRE(scene.dispatch(PointerAxis{{-100, -15}}));
    CHECK(viewport.scrollOffset() == LogicalPoint{0, 55});
    content.setFixedSize(LogicalSize{20, 20});
    scene.layout({200, 200});
    CHECK(viewport.scrollOffset() == LogicalPoint{});
    CHECK(viewport.scrollLimit() == LogicalPoint{});
}

TEST_CASE("Engine timeline eases elapsed time and reduced motion settles active properties", "[engine]") {
    const auto start = jgt::core::MonoTime{} + 10s;
    CHECK(Timeline{start, 1s, Easing::Linear}.sample(start + 250ms).progress == Catch::Approx(0.25));
    CHECK(Timeline{start, 1s, Easing::EaseOutCubic}.sample(start + 500ms).progress == Catch::Approx(0.875));
    CHECK(Timeline{start, 1s, Easing::EaseInOutCubic}.sample(start + 250ms).progress == Catch::Approx(0.0625));
    CHECK(Timeline{start, 1s, Easing::EaseInOutCubic}.sample(start + 750ms).progress == Catch::Approx(0.9375));
    CHECK(Timeline{start, 1s, Easing::SpringLite}.sample(start + 500ms).progress > 1);
    CHECK(Timeline{start, 1s, Easing::SpringLite}.sample(start + 1s).finished);
    CHECK(Timeline{start, 1s, Easing::Linear}.sample(start - 1s).progress == 0);
    CHECK(Timeline{start, 1s, Easing::Linear}.sample(start, true).finished);

    SceneRoot scene(std::make_unique<Container>());
    scene.layout({100, 100});
    emit(scene);
    REQUIRE_FALSE(scene.needsFrame());
    const auto id = scene.node().id();
    const Timeline timeline{start, 1s, Easing::Linear};
    const auto color = Color::fromStraight(0.5F, 0, 1, 1);
    scene.animateOpacity(id, timeline, 1, 0.5F);
    scene.animateOffset(id, timeline, {}, {10, 20});
    scene.animateColor(id, timeline, {}, color);
    scene.update(start + 500ms);
    CHECK(scene.node().opacity() == Catch::Approx(0.75));
    CHECK(scene.node().offset() == LogicalPoint{5, 10});
    CHECK(scene.node().colorOverride() == color.withOpacity(0.5F));
    emit(scene);
    CHECK(scene.needsFrame());
    scene.setReducedMotion(true);
    CHECK(scene.node().opacity() == Catch::Approx(0.5));
    CHECK(scene.node().offset() == LogicalPoint{10, 20});
    CHECK(scene.node().colorOverride() == color);
    scene.animateOffset(id, timeline, {10, 20}, {});
    CHECK(scene.node().offset() == LogicalPoint{});
    emit(scene);
    CHECK_FALSE(scene.needsFrame());
}

TEST_CASE("Engine damage unions old new and detached bounds and resets on surface change", "[engine]") {
    auto stack = std::make_unique<Stack>();
    auto& a = stack->append(fixed(10, 10));
    auto& b = stack->append(fixed(10, 20));
    b.setOffset({70, 20});
    SceneRoot scene(std::move(stack));
    scene.layout({100, 80});
    REQUIRE(scene.damage() == LogicalRect{0, 0, 100, 80});
    emit(scene);

    a.setOffset({20, 10});
    b.invalidate(DirtyFlags::Paint);
    scene.layout({100, 80});
    CHECK(scene.damage() == LogicalRect{0, 0, 80, 40});
    emit(scene);
    CHECK(scene.damage() == LogicalRect{0, 0, 80, 40});
    CHECK_FALSE(scene.needsFrame());
    REQUIRE(scene.node().detach(b.id()));
    scene.layout({100, 80});
    CHECK(scene.damage() == LogicalRect{70, 20, 10, 20});
    emit(scene);
    scene.layout({100, 80}, Scale{1.25F});
    CHECK(scene.damage() == LogicalRect{0, 0, 100, 80});
    emit(scene);
    scene.layout({50, 40}, Scale{1.25F});
    CHECK(scene.damage() == LogicalRect{0, 0, 50, 40});
    emit(scene);
    CHECK_FALSE(scene.needsFrame());
}
