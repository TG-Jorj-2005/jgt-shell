#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <filesystem>

namespace jgt::ctl {

struct Probe {
    enum class State { Missing, SpawnFailed, TimedOut, OutputLimit, InvalidOutput, Complete };
    State state = State::Missing;
    std::optional<int> exitStatus = {};
    bool software = false;
    std::string eglVersion = {};
    std::string glesVersion = {};
};

Probe runGpuProbe();
std::filesystem::path findTool(std::string_view executable);
Probe runAudioStatus();

} // namespace jgt::ctl
