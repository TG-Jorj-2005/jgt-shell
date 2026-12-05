#include <catch2/catch_test_macros.hpp>
#include <jgt/core/token_bucket.hpp>

using namespace std::chrono_literals;

TEST_CASE("Token bucket limits the burst and refills on the supplied clock", "[unit]") {
    jgt::core::MonoTime now{};
    jgt::core::TokenBucket bucket(8, 2s, now);
    for (int request = 0; request < 8; ++request) {
        REQUIRE(bucket.tryConsume(now));
    }
    CHECK_FALSE(bucket.tryConsume(now));
    now += 1999ms;
    CHECK_FALSE(bucket.tryConsume(now));
    now += 1ms;
    CHECK(bucket.tryConsume(now));
    CHECK_FALSE(bucket.tryConsume(now));

    now += 3s;
    CHECK(bucket.tryConsume(now));
    CHECK_FALSE(bucket.tryConsume(now));
    now += 1s;
    CHECK(bucket.tryConsume(now));

    now += 1h;
    for (int request = 0; request < 8; ++request) {
        REQUIRE(bucket.tryConsume(now));
    }
    CHECK_FALSE(bucket.tryConsume(now));
}
