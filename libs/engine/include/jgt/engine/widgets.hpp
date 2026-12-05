#pragma once

#include <jgt/engine/scene.hpp>
#include <jgt/engine/texture_cache.hpp>

namespace jgt::engine {

struct Insets {
    float left = 0, top = 0, right = 0, bottom = 0;
    bool operator==(const Insets&) const = default;
};

enum class Direction { Row, Column };
enum class MainAlign { Start, Center, End, SpaceBetween };
enum class CrossAlign { Start, Center, End, Stretch };

class Box : public Node {
public:
    explicit Box(Direction direction = Direction::Row) : direction_(direction) {}
    void setDirection(Direction);
    void setPadding(Insets);
    void setSpacing(float);
    void setAlignment(MainAlign, CrossAlign);

protected:
    LogicalSize onMeasure(Constraints) override;
    void onArrange(LogicalSize) override;

private:
    Direction direction_;
    Insets padding_;
    float spacing_ = 0;
    MainAlign main_ = MainAlign::Start;
    CrossAlign cross_ = CrossAlign::Stretch;
};

class Stack : public Node {
public:
    void setPadding(Insets);
    void setAlignment(CrossAlign horizontal, CrossAlign vertical);

protected:
    LogicalSize onMeasure(Constraints) override;
    void onArrange(LogicalSize) override;

private:
    Insets padding_;
    CrossAlign horizontal_ = CrossAlign::Stretch;
    CrossAlign vertical_ = CrossAlign::Stretch;
};

struct PanelStyle {
    Color background;
    Color border;
    float borderWidth = 0;
    float radius = 0;
    bool operator==(const PanelStyle&) const = default;
};

class Container : public Stack {
public:
    void setStyle(PanelStyle);

protected:
    Result<void> onPaint(DrawList&, const PaintContext&) const override;

private:
    PanelStyle style_;
};

struct LabelStyle {
    std::string colorToken = "text";
    std::string family = "sans-serif";
    float size = 14;
    int weight = 400;
    bool multiline = false;
    bool ellipsize = false;
    unsigned maxLines = 0;
    bool operator==(const LabelStyle&) const = default;
};

// The shaper must outlive the label.
class Label : public Node {
public:
    Label(const TextShaper&, std::string text = {}, LabelStyle = {});
    void setText(std::string);
    void setStyle(LabelStyle);

protected:
    LogicalSize onMeasure(Constraints) override;
    void onArrange(LogicalSize) override;
    Result<void> onPaint(DrawList&, const PaintContext&) const override;

private:
    float shapingWidth(float) const;
    Result<ShapedText> shape(float width) const;

    const TextShaper& shaper_;
    std::string text_;
    LabelStyle style_;
    std::optional<float> shapedWidth_;
    Result<ShapedText> shaped_;
};

struct ButtonStyle {
    Color normal = Color::fromStraight(0.20F, 0.20F, 0.20F, 1);
    Color hover = Color::fromStraight(0.28F, 0.28F, 0.28F, 1);
    Color pressed = Color::fromStraight(0.12F, 0.12F, 0.12F, 1);
    Color disabled = Color::fromStraight(0.16F, 0.16F, 0.16F, 1);
    Color focus = Color::fromStraight(1, 1, 1, 1);
    float radius = 5;
    float focusWidth = 2;
    bool operator==(const ButtonStyle&) const = default;
};

class Button : public Box {
public:
    explicit Button(std::function<void()> onActivate = {});
    void setStyle(ButtonStyle);
    void setOnActivate(std::function<void()>);

protected:
    Result<void> onPaint(DrawList&, const PaintContext&) const override;
    bool activatable() const noexcept override { return true; }
    void activate() override;

private:
    ButtonStyle style_;
    std::function<void()> onActivate_;
};

class ImageWidget : public Node {
public:
    explicit ImageWidget(LogicalSize size, std::filesystem::path source = {});
    // Reassigning the same path explicitly reloads its file identity.
    void setSource(std::filesystem::path, os::JobPriority = os::JobPriority::Interactive);
    void setTexture(TextureId);

protected:
    LogicalSize onMeasure(Constraints) override;
    Result<void> onPaint(DrawList&, const PaintContext&) const override;

private:
    TextureId acquire(TextureCache&, LogicalSize, Scale);

    LogicalSize size_;
    std::filesystem::path source_;
    os::JobPriority priority_ = os::JobPriority::Interactive;
    TextureId explicitTexture_;
    TextureCache* cache_ = nullptr;
    std::uint64_t generation_ = 0;
    LogicalSize requestedSize_;
    Scale requestedScale_;
    TextureId loaded_;
    bool attempted_ = false;
    os::RequestHandle request_;
};

class Icon : public ImageWidget {
public:
    explicit Icon(LogicalSize size = {16, 16}, std::filesystem::path source = {})
        : ImageWidget(size, std::move(source)) {}
};

class ScrollView : public Node {
public:
    explicit ScrollView(bool horizontal = false, bool vertical = true);
    void scrollTo(LogicalPoint);
    LogicalPoint scrollOffset() const noexcept { return scroll_; }
    LogicalPoint scrollLimit() const noexcept { return limit_; }

protected:
    LogicalSize onMeasure(Constraints) override;
    void onArrange(LogicalSize) override;
    bool onInput(const InputEvent&) override;

private:
    LogicalSize contentConstraint(LogicalSize) const;
    LogicalPoint clampOffset(LogicalPoint) const;

    bool horizontal_, vertical_;
    LogicalPoint scroll_, limit_;
};

} // namespace jgt::engine
