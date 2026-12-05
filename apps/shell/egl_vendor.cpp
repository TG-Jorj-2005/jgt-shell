#include "egl_vendor.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <sys/sysmacros.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::shell {
namespace {

namespace fs = std::filesystem;
using config::EglVendor;
using namespace std::literals;

constexpr auto vendorFile = "__EGL_VENDOR_LIBRARY_FILENAMES";
constexpr std::array overrideVariables{vendorFile, "__EGL_VENDOR_LIBRARY_DIRS",
    "__NV_PRIME_RENDER_OFFLOAD", "DRI_PRIME"};
constexpr std::array mesaDrivers{"i915"sv, "xe"sv, "amdgpu"sv, "radeon"sv, "nouveau"sv,
    "virtio_gpu"sv, "vmwgfx"sv, "msm"sv, "panfrost"sv, "v3d"sv, "vc4"sv, "etnaviv"sv,
    "lima"sv, "asahi"sv, "panthor"sv};

bool hasUserOverride() noexcept {
    return std::ranges::any_of(overrideVariables, [](const char* name) { return std::getenv(name); });
}

std::string kernelDriver(const fs::path& sysfs, std::optional<dev_t> device) {
    if (!device) {
        return "unknown";
    }
    const auto id = std::to_string(major(*device)) + ':' + std::to_string(minor(*device));
    std::error_code error;
    auto driver = fs::read_symlink(sysfs / "dev/char" / id / "device/driver", error).filename().string();
    if (error || driver.empty() || driver.size() > 64 ||
        driver.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != driver.npos) {
        return "unknown";
    }
    return driver;
}

bool mesaManifest(const fs::path& path) {
    if (path.extension() != ".json" || path.native().find(':') != std::string::npos) {
        return false;
    }
    std::error_code error;
    const auto file = fs::canonical(path, error);
    if (error) {
        return false;
    }
    const auto bytes = os::readFileBounded(file, 8192);
    const auto json = bytes ? core::detail::BoundedJson::parse(*bytes, 4) : std::nullopt;
    if (!json || !json->is_object()) {
        return false;
    }
    const auto version = json->find("file_format_version");
    if (version == json->end() || *version != "1.0.0") {
        return false;
    }
    const auto icd = json->find("ICD");
    if (icd == json->end() || !icd->is_object()) {
        return false;
    }
    const auto library = icd->find("library_path");
    if (library == icd->end() || !library->is_string()) {
        return false;
    }
    const auto& name = library->get_ref<const std::string&>();
    const fs::path ldPath(name);
    return name == "libEGL_mesa.so.0" ||
        (name.find('\0') == name.npos && ldPath.is_absolute() && ldPath.filename() == "libEGL_mesa.so.0");
}

fs::path findMesaManifest(std::span<const fs::path> directories) {
    for (const auto& directory : directories) {
        std::error_code error;
        fs::path selected;
        for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
            const auto& path = it->path();
            if ((selected.empty() || path < selected) && mesaManifest(path)) {
                selected = path;
            }
        }
        if (!selected.empty()) {
            return selected;
        }
    }
    return {};
}

} // namespace

std::string_view vendorPolicyName(EglVendor policy) noexcept {
    switch (policy) {
    case EglVendor::Auto: return "auto";
    case EglVendor::System: return "system";
    case EglVendor::Mesa: return "mesa";
    }
    return "system";
}

EglVendorSelection selectEglVendor(EglVendor policy, std::optional<dev_t> mainDevice) {
    const std::array directories{fs::path("/etc/glvnd/egl_vendor.d"),
        fs::path(JGT_GLVND_DATA_DIR) / "glvnd/egl_vendor.d"};
    return selectEglVendor(policy, mainDevice, "/sys", directories);
}

EglVendorSelection selectEglVendor(EglVendor policy, std::optional<dev_t> mainDevice, const fs::path& sysfs,
                                   std::span<const fs::path> vendorDirectories) {
    EglVendorSelection result;
    result.driver = kernelDriver(sysfs, mainDevice);
    if (policy == EglVendor::System) {
        result.reason = "system-policy";
    } else if (hasUserOverride()) {
        result.reason = "user-environment";
    } else if (!mainDevice) {
        result.reason = "feedback-unavailable";
    } else if (result.driver == "unknown") {
        result.reason = "driver-unknown";
    } else if (result.driver == "nvidia" || result.driver == "nvidia-drm" || result.driver == "nvidia_drm") {
        result.reason = "nvidia-driver";
    } else if (policy == EglVendor::Auto && std::ranges::find(mesaDrivers, result.driver) == mesaDrivers.end()) {
        result.reason = "driver-not-allowlisted";
    } else {
        result.mesaJson = findMesaManifest(vendorDirectories);
        result.reason = result.mesaJson.empty() ? "mesa-manifest-unavailable" :
            policy == EglVendor::Auto ? "mesa-driver" : "mesa-policy";
    }
    return result;
}

} // namespace jgt::shell
