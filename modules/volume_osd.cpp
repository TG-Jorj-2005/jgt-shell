#include <jgt/desktop/volume_osd.hpp>
#include <jgt/desktop/views.hpp>

namespace jgt::desktop {

VolumeOsd::VolumeOsd(const engine::TextShaper& shaper, const Style& style) {
    setStyle(style.panel());
    setAlignment(engine::CrossAlign::Center, engine::CrossAlign::Center);
    auto label = std::make_unique<engine::Label>(shaper, "", style.label("body"));
    label_ = label.get();
    append(std::move(label));
}

void VolumeOsd::update(const SinkLevel& level) {
    label_->setText("Volume · " + volumeLabel(level));
}

} // namespace jgt::desktop
