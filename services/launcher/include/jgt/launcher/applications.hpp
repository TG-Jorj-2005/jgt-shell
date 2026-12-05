#pragma once

#include <filesystem>
#include <span>

#include <jgt/extensions/launcher_provider.hpp>
#include <jgt/launcher/desktop_entry.hpp>

namespace jgt::launcher {

struct ApplicationScanOptions {
    // Absolute XDG and HOME paths are interpreted relative to this root.
    std::filesystem::path filesystemRoot = "/";
    std::filesystem::path home{};
    std::filesystem::path dataHome{};
    std::string dataDirs{};
    DesktopEntryEnvironment desktop{};
};

struct IndexedApplication {
    std::string id;
    DesktopEntry entry;
};

class ApplicationIndex {
public:
    std::span<const IndexedApplication> entries() const noexcept { return entries_; }
    const IndexedApplication* find(std::string_view id) const noexcept;

private:
    friend Result<ApplicationIndex> scanApplications(const ApplicationScanOptions&);
    std::vector<IndexedApplication> entries_;
};

// Read-only scan with no process environment lookups. Symlinks resolve inside
// filesystemRoot using Linux openat2. Run on a worker, then publish the resulting
// snapshot on the provider's thread.
Result<ApplicationIndex> scanApplications(const ApplicationScanOptions& options);

struct ApplicationLaunch {
    std::vector<std::string> argv;
    std::string workingDirectory;
    bool terminal;
};

class ApplicationLauncher {
public:
    virtual ~ApplicationLauncher() = default;
    // The host resolves the executable or terminal and sanitizes the child environment,
    // including stripping __EGL_VENDOR_LIBRARY_FILENAMES.
    virtual Result<void> launch(ApplicationLaunch request, core::MonoTime deadline) noexcept = 0;
};

class ApplicationsProvider final : public extensions::LauncherProvider {
public:
    explicit ApplicationsProvider(ApplicationLauncher& launcher,
                                  core::MonotonicNow now = core::monoNow);
    // Publish a completed scan on the same thread as query and activate.
    void rescan(ApplicationIndex index) noexcept;
    extensions::ProviderId id() const noexcept override { return "applications"; }
    // query() and activate() deliver completions synchronously on the caller's
    // thread before returning. Search folds ASCII case only.
    Result<extensions::RequestHandle> query(
        extensions::LauncherQuery query, std::stop_token cancellation,
        extensions::Completion<extensions::LauncherResults> completion) override;
    Result<extensions::RequestHandle> activate(
        extensions::LauncherResultId result, extensions::ActionContext context,
        extensions::Completion<extensions::ActionReceipt> completion) override;

private:
    ApplicationLauncher& launcher_;
    core::MonotonicNow now_;
    ApplicationIndex index_;
    std::uint64_t generation_ = 0;
};

} // namespace jgt::launcher
