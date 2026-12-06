#pragma once

#include <jgt/extensions/launcher_provider.hpp>
#include <jgt/platform/compositor.hpp>

namespace jgt::launcher {

class WindowsProvider final : public extensions::LauncherProvider {
public:
    using Focus = std::move_only_function<Result<void>(platform::WindowId)>;

    WindowsProvider(const core::Observable<platform::CompositorSnapshot>& snapshots, Focus focus,
                    core::MonotonicNow now = core::monoNow);
    extensions::ProviderId id() const noexcept override { return "windows"; }
    // Both operations deliver completions synchronously on the snapshot's loop thread.
    Result<extensions::RequestHandle> query(
        extensions::LauncherQuery query, std::stop_token cancellation,
        extensions::Completion<extensions::LauncherResults> completion) override;
    Result<extensions::RequestHandle> activate(
        extensions::LauncherResultId result, extensions::ActionContext context,
        extensions::Completion<extensions::ActionReceipt> completion) override;

private:
    const core::Observable<platform::CompositorSnapshot>& snapshots_;
    Focus focus_;
    core::MonotonicNow now_;
};

} // namespace jgt::launcher
