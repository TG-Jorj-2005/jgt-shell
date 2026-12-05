#include "vendor_pin.hpp"

#include <catch2/catch_test_macros.hpp>

#include "../os/test_directory.hpp"

TEST_CASE("GLES vendor pin clears at the end of initialization and on early exit", "[unit][egl-vendor]") {
    using jgt::gles::VendorPinResult;
    using jgt::gles::detail::VendorPin;
    constexpr auto variable = "__EGL_VENDOR_LIBRARY_FILENAMES";
    jgt::test::EnvironmentVariable env(variable);
    env.unset();
    const std::filesystem::path manifest = "mesa-fixture.json";

    {
        VendorPin pin(manifest);
        CHECK(pin.result == VendorPinResult::Applied);
        REQUIRE(std::getenv(variable));
        CHECK(std::string_view(std::getenv(variable)) == manifest.native());
        pin.clear();
        CHECK_FALSE(std::getenv(variable));
    }
    {
        VendorPin pin(manifest);
        REQUIRE(std::getenv(variable));
    }
    CHECK_FALSE(std::getenv(variable));

    env.set("user-setting");
    {
        VendorPin pin(manifest);
        CHECK(pin.result == VendorPinResult::UserOverride);
    }
    REQUIRE(std::getenv(variable));
    CHECK(std::string_view(std::getenv(variable)) == "user-setting");
}
