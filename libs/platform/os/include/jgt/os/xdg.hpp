#pragma once

#include <filesystem>

#include <jgt/core/result.hpp>

namespace jgt::os {

enum class XdgDir { Config, State, Cache, Runtime, Data };

class XdgPaths {
public:
    // Resolves environment variables without creating directories.
    static Result<XdgPaths> fromEnvironment();

    // Empty if neither an absolute XDG root nor its applicable fallback exists.
    const std::filesystem::path& path(XdgDir kind) const noexcept;
    Result<void> ensureDir(XdgDir kind) const;

private:
    std::filesystem::path config_;
    std::filesystem::path state_;
    std::filesystem::path cache_;
    std::filesystem::path runtime_;
    std::filesystem::path data_;
};

} // namespace jgt::os
