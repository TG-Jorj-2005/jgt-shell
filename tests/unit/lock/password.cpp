#include "password.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

using namespace jgt::lock;
using namespace std::chrono_literals;

TEST_CASE("lock password bounds and zeroing") {
    Password password;
    REQUIRE(password.available());
    REQUIRE(password.remaining() == Password::capacity - 1);
    REQUIRE_FALSE(password.commit(Password::capacity));
    std::memset(password.tail(), 'a', password.remaining());
    REQUIRE(password.commit(Password::capacity - 1));
    CHECK(password.remaining() == 0);
    CHECK(password.data()[Password::capacity - 1] == '\0');
    REQUIRE_FALSE(password.commit(1));
    password.eraseLast();
    CHECK(password.remaining() == 1);
    CHECK(password.data()[Password::capacity - 2] == '\0');
    password.clear();
    CHECK(password.size() == 0);
    CHECK(std::all_of(password.data(), password.data() + Password::capacity, [](char c) { return c == 0; }));

    std::memcpy(password.tail(), "x\xc3\xa9", 3);
    REQUIRE(password.commit(3));
    password.eraseLast();
    CHECK(password.size() == 1);
    CHECK(password.data()[0] == 'x');
    CHECK(password.data()[1] == '\0');
    CHECK(password.data()[2] == '\0');
}

TEST_CASE("lock authentication backoff saturates") {
    Backoff backoff;
    CHECK(backoff.failure() == 1s);
    CHECK(backoff.failure() == 2s);
    CHECK(backoff.failure() == 4s);
    CHECK(backoff.failure() == 8s);
    CHECK(backoff.failure() == 8s);
}

TEST_CASE("lock PAM service names allow only the service alphabet") {
    CHECK(validService("jgt-lock"));
    CHECK(validService("0123456789_"));
    for (const auto* invalid : {"", "jgt/lock", "../other", "Other", "jgt.lock", "other\n", "two words", "é"}) {
        CHECK_FALSE(validService(invalid));
    }
    CHECK_FALSE(validService(std::string_view("pam\0other", 9)));
}
