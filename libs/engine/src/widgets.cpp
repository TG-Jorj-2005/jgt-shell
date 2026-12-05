#include <jgt/engine/widgets.hpp>

#include <algorithm>
#include <cmath>

namespace jgt::engine {
namespace {

float positive(float value) {
    return std::isfinite(value) ? std::max(0.0F, value) : 0;
}

Insets normalized(Insets p) {
    return {positive(p.left), positive(p.top), positive(p.right), positive(p.bottom)};
}

LogicalSize inset(LogicalSize size, Insets p) {
    return {std::max(0.0F, size.width - p.left - p.right),
            std::max(0.0F, size.height - p.top - p.bottom)};
}

LogicalSize padded(LogicalSize size, Insets p) {
    return {size.width + p.left + p.right, size.height + p.top + p.bottom};
}

float mainAxis(LogicalSize size, Direction direction) {
    return direction == Direction::Row ? size.width : size.height;
}

float crossAxis(LogicalSize size, Direction direction) {
    return direction == Direction::Row ? size.height : size.width;
}

LogicalSize axes(float main, float cross, Direction direction) {
    return direction == Direction::Row ? LogicalSize{main, cross} : LogicalSize{cross, main};
}

float minWithin(float min, float available) {
    return std::min(min, available);
}

float alignedSize(float natural, float min, float max, float available, CrossAlign align) {
    return align == CrossAlign::Stretch
        ? std::clamp(available, minWithin(min, available), max)
        : std::min(available, natural);
}

float alignOffset(float slack, CrossAlign align) {
    if (align == CrossAlign::Center) {
        return slack / 2;
    }
    return align == CrossAlign::End ? slack : 0;
}

struct BoxItem {
    Node* node;
    float length;
    float minimum;
    float maximum;
    float weight;
    float cross;
};

void distribute(std::vector<BoxItem>& items, float remaining, bool grow) {
    // When an item reaches its limit, recompute shares with the remaining items.
    while (remaining > 0.001F) {
        const auto room = [grow](const BoxItem& item) {
            return grow ? item.maximum - item.length : item.length - item.minimum;
        };
        double weights = 0;
        for (const auto& item : items) {
            if (room(item) > 0.001F) {
                weights += grow ? item.weight : room(item);
            }
        }
        if (weights == 0) {
            break;
        }
        float used = 0;
        bool saturated = false;
        for (auto& item : items) {
            const auto space = room(item);
            if (space <= 0.001F || (grow && item.weight == 0)) {
                continue;
            }
            const auto weight = grow ? item.weight : space;
            const auto share = static_cast<float>(remaining * (weight / weights));
            const auto delta = std::min(space, share);
            item.length += grow ? delta : -delta;
            used += delta;
            saturated |= share > space;
        }
        if (!saturated || used <= 0.001F) {
            break;
        }
        remaining -= used;
    }
}

void panel(DrawList& out, LogicalRect rect, PanelStyle style) {
    if (style.background.a == 0 && (style.borderWidth == 0 || style.border.a == 0)) {
        return;
    }
    if (style.radius == 0 && style.borderWidth == 0) {
        out.emplace_back(FillRect{rect, style.background});
    } else {
        const auto r = style.radius;
        out.emplace_back(RoundedRect{rect, {r, r, r, r}, style.background, style.borderWidth, style.border});
    }
}

} // namespace

void Box::setDirection(Direction value) {
    if (direction_ != value) {
        direction_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Box::setPadding(Insets value) {
    value = normalized(value);
    if (padding_ != value) {
        padding_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Box::setSpacing(float value) {
    value = positive(value);
    if (spacing_ != value) {
        spacing_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Box::setAlignment(MainAlign main, CrossAlign cross) {
    if (main_ != main || cross_ != cross) {
        main_ = main;
        cross_ = cross;
        invalidate(DirtyFlags::Layout);
    }
}

LogicalSize Box::onMeasure(Constraints constraints) {
    const auto available = inset(constraints.max, padding_);
    float main = 0, cross = 0;
    for (const auto& child : children()) {
        const auto desired = child->measure({{}, available});
        main += mainAxis(desired, direction_);
        cross = std::max(cross, crossAxis(desired, direction_));
    }
    if (!children().empty()) {
        main += spacing_ * static_cast<float>(children().size() - 1);
    }
    return padded(axes(main, cross, direction_), padding_);
}

void Box::onArrange(LogicalSize size) {
    const auto available = inset(size, padding_);
    const auto mainSize = mainAxis(available, direction_);
    const auto crossSize = crossAxis(available, direction_);
    const auto count = children().size();
    if (count == 0) {
        return;
    }
    const auto gaps = static_cast<float>(count - 1);
    const auto placeable = std::max(0.0F, mainSize - spacing_ * gaps);
    std::vector<BoxItem> items;
    items.reserve(count);
    float desiredTotal = 0;
    for (const auto& child : children()) {
        const auto limits = child->sizeLimits();
        const auto desired = child->measure({{}, available});
        const auto length = mainAxis(desired, direction_);
        items.push_back({child.get(), length, std::min(mainAxis(limits.min, direction_), length),
                         mainAxis(limits.max, direction_), child->flexGrow(), crossAxis(desired, direction_)});
        desiredTotal += length;
    }
    distribute(items, std::abs(placeable - desiredTotal), placeable > desiredTotal);
    float used = 0;
    for (auto& item : items) {
        used += item.length;
        // A row's allocated width can change its text wrapping and preferred height.
        if (direction_ == Direction::Row && cross_ != CrossAlign::Stretch) {
            item.cross = item.node->measure({{}, {item.length, crossSize}}).height;
        }
    }
    const auto slack = std::max(0.0F, placeable - used);
    const auto gap = spacing_ + ((main_ == MainAlign::SpaceBetween && count > 1) ? slack / gaps : 0);
    float position = main_ == MainAlign::Center ? slack / 2 : (main_ == MainAlign::End ? slack : 0);
    for (const auto& item : items) {
        const auto limits = item.node->sizeLimits();
        const auto cross = alignedSize(item.cross, crossAxis(limits.min, direction_),
                                       crossAxis(limits.max, direction_), crossSize, cross_);
        const auto crossPos = alignOffset(crossSize - cross, cross_);
        const auto point = axes(position, crossPos, direction_);
        const auto assigned = axes(item.length, cross, direction_);
        item.node->arrange({padding_.left + point.width, padding_.top + point.height,
                            assigned.width, assigned.height});
        position += item.length + gap;
    }
}

void Stack::setPadding(Insets value) {
    value = normalized(value);
    if (padding_ != value) {
        padding_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

void Stack::setAlignment(CrossAlign horizontal, CrossAlign vertical) {
    if (horizontal_ != horizontal || vertical_ != vertical) {
        horizontal_ = horizontal;
        vertical_ = vertical;
        invalidate(DirtyFlags::Layout);
    }
}

LogicalSize Stack::onMeasure(Constraints constraints) {
    return padded(Node::onMeasure({{}, inset(constraints.max, padding_)}), padding_);
}

void Stack::onArrange(LogicalSize size) {
    const auto available = inset(size, padding_);
    for (const auto& child : children()) {
        const auto measured = child->measure({{}, available});
        const auto limits = child->sizeLimits();
        const auto w = alignedSize(measured.width, limits.min.width, limits.max.width, available.width, horizontal_);
        const auto h = alignedSize(measured.height, limits.min.height, limits.max.height, available.height, vertical_);
        child->arrange({padding_.left + alignOffset(available.width - w, horizontal_),
                        padding_.top + alignOffset(available.height - h, vertical_), w, h});
    }
}

void Container::setStyle(PanelStyle style) {
    style.radius = positive(style.radius);
    style.borderWidth = positive(style.borderWidth);
    if (style_ != style) {
        style_ = style;
        invalidate(DirtyFlags::Paint);
    }
}

Result<void> Container::onPaint(DrawList& out, const PaintContext&) const {
    auto style = style_;
    style.background = colorOverride().value_or(style.background);
    panel(out, localBounds(), style);
    return {};
}

Label::Label(const TextShaper& shaper, std::string text, LabelStyle style)
    : shaper_(shaper), text_(std::move(text)), style_(std::move(style)) {
    setClipToBounds(true);
}

void Label::setText(std::string text) {
    if (text_ != text) {
        text_ = std::move(text);
        shapedWidth_.reset();
        invalidate(DirtyFlags::Layout);
    }
}

void Label::setStyle(LabelStyle style) {
    if (style_ == style) {
        return;
    }
    const bool metricsChanged = style.family != style_.family || style.size != style_.size ||
        style.weight != style_.weight || style.multiline != style_.multiline ||
        style.ellipsize != style_.ellipsize || style.maxLines != style_.maxLines;
    style_ = std::move(style);
    if (metricsChanged) {
        shapedWidth_.reset();
        invalidate(DirtyFlags::Layout);
    } else {
        invalidate(DirtyFlags::Paint);
    }
}

float Label::shapingWidth(float width) const {
    return style_.multiline || style_.ellipsize ? width : std::numeric_limits<float>::infinity();
}

Result<ShapedText> Label::shape(float width) const {
    return shaper_.shape({text_, style_.family, style_.size, style_.weight, width,
                          style_.multiline, style_.ellipsize, style_.maxLines});
}

LogicalSize Label::onMeasure(Constraints constraints) {
    const auto width = shapingWidth(constraints.max.width);
    if (shapedWidth_ == width) {
        return shaped_ ? shaped_->size : LogicalSize{};
    }
    const auto measured = shape(width);
    return measured ? measured->size : LogicalSize{};
}

void Label::onArrange(LogicalSize size) {
    const auto width = shapingWidth(size.width);
    if (shapedWidth_ != width) {
        shaped_ = shape(width);
        shapedWidth_ = width;
    }
}

Result<void> Label::onPaint(DrawList& out, const PaintContext& context) const {
    if (!shaped_) {
        return std::unexpected(shaped_.error());
    }
    if (shaped_.value().glyphs.empty() || bounds().width == 0 || bounds().height == 0) {
        return {};
    }
    if (!context.atlas) {
        return fail(ErrorCode::CORE_003, "Painting a label requires a glyph atlas");
    }
    const auto override = colorOverride();
    const auto color = override ? *override : context.resolveColor(style_.colorToken);
    return context.atlas->emit(*shaped_, context.scale, {}, color, out);
}

Button::Button(std::function<void()> callback) : onActivate_(std::move(callback)) {
    setFocusable(true);
    setPadding({8, 4, 8, 4});
    setSpacing(4);
    setAlignment(MainAlign::Center, CrossAlign::Center);
}

void Button::setStyle(ButtonStyle style) {
    style.radius = positive(style.radius);
    style.focusWidth = positive(style.focusWidth);
    if (style_ != style) {
        style_ = style;
        invalidate(DirtyFlags::Paint);
    }
}

void Button::setOnActivate(std::function<void()> callback) {
    onActivate_ = std::move(callback);
}

void Button::activate() {
    // A callback may detach or destroy the button.
    const auto callback = onActivate_;
    if (callback) {
        callback();
    }
}

Result<void> Button::onPaint(DrawList& out, const PaintContext&) const {
    auto background = style_.normal;
    if (!enabled()) {
        background = style_.disabled;
    } else if (hovered()) {
        background = pressed() ? style_.pressed : style_.hover;
    }
    panel(out, localBounds(), {colorOverride().value_or(background), style_.focus,
                               focused() ? style_.focusWidth : 0, style_.radius});
    return {};
}

ImageWidget::ImageWidget(LogicalSize size, std::filesystem::path source)
    : size_(size), source_(std::move(source)) {}

void ImageWidget::setSource(std::filesystem::path source, os::JobPriority priority) {
    request_.cancel();
    source_ = std::move(source);
    priority_ = priority;
    explicitTexture_ = {};
    loaded_ = {};
    attempted_ = false;
    invalidate(DirtyFlags::Paint);
}

void ImageWidget::setTexture(TextureId value) {
    if (explicitTexture_ != value || !source_.empty()) {
        setSource({});
        explicitTexture_ = value;
    }
}

LogicalSize ImageWidget::onMeasure(Constraints) {
    return size_;
}

TextureId ImageWidget::acquire(TextureCache& cache, LogicalSize target, Scale scale) {
    if (cache_ != &cache || generation_ != cache.generation() || requestedSize_ != target ||
        requestedScale_.x != scale.x || requestedScale_.y != scale.y) {
        request_.cancel();
        cache_ = &cache;
        generation_ = cache.generation();
        requestedSize_ = target;
        requestedScale_ = scale;
        loaded_ = {};
        attempted_ = false;
    }
    if (loaded_.value) {
        if (cache.pinForFrame(loaded_)) {
            return loaded_;
        }
        loaded_ = {};
        attempted_ = false;
    }
    if (!attempted_ && target.width > 0 && target.height > 0) {
        attempted_ = true;
        auto requested = cache.request({source_, target, scale, priority_}, [this](Result<TextureId> result) {
            if (result) {
                loaded_ = *result;
                invalidate(DirtyFlags::Paint);
            }
        });
        if (requested) {
            request_ = std::move(*requested);
        }
    }
    return {};
}

Result<void> ImageWidget::onPaint(DrawList& out, const PaintContext& context) const {
    auto texture = explicitTexture_;
    if (!source_.empty() && context.textures) {
        const auto bounds = localBounds();
        // SceneRoot paints a mutable node tree. Requests and their invalidations belong to it.
        texture = const_cast<ImageWidget&>(*this).acquire(*context.textures, {bounds.width, bounds.height},
                                                         context.scale);
    }
    if (texture.value) {
        out.emplace_back(Image{texture, {0, 0, 1, 1}, localBounds(), 1});
    }
    return {};
}

ScrollView::ScrollView(bool horizontal, bool vertical) : horizontal_(horizontal), vertical_(vertical) {
    setClipToBounds(true);
}

LogicalSize ScrollView::contentConstraint(LogicalSize size) const {
    const auto unbounded = std::numeric_limits<float>::infinity();
    return {horizontal_ ? unbounded : size.width, vertical_ ? unbounded : size.height};
}

LogicalPoint ScrollView::clampOffset(LogicalPoint value) const {
    const auto bounded = [](float offset, float limit) {
        return std::isnan(offset) ? 0.0F : std::clamp(offset, 0.0F, limit);
    };
    return {bounded(value.x, limit_.x), bounded(value.y, limit_.y)};
}

void ScrollView::scrollTo(LogicalPoint value) {
    value = clampOffset(value);
    if (scroll_ != value) {
        scroll_ = value;
        invalidate(DirtyFlags::Layout);
    }
}

LogicalSize ScrollView::onMeasure(Constraints constraints) {
    return Node::onMeasure({{}, contentConstraint(constraints.max)});
}

void ScrollView::onArrange(LogicalSize size) {
    const auto constraint = contentConstraint(size);
    const auto content = Node::onMeasure({{}, constraint});
    limit_ = {horizontal_ ? std::max(0.0F, content.width - size.width) : 0,
              vertical_ ? std::max(0.0F, content.height - size.height) : 0};
    scroll_ = clampOffset(scroll_);
    for (const auto& child : children()) {
        const auto desired = child->measure({{}, constraint});
        child->arrange({-scroll_.x, -scroll_.y, desired.width, desired.height});
    }
}

bool ScrollView::onInput(const InputEvent& event) {
    if (const auto* axis = std::get_if<PointerAxis>(&event)) {
        const auto previous = scroll_;
        scrollTo({scroll_.x + axis->delta.x, scroll_.y + axis->delta.y});
        return previous != scroll_;
    }
    return false;
}

} // namespace jgt::engine
