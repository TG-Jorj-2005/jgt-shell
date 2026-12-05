#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <sys/types.h>

#include <jgt/config/config.hpp>

namespace jgt::shell {

struct EglVendorSelection {
    std::string driver = "unknown";
    std::string_view reason = "pending";
    std::filesystem::path mesaJson;

    std::string_view vendor() const noexcept { return mesaJson.empty() ? "system" : "mesa"; }
};

std::string_view vendorPolicyName(config::EglVendor policy) noexcept;
EglVendorSelection selectEglVendor(config::EglVendor policy, std::optional<dev_t> mainDevice);
EglVendorSelection selectEglVendor(config::EglVendor policy, std::optional<dev_t> mainDevice,
                                   const std::filesystem::path& sysfs,
                                   std::span<const std::filesystem::path> vendorDirectories);

} // namespace jgt::shell
