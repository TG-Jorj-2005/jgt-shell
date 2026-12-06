#pragma once

#include <jgt/desktop/control_center.hpp>

namespace jgt::desktop {

class VolumeOsd final : public engine::Container {
public:
    VolumeOsd(const engine::TextShaper&, const Style&);
    void update(const SinkLevel&);

private:
    engine::Label* label_;
};

} // namespace jgt::desktop
