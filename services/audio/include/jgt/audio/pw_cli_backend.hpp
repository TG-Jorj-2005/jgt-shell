#pragma once

#include <jgt/audio/backend.hpp>
#include <jgt/core/event_loop.hpp>

namespace jgt::audio {

struct PwCliOptions {
    std::string pwDump = "/usr/bin/pw-dump";
    std::string wpctl = "/usr/bin/wpctl";
    std::string pwCat = "/usr/bin/pw-cat";
    std::vector<std::string> environment; // Explicit NAME=value child allowlist.
    // Measured from monitor startup or from the first bytes of a subsequent document.
    core::MonoDuration documentTimeout = std::chrono::seconds(2);
    std::function<void(ErrorCode, unsigned, core::RecoveryOutcome)> recovery{};
};

Result<std::unique_ptr<AudioBackend>> makePwCliBackend(core::EventLoop& loop, PwCliOptions options);

} // namespace jgt::audio
