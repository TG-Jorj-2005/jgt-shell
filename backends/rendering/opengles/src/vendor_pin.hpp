#pragma once

#include <cstdlib>

#include <jgt/gles/renderer.hpp>

namespace jgt::gles::detail {

// EGL vendor discovery reads the process environment. Keep the override local
// to initial display discovery and initialization on the loop thread.
class VendorPin {
public:
    explicit VendorPin(const std::filesystem::path& file) noexcept {
        if (file.empty()) {
            return;
        }
        if (std::getenv(variable)) {
            result = VendorPinResult::UserOverride;
        } else if (::setenv(variable, file.c_str(), 0) != 0) {
            result = VendorPinResult::EnvironmentUpdateFailed;
        } else {
            result = VendorPinResult::Applied;
            owned_ = true;
        }
    }

    VendorPin(const VendorPin&) = delete;
    VendorPin& operator=(const VendorPin&) = delete;
    ~VendorPin() { clear(); }

    void clear() noexcept {
        if (owned_) {
            ::unsetenv(variable);
            owned_ = false;
        }
    }

    VendorPinResult result = VendorPinResult::NotRequested;

private:
    static constexpr auto variable = "__EGL_VENDOR_LIBRARY_FILENAMES";
    bool owned_ = false;
};

} // namespace jgt::gles::detail
