#include <jgt/engine/scene.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace jgt::engine {
namespace {

constexpr auto layoutFlags = DirtyFlags::Layout | DirtyFlags::Children;
std::atomic<std::uint64_t> nextGeneration{1};

float nonnegative(float value) {
    return std::isfinite(value) ? std::max(0.0F, value) : 0;
}

Constraints normalized(Constraints c) {
    c.min = {nonnegative(c.min.width), nonnegative(c.min.height)};
    c.max = {std::max(c.min.width, std::isnan(c.max.width) ? c.min.width : c.max.width),
             std::max(c.min.height, std::isnan(c.max.height) ? c.min.height : c.max.height)};
    return c;
}

LogicalSize clampSize(LogicalSize size, Constraints c) {
    return {std::clamp(nonnegative(size.width), c.min.width, c.max.width),
            std::clamp(nonnegative(size.height), c.min.height, c.max.height)};
}

bool empty(LogicalRect r) {
    return r.width <= 0 || r.height <= 0;
}

LogicalRect intersect(LogicalRect a, LogicalRect b) {
    const auto x = std::max(a.x, b.x);
    const auto y = std::max(a.y, b.y);
    return {x, y, std::max(0.0F, std::min(a.x + a.width, b.x + b.width) - x),
            std::max(0.0F, std::min(a.y + a.height, b.y + b.height) - y)};
}

LogicalRect unite(LogicalRect a, LogicalRect b) {
    if (empty(a)) {
        return b;
    }
    if (empty(b)) {
        return a;
    }
    const auto x = std::min(a.x, b.x);
    const auto y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x,
            std::max(a.y + a.height, b.y + b.height) - y};
}

LogicalRect mapped(LogicalRect r, Transform2D t) {
    const auto a = t.map({r.x, r.y});
    const auto b = t.map({r.x + r.width, r.y});
    const auto c = t.map({r.x + r.width, r.y + r.height});
    const auto d = t.map({r.x, r.y + r.height});
    const auto x = std::min({a.x, b.x, c.x, d.x});
    const auto y = std::min({a.y, b.y, c.y, d.y});
    return {x, y, std::max({a.x, b.x, c.x, d.x}) - x, std::max({a.y, b.y, c.y, d.y}) - y};
}

bool contains(LogicalRect r, LogicalPoint p, float radius = 0) {
    if (!(p.x >= 0 && p.y >= 0 && p.x < r.width && p.y < r.height)) {
        return false;
    }
    const auto rad = std::min(radius, std::min(r.width, r.height) / 2);
    const auto dx = p.x - std::clamp(p.x, rad, r.width - rad);
    const auto dy = p.y - std::clamp(p.y, rad, r.height - rad);
    return dx * dx + dy * dy <= rad * rad;
}

bool within(const Node* node, const Node* ancestor) {
    for (; node; node = node->parent()) {
        if (node == ancestor) {
            return true;
        }
    }
    return false;
}

float mix(float from, float to, float t) {
    return std::lerp(from, to, t);
}

} // namespace

Node& Node::append(std::unique_ptr<Node> child) {
    return insert(children_.size(), std::move(child));
}

Node& Node::insert(std::size_t index, std::unique_ptr<Node> child) {
    if (!child || index > children_.size()) {
        throw std::invalid_argument("Invalid scene child or insertion index");
    }
    auto& added = **children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), std::move(child));
    added.parent_ = this;
    added.bind(root_);
    added.changeSubtree();
    propagate(DirtyFlags::Children);
    return added;
}

std::unique_ptr<Node> Node::detach(NodeId id) {
    if (!id) {
        return {};
    }
    const auto found = std::ranges::find_if(children_, [id](const auto& child) { return child->id() == id; });
    return found == children_.end() ? nullptr : detach(**found);
}

std::unique_ptr<Node> Node::detach(Node& child) {
    const auto found = std::ranges::find_if(children_, [&child](const auto& entry) { return entry.get() == &child; });
    if (found == children_.end()) {
        return {};
    }
    if (root_) {
        root_->addDamage(child.paintedSubtree_);
    }
    child.bind(nullptr);
    child.parent_ = nullptr;
    auto detached = std::move(*found);
    children_.erase(found);
    propagate(DirtyFlags::Children);
    return detached;
}

void Node::bind(SceneRoot* root) {
    if (root_) {
        root_->unregisterNode(*this);
    }
    root_ = root;
    id_ = {};
    paintedBounds_ = paintedSubtree_ = {};
    if (root_) {
        root_->registerNode(*this);
    }
    for (auto& child : children_) {
        child->bind(root);
    }
}

void Node::propagate(DirtyFlags flags) {
    if (flags == DirtyFlags::None) {
        return;
    }
    const bool layout = hasDirty(flags, layoutFlags);
    for (auto* node = this; node; node = node->parent_) {
        node->dirty_ = node->dirty_ | flags;
        node->subtreePaintDirty_ = true;
        if (layout) {
            node->layoutDirty_ = true;
            node->measurements_ = {};
        }
    }
}

void Node::invalidate(DirtyFlags flags) {
    if (hasDirty(flags, DirtyFlags::Paint | layoutFlags)) {
        paintDirty_ = true;
    }
    propagate(flags);
}

void Node::changeSubtree() {
    subtreeChanged_ = true;
    propagate(DirtyFlags::Paint);
}

void Node::setVisible(bool value) {
    if (visible_ != value) {
        visible_ = value;
        changeSubtree();
    }
}

void Node::setOpacity(float value) {
    value = std::clamp(nonnegative(value), 0.0F, 1.0F);
    if (opacity_ != value) {
        opacity_ = value;
        changeSubtree();
    }
}

void Node::setClipToBounds(bool value, float radius) {
    radius = nonnegative(radius);
    if (clip_ != value || clipRadius_ != radius) {
        clip_ = value;
        clipRadius_ = radius;
        changeSubtree();
    }
}

void Node::setTransform(Transform2D value) {
    if (transform_ != value) {
        transform_ = value;
        changeSubtree();
    }
}

void Node::setOffset(LogicalPoint value) {
    if (offset_ != value) {
        offset_ = value;
        changeSubtree();
    }
}

void Node::setEnabled(bool value) {
    if (enabled_ != value) {
        enabled_ = value;
        changeSubtree();
    }
}

void Node::setFocusable(bool value) {
    if (focusable_ != value) {
        focusable_ = value;
        invalidate(DirtyFlags::Paint);
    }
}

void Node::setSizeLimits(Constraints value) {
    value = normalized(value);
    if (limits_ != value) {
        limits_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Node::setFixedSize(std::optional<LogicalSize> value) {
    if (fixedSize_ != value) {
        fixedSize_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Node::setFlexGrow(float value) {
    value = nonnegative(value);
    if (flexGrow_ != value) {
        flexGrow_ = value;
        if (parent_) {
            parent_->propagate(DirtyFlags::Layout);
        }
    }
}

void Node::setColorOverride(std::optional<Color> value) {
    if (colorOverride_ != value) {
        colorOverride_ = value;
        invalidate(DirtyFlags::Paint);
    }
}

bool Node::hovered() const noexcept {
    return root_ && within(root_->find(root_->hovered()), this);
}

bool Node::pressed() const noexcept {
    return root_ && root_->press_ == id_ && root_->eligible(id_);
}

bool Node::focused() const noexcept {
    return root_ && root_->focused() == id_;
}

Constraints Node::sizeLimits() const noexcept {
    if (fixedSize_) {
        const auto size = clampSize(*fixedSize_, limits_);
        return {size, size};
    }
    return limits_;
}

LogicalSize Node::measure(Constraints outer) {
    outer = normalized(outer);
    for (const auto& entry : measurements_) {
        if (entry && entry->constraints == outer) {
            return entry->size;
        }
    }
    const auto limits = sizeLimits();
    const Constraints inner{clampSize(limits.min, outer),
                            {std::clamp(limits.max.width, outer.min.width, outer.max.width),
                             std::clamp(limits.max.height, outer.min.height, outer.max.height)}};
    const auto measured = clampSize(onMeasure(inner), inner);
    measurements_[nextMeasurement_] = Measurement{outer, measured};
    nextMeasurement_ = (nextMeasurement_ + 1) % measurements_.size();
    return measured;
}

void Node::arrange(LogicalRect rect) {
    rect.width = nonnegative(rect.width);
    rect.height = nonnegative(rect.height);
    const bool sizeChanged = !arranged_ || rect.width != bounds_.width || rect.height != bounds_.height;
    if (!arranged_ || rect != bounds_) {
        bounds_ = rect;
        geometryDirty_ = true;
        propagate(DirtyFlags::Paint);
    }
    arranged_ = true;
    if (sizeChanged || layoutDirty_) {
        layoutDirty_ = false;
        onArrange({rect.width, rect.height});
    }
}

LogicalSize Node::onMeasure(Constraints constraints) {
    LogicalSize size{};
    for (const auto& child : children_) {
        const auto desired = child->measure({{}, constraints.max});
        size.width = std::max(size.width, desired.width);
        size.height = std::max(size.height, desired.height);
    }
    return size;
}

void Node::onArrange(LogicalSize size) {
    for (const auto& child : children_) {
        const auto desired = child->measure({{}, size});
        child->arrange({0, 0, desired.width, desired.height});
    }
}

Result<void> Node::onPaint(DrawList&, const PaintContext&) const {
    return {};
}

Transform2D Node::localTransform() const noexcept {
    auto result = transform_;
    result.tx += bounds_.x + offset_.x;
    result.ty += bounds_.y + offset_.y;
    return result;
}

Node* Node::hitTest(LogicalPoint point) {
    if (!visible_ || !enabled_ || opacity_ <= 0 || !arranged_) {
        return nullptr;
    }
    const auto t = localTransform();
    const auto det = t.xx * t.yy - t.xy * t.yx;
    if (det == 0 || !std::isfinite(det)) {
        return nullptr;
    }
    const auto x = point.x - t.tx;
    const auto y = point.y - t.ty;
    point = {(t.yy * x - t.xy * y) / det, (t.xx * y - t.yx * x) / det};
    if (clip_ && !contains(localBounds(), point, clipRadius_)) {
        return nullptr;
    }
    for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
        if (auto* hit = (*it)->hitTest(point)) {
            return hit;
        }
    }
    return contains(localBounds(), point) ? this : nullptr;
}

bool Node::interactive() const noexcept {
    for (auto* node = this; node; node = node->parent_) {
        if (!node->visible_ || !node->enabled_ || node->opacity_ <= 0) {
            return false;
        }
    }
    return true;
}

LogicalRect Node::collectDamage(Transform2D parent, LogicalRect clip, bool show, bool moved, bool covered) {
    if (!subtreePaintDirty_ && !moved) {
        return paintedSubtree_;
    }
    const auto t = parent * localTransform();
    moved = moved || geometryDirty_ || subtreeChanged_;
    show = show && visible_ && opacity_ > 0;
    const auto rect = intersect(clip, mapped(localBounds(), t));
    const auto nextBounds = show ? rect : LogicalRect{};
    const bool damageSubtree = moved && !covered;
    if (paintDirty_ && !covered && !damageSubtree) {
        root_->addDamage(unite(nextBounds, paintedBounds_));
    }
    auto nextSubtree = nextBounds;
    for (auto& child : children_) {
        nextSubtree = unite(nextSubtree,
            child->collectDamage(t, clip_ ? rect : clip, show, moved, covered || damageSubtree));
    }
    if (damageSubtree) {
        root_->addDamage(unite(nextSubtree, paintedSubtree_));
    }
    paintedBounds_ = nextBounds;
    paintedSubtree_ = nextSubtree;
    return nextSubtree;
}

Result<void> Node::paint(DrawList& out, const PaintContext& context) const {
    if (!visible_ || opacity_ <= 0) {
        return {};
    }
    const auto transform = localTransform();
    const bool transformed = transform != Transform2D{};
    if (transformed) {
        out.emplace_back(PushTransform{transform});
    }
    if (clip_) {
        out.emplace_back(PushClip{localBounds(), clipRadius_});
    }
    if (opacity_ < 1) {
        out.emplace_back(PushOpacity{opacity_});
    }
    if (auto painted = onPaint(out, context); !painted) {
        return painted;
    }
    for (const auto& child : children_) {
        if (auto painted = child->paint(out, context); !painted) {
            return painted;
        }
    }
    if (opacity_ < 1) {
        out.emplace_back(PopOpacity{});
    }
    if (clip_) {
        out.emplace_back(PopClip{});
    }
    if (transformed) {
        out.emplace_back(PopTransform{});
    }
    return {};
}

void Node::clearPaint() {
    if (!subtreePaintDirty_) {
        return;
    }
    dirty_ = DirtyFlags::None;
    subtreePaintDirty_ = paintDirty_ = geometryDirty_ = subtreeChanged_ = false;
    for (auto& child : children_) {
        child->clearPaint();
    }
}

SceneRoot::SceneRoot(std::unique_ptr<Node> node)
    : node_(std::move(node)), generation_(nextGeneration.fetch_add(1, std::memory_order_relaxed)) {
    if (!node_) {
        throw std::invalid_argument("A scene root requires a node");
    }
    node_->bind(this);
}

void SceneRoot::registerNode(Node& node) {
    const auto id = nextId_++;
    nodes_.emplace(id, &node);
    node.id_ = {generation_, id};
}

void SceneRoot::unregisterNode(Node& node) {
    const auto id = node.id();
    if (within(find(hover_), &node)) {
        setHover({});
    }
    if (within(find(capture_), &node) || within(find(press_), &node)) {
        setCapture({}, {});
    }
    if (within(find(focus_), &node)) {
        focus({});
    }
    std::erase_if(animations_, [id](const Animation& animation) { return animation.node == id; });
    nodes_.erase(id.value);
}

Node* SceneRoot::find(NodeId id) const noexcept {
    if (id.generation != generation_) {
        return nullptr;
    }
    const auto it = nodes_.find(id.value);
    return it == nodes_.end() ? nullptr : it->second;
}

void SceneRoot::addDamage(LogicalRect rect) noexcept {
    if (!empty(rect)) {
        pendingDamage_ = pendingDamage_ ? unite(*pendingDamage_, rect) : rect;
    }
}

std::optional<LogicalRect> SceneRoot::damage() const noexcept {
    return pendingDamage_ ? pendingDamage_ : emittedDamage_;
}

void SceneRoot::redraw() noexcept {
    fullDamage_ = true;
    if (size_) {
        addDamage({0, 0, size_->width, size_->height});
    }
}

void SceneRoot::layout(LogicalSize size, Scale scale) {
    size = {nonnegative(size.width), nonnegative(size.height)};
    if (!size_ || size != *size_ || scale.x != scale_.x || scale.y != scale_.y) {
        size_ = size;
        scale_ = scale;
        redraw();
    }
    const LogicalRect area{0, 0, size.width, size.height};
    node_->measure({size, size});
    node_->arrange(area);
    refreshInput();
    node_->collectDamage({}, area, true, false, false);
    if (fullDamage_) {
        pendingDamage_ = empty(area) ? std::nullopt : std::optional{area};
    } else if (pendingDamage_) {
        pendingDamage_ = intersect(*pendingDamage_, area);
    }
}

Result<void> SceneRoot::emit(DrawList& out, GlyphAtlas* atlas, TextureCache* textures) {
    if (!size_ || node_->layoutDirty_) {
        return fail(ErrorCode::CORE_003, "Scene must be laid out before draw emission");
    }
    const auto area = LogicalRect{0, 0, size_->width, size_->height};
    refreshInput();
    node_->collectDamage({}, area, true, false, false);
    const auto start = out.size();
    if (auto painted = node_->paint(out, {scale_, atlas, colors_, textures}); !painted) {
        out.resize(start);
        return painted;
    }
    node_->clearPaint();
    emittedDamage_ = std::exchange(pendingDamage_, {});
    fullDamage_ = false;
    return {};
}

bool SceneRoot::needsFrame() const noexcept {
    return fullDamage_ || node_->dirty() != DirtyFlags::None || !animations_.empty();
}

void SceneRoot::setColorResolver(ColorResolver resolver) {
    colors_ = resolver ? std::move(resolver) : ColorResolver{[](std::string_view) {
        return Color::fromStraight(1, 1, 1, 1);
    }};
    redraw();
}

NodeId SceneRoot::eligible(NodeId id, bool requireFocusable) const noexcept {
    const auto* node = find(id);
    return node && node->interactive() && (!requireFocusable || node->focusable_) ? id : NodeId{};
}

NodeId SceneRoot::focused() const noexcept { return eligible(focus_, true); }
NodeId SceneRoot::hovered() const noexcept { return eligible(hover_); }
NodeId SceneRoot::captured() const noexcept { return eligible(capture_); }

NodeId SceneRoot::hitTest(LogicalPoint point) {
    if (!size_ || !contains({0, 0, size_->width, size_->height}, point)) {
        return {};
    }
    const auto* hit = node_->hitTest(point);
    return hit ? hit->id() : NodeId{};
}

bool SceneRoot::focus(NodeId next) {
    if (next && !eligible(next, true)) {
        return false;
    }
    if (focus_ != next) {
        if (auto* old = find(focus_)) {
            old->invalidate(DirtyFlags::Paint);
        }
        focus_ = next;
        if (auto* node = find(next)) {
            node->invalidate(DirtyFlags::Paint);
        }
    }
    return true;
}

void SceneRoot::setHover(NodeId next) {
    if (hover_ == next) {
        return;
    }
    for (auto* node = find(hover_); node; node = node->parent_) {
        if (!within(find(next), node)) {
            node->invalidate(DirtyFlags::Paint);
        }
    }
    for (auto* node = find(next); node; node = node->parent_) {
        if (!within(find(hover_), node)) {
            node->invalidate(DirtyFlags::Paint);
        }
    }
    hover_ = next;
}

void SceneRoot::setCapture(NodeId hit, NodeId activation) {
    if (press_ != activation) {
        if (auto* node = find(press_)) {
            node->invalidate(DirtyFlags::Paint);
        }
        if (auto* node = find(activation)) {
            node->invalidate(DirtyFlags::Paint);
        }
    }
    capture_ = hit;
    press_ = activation;
}

void SceneRoot::refreshInput() {
    if (!focused()) {
        focus({});
    }
    if (!captured() || (press_ && !eligible(press_))) {
        setCapture({}, {});
    }
    setHover(pointer_ ? hitTest(*pointer_) : NodeId{});
}

bool SceneRoot::traverseFocus(bool backwards) {
    std::vector<NodeId> order;
    const auto visit = [&order](const auto& visitNode, const Node& node) -> void {
        if (!node.visible_ || !node.enabled_ || node.opacity_ <= 0) {
            return;
        }
        if (node.focusable_) {
            order.push_back(node.id());
        }
        for (const auto& child : node.children_) {
            visitNode(visitNode, *child);
        }
    };
    visit(visit, *node_);
    if (order.empty()) {
        return false;
    }
    if (backwards) {
        std::ranges::reverse(order);
    }
    const auto it = std::ranges::find(order, focused());
    return focus(it == order.end() || std::next(it) == order.end() ? order.front() : *std::next(it));
}

NodeId SceneRoot::activationTarget(NodeId id) const noexcept {
    for (auto* node = find(id); node; node = node->parent_) {
        if (node->activatable()) {
            return node->id();
        }
    }
    return {};
}

bool SceneRoot::bubble(NodeId id, const InputEvent& event) {
    while (auto* node = find(eligible(id))) {
        const auto parent = node->parent_ ? node->parent_->id() : NodeId{};
        if (node->onInput(event)) {
            return true;
        }
        id = parent;
    }
    return false;
}

bool SceneRoot::dispatch(const InputEvent& event) {
    const auto previousHover = hovered();
    if (const auto* entered = std::get_if<PointerEnter>(&event)) {
        pointer_ = entered->position;
    } else if (const auto* moved = std::get_if<PointerMotion>(&event)) {
        pointer_ = moved->position;
    } else if (std::holds_alternative<PointerLeave>(event)) {
        pointer_.reset();
    }
    refreshInput();
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
        const auto symbol = static_cast<KeySymbol>(key->keysym);
        if (key->down && (symbol == KeySymbol::Tab || symbol == KeySymbol::ReverseTab) &&
            !key->modifiers.control && !key->modifiers.alt && !key->modifiers.super) {
            return traverseFocus(key->modifiers.shift || symbol == KeySymbol::ReverseTab);
        }
        if (auto* node = find(focused()); node && node->activatable() && key->down &&
            !key->modifiers.control && !key->modifiers.alt && !key->modifiers.super &&
            (symbol == KeySymbol::Enter || symbol == KeySymbol::KeypadEnter || symbol == KeySymbol::Space)) {
            if (!key->repeat) {
                node->activate();
            }
            return true;
        }
        return bubble(focused(), event);
    }
    if (const auto* button = std::get_if<PointerButton>(&event);
        button && button->button == PointerButtonKind::Primary) {
        if (button->down && !captured()) {
            const auto target = hovered();
            for (auto* node = find(target); node; node = node->parent_) {
                if (node->focusable_) {
                    focus(node->id());
                    break;
                }
            }
            setCapture(target, activationTarget(target));
            return bubble(target, event) || static_cast<bool>(target);
        }
        if (!button->down) {
            const auto capturedId = captured();
            const auto activation = press_;
            setCapture({}, {});
            const auto handled = bubble(capturedId ? capturedId : hovered(), event);
            if (activation && activation == activationTarget(hovered())) {
                if (auto* node = find(eligible(activation))) {
                    node->activate();
                    return true;
                }
            }
            return handled || static_cast<bool>(capturedId);
        }
    }
    if (std::holds_alternative<PointerAxis>(event)) {
        return bubble(hovered(), event);
    }
    if (const auto capture = captured()) {
        return bubble(capture, event);
    }
    return bubble(std::holds_alternative<PointerLeave>(event) ? previousHover : hovered(), event);
}

void SceneRoot::sample(const Animation& animation, float progress) {
    auto* node = find(animation.node);
    if (!node) {
        return;
    }
    std::visit([&](const auto& from) {
        using Value = std::decay_t<decltype(from)>;
        const auto to = std::get<Value>(animation.to);
        if constexpr (std::is_same_v<Value, float>) {
            node->setOpacity(mix(from, to, progress));
        } else if constexpr (std::is_same_v<Value, Color>) {
            const auto t = std::clamp(progress, 0.0F, 1.0F);
            node->setColorOverride(Color{mix(from.r, to.r, t), mix(from.g, to.g, t),
                                         mix(from.b, to.b, t), mix(from.a, to.a, t)});
        } else {
            node->setOffset({mix(from.x, to.x, progress), mix(from.y, to.y, progress)});
        }
    }, animation.from);
}

void SceneRoot::update(core::MonoTime now) {
    std::erase_if(animations_, [&](const Animation& animation) {
        const auto value = animation.timeline.sample(now, reducedMotion_);
        sample(animation, value.progress);
        return value.finished;
    });
}

void SceneRoot::setReducedMotion(bool value) {
    reducedMotion_ = value;
    if (value) {
        for (const auto& animation : animations_) {
            sample(animation, 1);
        }
        animations_.clear();
    }
}

void SceneRoot::animate(Animation animation) {
    if (!find(animation.node)) {
        return;
    }
    std::erase_if(animations_, [&](const Animation& existing) {
        return existing.node == animation.node && existing.from.index() == animation.from.index();
    });
    const auto value = animation.timeline.sample(animation.timeline.start, reducedMotion_);
    sample(animation, value.progress);
    if (!value.finished) {
        animations_.push_back(std::move(animation));
    }
}

void SceneRoot::animateOpacity(NodeId id, Timeline timeline, float from, float to) {
    animate({id, timeline, from, to});
}

void SceneRoot::animateColor(NodeId id, Timeline timeline, Color from, Color to) {
    animate({id, timeline, from, to});
}

void SceneRoot::animateOffset(NodeId id, Timeline timeline, LogicalPoint from, LogicalPoint to) {
    animate({id, timeline, from, to});
}

} // namespace jgt::engine
