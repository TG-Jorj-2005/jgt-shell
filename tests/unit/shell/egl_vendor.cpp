#include "egl_vendor.hpp"

#include <array>
#include <cstdlib>
#include <fstream>
#include <sys/sysmacros.h>

#include <catch2/catch_test_macros.hpp>

#include "../os/test_directory.hpp"

namespace {
using namespace jgt::shell;
using jgt::config::EglVendor;
namespace fs = std::filesystem;

constexpr auto vendorFile = "__EGL_VENDOR_LIBRARY_FILENAMES";
constexpr auto vendorDirs = "__EGL_VENDOR_LIBRARY_DIRS";
constexpr auto nvPrime = "__NV_PRIME_RENDER_OFFLOAD";
constexpr auto driPrime = "DRI_PRIME";

struct Fixture {
    jgt::test::EnvironmentVariable fileEnv{vendorFile}, dirEnv{vendorDirs}, nvEnv{nvPrime}, driEnv{driPrime};
    jgt::test::TempDirectory temp;
    std::array<fs::path, 2> directories{temp.path / "etc", temp.path / "share"};
    fs::path manifest = directories[1] / "90_mesa.json";
    dev_t device = makedev(226, 128);

    Fixture() {
        fileEnv.unset();
        dirEnv.unset();
        nvEnv.unset();
        driEnv.unset();
        fs::create_directories(manifest.parent_path());
        std::ofstream(manifest) << R"({"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}})";
    }

    void driver(std::string_view name) {
        const auto link = temp.path / "dev/char/226:128/device/driver";
        fs::create_directories(link.parent_path());
        fs::remove(link);
        fs::create_symlink(fs::path("../../../drivers") / name, link);
    }

    EglVendorSelection select(EglVendor policy) const {
        return selectEglVendor(policy, device, temp.path, directories);
    }
};

} // namespace

TEST_CASE("EGL selection guards the Mesa policy using the compositor device", "[unit][egl-vendor]") {
    Fixture fixture;
    CHECK(fixture.select(EglVendor::Auto).reason == "driver-unknown");
    CHECK(fixture.select(EglVendor::Mesa).reason == "driver-unknown");
    CHECK(selectEglVendor(EglVendor::Mesa, std::nullopt, fixture.temp.path, fixture.directories).reason ==
        "feedback-unavailable");

    for (const auto* driver : {"i915", "xe", "amdgpu", "radeon", "nouveau", "virtio_gpu",
                               "vmwgfx", "msm", "panfrost", "v3d"}) {
        fixture.driver(driver);
        const auto selection = fixture.select(EglVendor::Auto);
        CHECK(selection.driver == driver);
        CHECK(selection.reason == "mesa-driver");
        CHECK(selection.mesaJson == fixture.manifest);
    }
    CHECK(fixture.select(EglVendor::System).reason == "system-policy");
    CHECK(fixture.select(EglVendor::System).mesaJson.empty());
    fixture.driver("other_driver");
    CHECK(fixture.select(EglVendor::Auto).reason == "driver-not-allowlisted");
    CHECK(fixture.select(EglVendor::Mesa).reason == "mesa-policy");
    for (const auto* driver : {"nvidia", "nvidia-drm", "nvidia_drm"}) {
        fixture.driver(driver);
        CHECK(fixture.select(EglVendor::Auto).reason == "nvidia-driver");
        CHECK(fixture.select(EglVendor::Mesa).reason == "nvidia-driver");
    }
}

TEST_CASE("EGL selection honors each explicit environment setting", "[unit][egl-vendor]") {
    Fixture fixture;
    fixture.driver("i915");
    for (const auto* variable : {&fixture.fileEnv, &fixture.dirEnv, &fixture.nvEnv, &fixture.driEnv}) {
        variable->set("");
        for (auto policy : {EglVendor::Auto, EglVendor::Mesa}) {
            const auto selection = fixture.select(policy);
            CHECK(selection.reason == "user-environment");
            CHECK(selection.mesaJson.empty());
        }
        variable->unset();
    }
    fs::create_directories(fixture.directories[0]);
    std::ofstream(fixture.directories[0] / "10_other.json") << R"({"ICD":{"library_path":"libEGL_nvidia.so.0"}})";
    CHECK(fixture.select(EglVendor::Auto).mesaJson == fixture.manifest);
    fs::remove(fixture.manifest);
    CHECK(fixture.select(EglVendor::Auto).reason == "mesa-manifest-unavailable");
}
