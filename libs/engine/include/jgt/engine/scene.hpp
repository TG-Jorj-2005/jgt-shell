#pragma once

#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include <jgt/engine/animation.hpp>
#include <jgt/engine/text.hpp>

namespace jgt::engine {

struct NodeId {
    std::uint64_t generation = 0;
    std::uint64_t value = 0;
    explicit operator bool() const noexcept { return value != 0; }
    bool operator==(const NodeId&) const = default;
};

enum class DirtyFlags : unsigned { None = 0, Paint = 1, Layout = 2, Children = 4 };
constexpr DirtyFlags operator|(DirtyFlags a, DirtyFlags b) noexcept {
    return static_cast<DirtyFlags>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
constexpr bool hasDirty(DirtyFlags flags, DirtyFlags test) noexcept {
    return (static_cast<unsigned>(flags) & static_cast<unsigned>(test)) != 0;
}

struct Constraints {
    LogicalSize min{};
    LogicalSize max{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
    bool operator==(const Constraints&) const = default;
};

struct PointerEnter { LogicalPoint position; };
struct PointerLeave {};
struct PointerMotion { LogicalPoint position; };
enum class PointerButtonKind { Primary, Secondary, Middle, Other };
struct PointerButton { PointerButtonKind button; bool down; };
struct PointerAxis { LogicalPoint delta; }; // Logical scroll distance.
struct Modifiers { bool shift = false, control = false, alt = false, super = false; };
enum class KeySymbol : std::uint32_t { Tab = 0xff09, ReverseTab = 0xfe20, Enter = 0xff0d,
                                       KeypadEnter = 0xff8d, Space = 0x20 };
struct KeyEvent {
    std::uint32_t keysym = 0;
    std::string utf8;
    Modifiers modifiers;
    bool down = true;
    bool repeat = false;
};
using InputEvent = std::variant<PointerEnter, PointerLeave, PointerMotion, PointerButton, PointerAxis, KeyEvent>;
using ColorResolver = std::function<Color(std::string_view)>;

class TextureCache;

struct PaintContext {
    Scale scale;
    GlyphAtlas* atlas;
    const ColorResolver& resolveColor;
    TextureCache* textures = nullptr;
};

class SceneRoot;

class Node {
public:
    virtual ~Node() = default;
    Node() = default;
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    NodeId id() const noexcept { return id_; }
    Node* parent() const noexcept { return parent_; }
    std::span<const std::unique_ptr<Node>> children() const noexcept { return children_; }
    Node& append(std::unique_ptr<Node>);
    Node& insert(std::size_t index, std::unique_ptr<Node>);
    std::unique_ptr<Node> detach(NodeId);
    std::unique_ptr<Node> detach(Node&);

    DirtyFlags dirty() const noexcept { return dirty_; }
    void invalidate(DirtyFlags);
    void setVisible(bool);
    void setOpacity(float);
    void setClipToBounds(bool, float radius = 0);
    void setTransform(Transform2D);
    void setOffset(LogicalPoint);
    void setEnabled(bool);
    void setFocusable(bool);
    void setSizeLimits(Constraints);
    void setFixedSize(std::optional<LogicalSize>);
    void setFlexGrow(float);
    void setColorOverride(std::optional<Color>);

    bool visible() const noexcept { return visible_; }
    bool enabled() const noexcept { return enabled_; }
    bool focusable() const noexcept { return focusable_; }
    bool hovered() const noexcept;
    bool pressed() const noexcept;
    bool focused() const noexcept;
    float opacity() const noexcept { return opacity_; }
    float flexGrow() const noexcept { return flexGrow_; }
    Constraints sizeLimits() const noexcept;
    LogicalPoint offset() const noexcept { return offset_; }
    std::optional<Color> colorOverride() const noexcept { return colorOverride_; }
    LogicalRect bounds() const noexcept { return bounds_; }

    LogicalSize measure(Constraints);
    void arrange(LogicalRect);

protected:
    virtual LogicalSize onMeasure(Constraints);
    virtual void onArrange(LogicalSize);
    virtual Result<void> onPaint(DrawList&, const PaintContext&) const;
    virtual bool onInput(const InputEvent&) { return false; }
    virtual bool activatable() const noexcept { return false; }
    virtual void activate() {}
    LogicalRect localBounds() const noexcept { return {0, 0, bounds_.width, bounds_.height}; }

private:
    friend class SceneRoot;
    Transform2D localTransform() const noexcept;
    Node* hitTest(LogicalPoint);
    bool interactive() const noexcept;
    void propagate(DirtyFlags);
    void changeSubtree();
    void bind(SceneRoot*);
    LogicalRect collectDamage(Transform2D, LogicalRect clip, bool show, bool moved, bool covered);
    Result<void> paint(DrawList&, const PaintContext&) const;
    void clearPaint();

    SceneRoot* root_ = nullptr;
    NodeId id_{};
    Node* parent_ = nullptr;
    std::vector<std::unique_ptr<Node>> children_;
    DirtyFlags dirty_ = DirtyFlags::Paint | DirtyFlags::Layout;
    bool layoutDirty_ = true;
    bool paintDirty_ = true;
    bool geometryDirty_ = true;
    bool subtreeChanged_ = false;
    bool subtreePaintDirty_ = true;
    bool visible_ = true;
    bool enabled_ = true;
    bool focusable_ = false;
    bool clip_ = false;
    float clipRadius_ = 0;
    float opacity_ = 1;
    float flexGrow_ = 0;
    Transform2D transform_;
    LogicalPoint offset_;
    Constraints limits_;
    std::optional<LogicalSize> fixedSize_;
    std::optional<Color> colorOverride_;
    struct Measurement { Constraints constraints; LogicalSize size; };
    std::array<std::optional<Measurement>, 2> measurements_;
    std::size_t nextMeasurement_ = 0;
    LogicalRect bounds_;
    bool arranged_ = false;
    LogicalRect paintedBounds_;
    LogicalRect paintedSubtree_;
};

class SceneRoot {
public:
    explicit SceneRoot(std::unique_ptr<Node>);
    SceneRoot(const SceneRoot&) = delete;
    SceneRoot& operator=(const SceneRoot&) = delete;

    Node& node() noexcept { return *node_; }
    Node* find(NodeId) const noexcept;
    NodeId hitTest(LogicalPoint);
    bool dispatch(const InputEvent&);
    bool focus(NodeId);
    NodeId focused() const noexcept;
    NodeId hovered() const noexcept;
    NodeId captured() const noexcept;

    void update(core::MonoTime now);
    void layout(LogicalSize, Scale = {});
    // A successful emit consumes dirtiness. Call redraw() if submission fails.
    Result<void> emit(DrawList&, GlyphAtlas* = nullptr, TextureCache* = nullptr);
    bool needsFrame() const noexcept;
    std::optional<LogicalRect> damage() const noexcept;
    void redraw() noexcept;
    void setColorResolver(ColorResolver);
    void setReducedMotion(bool);
    void animateOpacity(NodeId, Timeline, float from, float to);
    void animateColor(NodeId, Timeline, Color from, Color to);
    void animateOffset(NodeId, Timeline, LogicalPoint from, LogicalPoint to);

private:
    friend class Node;
    using AnimatedValue = std::variant<float, Color, LogicalPoint>;
    struct Animation { NodeId node; Timeline timeline; AnimatedValue from, to; };

    void registerNode(Node&);
    void unregisterNode(Node&);
    void addDamage(LogicalRect) noexcept;
    void setHover(NodeId);
    void setCapture(NodeId hit, NodeId activation);
    bool traverseFocus(bool backwards);
    bool bubble(NodeId, const InputEvent&);
    void animate(Animation);
    void sample(const Animation&, float);
    NodeId eligible(NodeId, bool requireFocusable = false) const noexcept;
    NodeId activationTarget(NodeId) const noexcept;
    void refreshInput();

    std::unique_ptr<Node> node_;
    std::unordered_map<std::uint64_t, Node*> nodes_;
    std::uint64_t generation_;
    std::uint64_t nextId_ = 1;
    NodeId focus_{}, hover_{}, capture_{}, press_{};
    std::optional<LogicalPoint> pointer_;
    std::optional<LogicalSize> size_;
    Scale scale_;
    std::optional<LogicalRect> pendingDamage_, emittedDamage_;
    bool fullDamage_ = true;
    bool reducedMotion_ = false;
    std::vector<Animation> animations_;
    ColorResolver colors_ = [](std::string_view) { return Color::fromStraight(1, 1, 1, 1); };
};

} // namespace jgt::engine
