#pragma once

#include <jgt/desktop/control_center.hpp>

namespace jgt::desktop {

class MediaWidget final : public engine::Box {
public:
    MediaWidget(const engine::TextShaper&, const Style&, ControlSink);
    void update(const services::MediaState*);

private:
    ControlSink emit_;
    std::string owner_;
    engine::Label* state_;
    engine::Label* playLabel_;
    engine::Button* previous_;
    engine::Button* play_;
    engine::Button* next_;
};

} // namespace jgt::desktop
