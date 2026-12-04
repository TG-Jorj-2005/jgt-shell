#pragma once

#include <optional>

namespace jgt::ctl {

struct Probe {
    enum class State { Missing, SpawnFailed, TimedOut, OutputLimit, InvalidOutput, Complete };
    State state = State::Missing;
    std::optional<int> exitStatus = {};
    bool software = false;
};

Probe runGpuProbe();

} // namespace jgt::ctl
