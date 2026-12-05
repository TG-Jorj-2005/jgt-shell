#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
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

struct ThemeAttributionSummary {
    std::string repo;
    std::string revision;
    std::string licence;
    std::size_t adjustmentCount = 0;
};

struct ThemeInfo {
    std::string id;
    std::string name;
    std::string family;
    std::string variant;
    std::string appearance;
    bool builtin = false;
    ThemeAttributionSummary attribution;
};

class ThemeEngine {
public:
    // The optional directory is a local registry of <id-without-user-prefix>.json files.
    explicit ThemeEngine(std::filesystem::path userDirectory = {});
    Theme resolve(std::string_view name) const;
    // Built-ins and valid user themes in ID order, capped at 256 entries.
    std::vector<ThemeInfo> catalogue() const;
    Result<Diff> switchTheme(std::string_view name);
    // Restore and consume the snapshot saved by the last effective switch.
    Result<Diff> rollback();
    const Theme& active() const noexcept { return active_; }

private:
    std::filesystem::path directory_;
    Theme active_;
    std::optional<Theme> previous_;
};

} // namespace jgt::theme
