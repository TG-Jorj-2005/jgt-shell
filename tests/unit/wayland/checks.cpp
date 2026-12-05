#include <limits>
#include <sys/sysmacros.h>

#include <catch2/catch_test_macros.hpp>

#include "checks.hpp"

using jgt::wayland::Size;
using namespace jgt::wayland::detail;

TEST_CASE("Wayland buffer dimensions round fractional scales per axis", "[unit][wayland]") {
    CHECK(scaledSize({17, 15}, 150) == Size{21, 19});
    CHECK(scaledSize({2, 6}, 150) == Size{3, 8});
    CHECK(scaledSize({16, 9}, 240) == Size{32, 18});
    CHECK_FALSE(scaledSize({0, 5}, 120));
    CHECK_FALSE(scaledSize({5, 5}, 0));
    CHECK_FALSE(scaledSize({1, 1}, 1));
    CHECK_FALSE(scaledSize({std::numeric_limits<std::int32_t>::max(), 1}, 240));
}

TEST_CASE("Wayland binding versions respect all three limits", "[unit][wayland]") {
    CHECK(bindVersion(12, 6, 8) == 6);
    CHECK(bindVersion(5, 6, 8) == 5);
    CHECK(bindVersion(12, 6, 4) == 4);
    CHECK(bindVersion(0, 6, 8) == 0);
}

TEST_CASE("Wayland keymap size must be bounded and backed by the file", "[unit][wayland]") {
    CHECK_FALSE(validKeymapSize(0, 0));
    CHECK_FALSE(validKeymapSize(1, 1));
    CHECK(validKeymapSize(2, 2));
    CHECK_FALSE(validKeymapSize(1024, -1));
    CHECK_FALSE(validKeymapSize(1024, 1023));
    CHECK(validKeymapSize(1024 * 1024, 1024 * 1024));
    CHECK_FALSE(validKeymapSize(1024 * 1024 + 1, 1024 * 1024 + 1));
}

TEST_CASE("Wayland dmabuf feedback publishes one complete native main device", "[unit][wayland]") {
    const dev_t render = makedev(226, 128);
    const dev_t card = makedev(226, 1);
    DmabufMainDevice feedback;
    feedback.receive(&render, sizeof(render));
    CHECK_FALSE(feedback.current());
    feedback.done();
    CHECK(feedback.current() == render);

    feedback.receive(&card, sizeof(card) - 1);
    CHECK(feedback.current() == render);
    feedback.done();
    CHECK_FALSE(feedback.current());

    feedback.receive(&render, sizeof(render));
    feedback.receive(&card, sizeof(card));
    feedback.done();
    CHECK_FALSE(feedback.current());
    feedback.receive(&card, sizeof(card));
    feedback.done();
    CHECK(feedback.current() == card);
}
