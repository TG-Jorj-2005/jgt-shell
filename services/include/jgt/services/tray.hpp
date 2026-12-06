#pragma once

#include <optional>
#include <string>
#include <vector>

#include <jgt/core/event_loop.hpp>
#include <jgt/core/module.hpp>
#include <jgt/core/observable.hpp>

namespace jgt::services {

struct TrayPixmap {
    std::int32_t width = 0;
    std::int32_t height = 0;
    // Unpremultiplied RGBA bytes, independent of host byte order.
    std::vector<std::uint8_t> rgba;
};

struct TrayTooltip {
    std::string iconName;
    std::vector<TrayPixmap> pixmaps;
    std::string title;
    std::string description;
};

struct TrayMenuNode {
    std::int32_t id = 0;
    std::string label;
    bool enabled = true;
    bool visible = true;
    bool separator = false;
    std::optional<std::int32_t> toggleState;
    std::vector<TrayMenuNode> children;
};

struct TrayMenu {
    std::uint32_t revision = 0;
    // Local generation also changes on refetch, including when a provider reuses a revision.
    std::uint64_t token = 0;
    TrayMenuNode root;
};

struct TrayItem {
    // Opaque identity for this registration and owner.
    std::uint64_t token = 0;
    std::string id;
    std::string category;
    std::string status;
    std::string title;
    std::string iconName;
    std::string attentionIconName;
    std::string iconThemePath;
    std::vector<TrayPixmap> pixmaps;
    std::optional<TrayTooltip> tooltip;
    bool itemIsMenu = false;
    std::string menuPath;
    // Both pixmap arrays are omitted when the decoded-pixel budget is exhausted.
    // Icon names and tooltip text remain available.
    bool pixmapsDegraded = false;
};

enum class TrayRefreshState { Normal, RateLimited };

struct TrayEntry {
    std::shared_ptr<const TrayItem> item;
    std::shared_ptr<const TrayMenu> menu;
    std::optional<ErrorCode> itemError;
    std::optional<ErrorCode> menuError;
    // A rate-limited entry retains its last valid item until a read can run.
    TrayRefreshState refreshState = TrayRefreshState::Normal;
};

struct TrayState {
    core::Availability availability = core::Availability::Unavailable;
    bool embeddedWatcher = false;
    std::vector<TrayEntry> entries;
};

struct TrayOptions {
    bool allowEmbeddedWatcher = false;
    std::optional<std::string> address;
};

enum class TrayGesture { Activate, SecondaryActivate, ContextMenu };
enum class TrayScroll { Horizontal, Vertical };

class TrayService final : public core::Module {
public:
    using Completion = std::move_only_function<void(Result<void>)>;

    explicit TrayService(core::EventLoop&, TrayOptions = {});
    ~TrayService() override;

    core::ModuleDescriptor descriptor() const override;
    Result<void> initialize() override;
    Result<void> activate() override;
    void deactivate() noexcept override;
    void shutdown() noexcept override;
    const core::Observable<core::HealthReport>& health() const noexcept override;
    core::ResourceUsage resources() const noexcept override;
    const core::Observable<TrayState>& state() const noexcept;

    // Use tokens from the current snapshot. One action at a time completes on the owning loop.
    Result<void> invoke(std::uint64_t item, TrayGesture, std::int32_t x, std::int32_t y,
                        core::MonoTime deadline, Completion);
    Result<void> scroll(std::uint64_t item, std::int32_t delta, TrayScroll,
                        core::MonoTime deadline, Completion);
    Result<void> loadMenu(std::uint64_t item, core::MonoTime deadline, Completion);
    Result<void> click(std::uint64_t item, std::uint64_t menu, std::int32_t id,
                       std::uint32_t timestamp, core::MonoTime deadline, Completion);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace jgt::services
