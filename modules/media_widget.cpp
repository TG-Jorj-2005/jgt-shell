#include <jgt/desktop/media_widget.hpp>
#include <jgt/desktop/views.hpp>

namespace jgt::desktop {

MediaWidget::MediaWidget(const engine::TextShaper& shaper, const Style& style, ControlSink emit)
    : emit_(std::move(emit)) {
    setSpacing(2);
    setAlignment(engine::MainAlign::Start, engine::CrossAlign::Center);
    state_ = &static_cast<engine::Label&>(append(std::make_unique<engine::Label>(
        shaper, "", style.label("label"))));
    auto button = [&](Control kind, const char* text) -> engine::Button* {
        auto node = std::make_unique<engine::Button>([this, kind] { emit_({kind, owner_}); });
        node->setStyle(style.button());
        node->setPadding({4, 0, 4, 0});
        node->append(std::make_unique<engine::Label>(shaper, text, style.label("label")));
        return &static_cast<engine::Button&>(append(std::move(node)));
    };
    previous_ = button(Control::Previous, "«");
    play_ = button(Control::PlayPause, "▶");
    playLabel_ = &static_cast<engine::Label&>(*play_->children().front());
    next_ = button(Control::Next, "»");
    setVisible(false);
    setFixedSize(engine::LogicalSize{});
}

void MediaWidget::update(const services::MediaState* state) {
    const auto controls = mediaControls(state);
    if (controls.present != visible()) {
        setVisible(controls.present);
        setFixedSize(controls.present ? std::nullopt : std::optional(engine::LogicalSize{}));
    }
    const auto* player = activePlayer(state);
    owner_ = player ? player->owner : "";
    state_->setText(std::string(playbackLabel(controls.playback)));
    playLabel_->setText(controls.playback == services::PlaybackStatus::Playing ? "Ⅱ" : "▶");
    previous_->setEnabled(controls.previous);
    play_->setEnabled(controls.playPause);
    next_->setEnabled(controls.next);
}

} // namespace jgt::desktop
