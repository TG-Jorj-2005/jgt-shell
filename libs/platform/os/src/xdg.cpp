#include <jgt/os/xdg.hpp>

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>

#include <jgt/os/unique_fd.hpp>

namespace jgt::os {
namespace {

namespace fs = std::filesystem;
constexpr auto appDir = "jgt-shell";

fs::path absoluteEnvironmentPath(const char* name) {
    if (const char* value = std::getenv(name); value && value[0] == '/') {
        fs::path path(value);
        while (path.has_relative_path() && !path.has_filename()) {
            path = path.parent_path();
        }
        return path;
    }
    return {};
}

fs::path storagePath(const char* name, const fs::path& home, const char* fallback) {
    auto root = absoluteEnvironmentPath(name);
    if (root.empty() && !home.empty()) {
        root = home / fallback;
    }
    return root.empty() ? root : root / appDir;
}

constexpr int directoryFlags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;

Result<void> checkDirectory(int fd, bool privateMode, ErrorCode code) {
    struct stat status {};
    if (::fstat(fd, &status) < 0) {
        return fail(code, "Could not inspect XDG directory", errno);
    }
    if (status.st_uid != ::geteuid() || (privateMode && (status.st_mode & 07777) != 0700)) {
        return fail(code, "XDG directory ownership or permissions are unsafe");
    }
    return {};
}

} // namespace

Result<XdgPaths> XdgPaths::fromEnvironment() try {
    XdgPaths paths;
    const auto home = absoluteEnvironmentPath("HOME");
    paths.config_ = storagePath("XDG_CONFIG_HOME", home, ".config");
    paths.state_ = storagePath("XDG_STATE_HOME", home, ".local/state");
    paths.cache_ = storagePath("XDG_CACHE_HOME", home, ".cache");
    paths.data_ = storagePath("XDG_DATA_HOME", home, ".local/share");
    if (auto runtime = absoluteEnvironmentPath("XDG_RUNTIME_DIR"); !runtime.empty()) {
        paths.runtime_ = runtime / appDir;
    }
    return paths;
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Could not allocate XDG paths");
}

const fs::path& XdgPaths::path(XdgDir kind) const noexcept {
    switch (kind) {
    case XdgDir::Config: return config_;
    case XdgDir::State: return state_;
    case XdgDir::Cache: return cache_;
    case XdgDir::Runtime: return runtime_;
    case XdgDir::Data: return data_;
    }
    static const fs::path unavailable;
    return unavailable;
}

Result<void> XdgPaths::ensureDir(XdgDir kind) const try {
    const bool runtime = kind == XdgDir::Runtime;
    const auto code = runtime ? ErrorCode::CORE_003 : ErrorCode::CONFIG_002;
    const auto& location = path(kind);
    if (location.empty()) {
        return fail(code, "XDG directory is unavailable");
    }
    const auto root = location.parent_path();
    if (!runtime) {
        std::error_code error;
        fs::create_directories(root, error);
        if (error) {
            return fail(code, "Could not create XDG storage root", error.value());
        }
    }

    // The runtime root must already be private. Storage roots may be symlinks.
    const int flags = runtime ? directoryFlags : directoryFlags & ~O_NOFOLLOW;
    UniqueFd parent(::open(root.c_str(), flags));
    if (!parent) {
        return fail(code, "Could not open XDG root", errno);
    }
    if (runtime) {
        if (auto checked = checkDirectory(parent.get(), true, code); !checked) {
            return checked;
        }
    }
    if (::mkdirat(parent.get(), appDir, 0700) < 0 && errno != EEXIST) {
        return fail(code, "Could not create XDG application directory", errno);
    }
    UniqueFd child(::openat(parent.get(), appDir, directoryFlags));
    if (!child) {
        return fail(code, "Could not open XDG application directory", errno);
    }
    return checkDirectory(child.get(), runtime, code);
} catch (const std::bad_alloc&) {
    return fail(ErrorCode::CORE_003, "Could not allocate XDG directory path");
}

} // namespace jgt::os
