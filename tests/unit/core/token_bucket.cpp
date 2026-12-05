#include <catch2/catch_test_macros.hpp>
#include <jgt/core/token_bucket.hpp>

#include <limits>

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

TEST_CASE("Token bucket clamps capacity and refill interval", "[unit]") {
    const jgt::core::MonoTime now{};
    jgt::core::TokenBucket minimum(std::numeric_limits<int>::min(), jgt::core::MonoDuration::min(), now);
    CHECK(minimum.tryConsume(now));
    CHECK_FALSE(minimum.tryConsume(now));
    CHECK_FALSE(minimum.tryConsume(now + 999us));
    CHECK(minimum.tryConsume(now + 1ms));

    jgt::core::TokenBucket maximum(std::numeric_limits<int>::max(), jgt::core::MonoDuration::max(), now);
    for (int request = 0; request < 1024; ++request) {
        REQUIRE(maximum.tryConsume(now));
    }
    CHECK_FALSE(maximum.tryConsume(now + 1h - 1ms));
    CHECK(maximum.tryConsume(now + 1h));
}

TEST_CASE("Token bucket caps refill across extreme monotonic timestamps", "[unit]") {
    const auto earliest = jgt::core::MonoTime::min();
    const auto latest = jgt::core::MonoTime::max();
    jgt::core::TokenBucket bucket(1, 1ms, earliest);
    CHECK(bucket.tryConsume(earliest));
    CHECK(bucket.tryConsume(latest));
    CHECK_FALSE(bucket.tryConsume(earliest));
    CHECK_FALSE(bucket.tryConsume(latest));
}
