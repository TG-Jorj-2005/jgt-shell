#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

#include <jgt/core/result.hpp>

namespace jgt::shell {

struct Options {
    std::optional<std::filesystem::path> config;
    std::optional<std::uint64_t> frameLimit;
    bool safeMode = false;
    bool noExtensions = false;
    bool noEffects = false;
    bool stats = false;
    bool inspect = false;
};

Result<void> run(const Options&);

} // namespace jgt::shell
