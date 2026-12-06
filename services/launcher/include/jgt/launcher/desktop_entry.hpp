#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <jgt/core/result.hpp>

namespace jgt::launcher {

inline constexpr std::size_t maxDesktopFileBytes = 64 * 1024;
inline constexpr std::size_t maxDesktopValueBytes = 4096;
inline constexpr std::size_t maxDesktopKeys = 512;
// Non-empty items kept from a list value such as Keywords or Actions.
inline constexpr std::size_t maxDesktopListItems = 64;
inline constexpr std::size_t maxDesktopArguments = 256;

struct DesktopEntryEnvironment {
    std::string locale{};
    std::vector<std::string> currentDesktops{};
    // Checks an absolute executable or a name through the supplied PATH. No execution.
    std::function<bool(std::string_view)> tryExec{};
};

struct DesktopAction {
    std::string id;
    std::string name;
    std::string icon;
    std::vector<std::string> argv;
};

struct DesktopEntry {
    std::string name;
    std::string genericName;
    std::string icon;
    std::vector<std::string> keywords;
    std::vector<DesktopAction> actions;
    std::vector<std::string> argv;
    std::string workingDirectory;
    bool terminal = false;
};

// An empty result represents an entry filtered by type, visibility or TryExec.
Result<std::optional<DesktopEntry>> parseDesktopEntry(
    std::string_view text, const DesktopEntryEnvironment& environment,
    std::string_view location = {});

// Approximate bytes an indexed entry retains, for aggregate index budgets.
std::size_t desktopEntryFootprint(const DesktopEntry& entry) noexcept;

} // namespace jgt::launcher
