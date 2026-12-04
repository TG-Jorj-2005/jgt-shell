#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <jgt/core/result.hpp>

namespace jgt::theme {

struct Issue {
    std::string pointer;
    ErrorCode code;
    double ratio = 0;
    double threshold = 0;
    bool whiteBackdrop = false;
};

struct Theme {
    std::string id;
    nlohmann::json tokens;
    std::vector<Issue> issues;
    bool valid() const;
};

struct Diff {
    bool paint = false;
    bool layout = false;
    bool motion = false;
};

class ThemeEngine {
public:
    // The optional directory is a local registry of <id-without-user-prefix>.json files.
    explicit ThemeEngine(std::filesystem::path userDirectory = {});
    Theme resolve(std::string_view name) const;
    Result<Diff> switchTheme(std::string_view name);
    const Theme& active() const noexcept { return active_; }

private:
    std::filesystem::path directory_;
    Theme active_;
};

} // namespace jgt::theme
