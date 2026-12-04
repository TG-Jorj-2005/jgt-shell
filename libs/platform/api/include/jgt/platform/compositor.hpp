#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace jgt::platform {

struct WorkspaceId {
    std::uint64_t value = 0;
    std::uint64_t generation = 0;
    bool operator==(const WorkspaceId&) const = default;
};

struct WindowId {
    std::uint64_t value = 0;
    std::uint64_t generation = 0;
    bool operator==(const WindowId&) const = default;
};

struct OutputInfo {
    std::string name;
    std::optional<std::string> make;
    std::optional<std::string> model;
    std::int32_t logicalX = 0;
    std::int32_t logicalY = 0;
    std::int32_t logicalWidth = 0;
    std::int32_t logicalHeight = 0;
    std::int32_t pixelWidth = 0;
    std::int32_t pixelHeight = 0;
    std::uint32_t refreshMilliHz = 0;
    double scale = 1.0;
};

struct WorkspaceInfo {
    WorkspaceId id;
    std::uint32_t index = 0;
    std::optional<std::string> name;
    std::optional<std::string> outputName;
    bool active = false;
    bool focused = false;
};

struct WindowInfo {
    WindowId id;
    std::optional<WorkspaceId> workspace;
    std::optional<std::string> appId;
    std::optional<std::string> title;
    bool focused = false;
    bool urgent = false;
};

struct CompositorSnapshot {
    std::uint64_t generation = 0;
    std::vector<OutputInfo> outputs;
    std::vector<WorkspaceInfo> workspaces;
    std::vector<WindowInfo> windows;
    std::vector<std::string> keyboardLayouts;
    std::optional<std::size_t> activeKeyboardLayout;
    bool workspacesStale = true;
    bool windowsStale = true;
    bool keyboardLayoutsStale = true;
};

struct FocusWorkspace {
    WorkspaceId workspace;
};
struct FocusWindow {
    WindowId window;
};
struct CloseWindow {
    WindowId window;
};
struct MoveWindowToWorkspace {
    WindowId window;
    WorkspaceId workspace;
};

using CompositorAction = std::variant<FocusWorkspace, FocusWindow, CloseWindow, MoveWindowToWorkspace>;

} // namespace jgt::platform
