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
    std::optional<std::string> serial; // Hardware identifier. Keep out of diagnostics and status.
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
    bool fullscreen = false;
};

enum class CastKind { PipeWire, WlrScreencopy, Unknown };
// Nothing, an output name, or a generation-scoped window ID.
using CastTarget = std::variant<std::monostate, std::string, WindowId>;

struct CastInfo {
    std::uint64_t streamId = 0;
    std::uint64_t sessionId = 0;
    CastKind kind = CastKind::Unknown;
    CastTarget target;
    bool dynamicTarget = false;
    bool active = false;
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
    bool overviewOpen = false;
    bool overviewStale = true;
    std::vector<CastInfo> casts;
    bool castsStale = true;
    std::optional<std::string> focusedOutput;
};

enum class CompositorActionKind {
    FocusWorkspace, FocusWindow, CloseWindow, MoveWindowToWorkspace,
    ToggleOverview, SwitchKeyboardLayout, FocusWorkspaceRelative, FocusOutput,
};

struct FocusWorkspace {
    static constexpr auto kind = CompositorActionKind::FocusWorkspace;
    WorkspaceId workspace;
};
struct FocusWindow {
    static constexpr auto kind = CompositorActionKind::FocusWindow;
    WindowId window;
};
struct CloseWindow {
    static constexpr auto kind = CompositorActionKind::CloseWindow;
    WindowId window;
};
struct MoveWindowToWorkspace {
    static constexpr auto kind = CompositorActionKind::MoveWindowToWorkspace;
    WindowId window;
    WorkspaceId workspace;
};
struct ToggleOverview {
    static constexpr auto kind = CompositorActionKind::ToggleOverview;
};
struct SwitchKeyboardLayout {
    static constexpr auto kind = CompositorActionKind::SwitchKeyboardLayout;
    struct Next {};
    struct Prev {};
    struct Index { std::uint8_t value; };
    std::variant<Next, Prev, Index> target;
};
struct FocusWorkspaceRelative {
    static constexpr auto kind = CompositorActionKind::FocusWorkspaceRelative;
    enum class Direction { Up, Down };
    Direction direction;
};
struct FocusOutput {
    static constexpr auto kind = CompositorActionKind::FocusOutput;
    std::string name;
};

using CompositorAction = std::variant<FocusWorkspace, FocusWindow, CloseWindow, MoveWindowToWorkspace,
    ToggleOverview, SwitchKeyboardLayout, FocusWorkspaceRelative, FocusOutput>;

} // namespace jgt::platform
