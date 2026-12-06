#pragma once

#include <optional>
#include <chrono>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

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

struct CommandOutput {
    Probe::State state = Probe::State::Missing;
    std::optional<int> exitStatus = {};
    std::string bytes = {};
};

// Capture stdout with a minimal environment, a 64 KiB cap and a wall-clock deadline.
CommandOutput captureDiagnostic(const std::filesystem::path& path, std::span<std::string> arguments,
                                std::chrono::seconds timeout);

} // namespace jgt::ctl
