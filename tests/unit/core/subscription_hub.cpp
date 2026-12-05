#include <string>

#include <catch2/catch_test_macros.hpp>
#include <jgt/core/subscription_hub.hpp>

#include "../fake_event_loop.hpp"

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::core;

TEST_CASE("Subscription hub shares one upstream per topic", "[unit]") {
    using Hub = SubscriptionHub<std::string, int>;
    std::map<std::string, Hub::Emit> emitters;
    int starts = 0;
    int stops = 0;
    Hub hub([&](const std::string& topic, Hub::Emit emit) -> Result<Subscription> {
        ++starts;
        emitters.emplace(topic, std::move(emit));
        return Subscription([&, topic]() noexcept { ++stops; emitters.erase(topic); });
    });

    int firstValue = 0;
    int secondValue = 0;
    auto first = hub.subscribe("shared", [&](const Revision<int>& value) { firstValue = *value.value; });
    auto second = hub.subscribe("shared", [&](const Revision<int>& value) { secondValue = *value.value; });
    auto other = hub.subscribe("separate", [](const Revision<int>&) {});
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(other);
    CHECK(starts == 2);
    REQUIRE(emitters.at("shared")(42));
    CHECK(firstValue == 42);
    CHECK(secondValue == 42);
    CHECK(*hub.snapshot("shared").value == 42);

    first->cancel();
    CHECK(stops == 0);
    REQUIRE(emitters.at("shared")(24));
    CHECK(firstValue == 42);
    CHECK(secondValue == 24);
    second->cancel();
    CHECK(stops == 1);
    CHECK_FALSE(hub.snapshot("shared").value);
    other->cancel();
    CHECK(stops == 2);
}

TEST_CASE("Subscription hub lingers and cancels upstream on teardown", "[unit]") {
    using Hub = SubscriptionHub<int, int>;
    FakeEventLoop loop;
    int starts = 0;
    int stops = 0;
    Subscription surviving;
    {
        Hub hub([&](const int&, Hub::Emit) -> Result<Subscription> {
            ++starts;
            return Subscription([&]() noexcept { ++stops; });
        }, &loop, 5s, [&]() noexcept { return loop.now; });

        auto subscription = hub.subscribe(1, [](const Revision<int>&) {});
        REQUIRE(subscription);
        subscription->cancel();
        CHECK(loop.pending() == 1);
        loop.advance(4s);
        subscription = hub.subscribe(1, [](const Revision<int>&) {});
        REQUIRE(subscription);
        CHECK(starts == 1);
        CHECK(loop.pending() == 0);
        loop.advance(2s);
        CHECK(stops == 0);
        subscription->cancel();
        loop.advance(5s);
        CHECK(stops == 1);

        subscription = hub.subscribe(1, [](const Revision<int>&) {});
        REQUIRE(subscription);
        subscription->cancel();
        auto active = hub.subscribe(2, [](const Revision<int>&) {});
        REQUIRE(active);
        surviving = std::move(*active);
        REQUIRE(loop.pending() == 1);
    }
    CHECK(starts == 3);
    CHECK(stops == 3);
    CHECK(loop.pending() == 0);
    surviving.cancel();
    loop.advance(10s);
    CHECK(stops == 3);
}

TEST_CASE("Subscription hub recovers from upstream and timer registration failures", "[unit]") {
    FakeEventLoop loop;
    int starts = 0;
    int stops = 0;
    SubscriptionHub<int, int> hub([&](const int&, auto emit) -> Result<Subscription> {
        if (++starts == 1) {
            return fail(ErrorCode::CORE_003, "Test upstream unavailable");
        }
        REQUIRE(emit(7));
        return Subscription([&]() noexcept { ++stops; });
    }, &loop, 1s, [&]() noexcept { return loop.now; });

    auto subscription = hub.subscribe(1, [](const Revision<int>&) {});
    CHECK_FALSE(subscription);
    CHECK(loop.pending() == 0);
    CHECK_FALSE(hub.snapshot(1).value);

    int initial = 0;
    subscription = hub.subscribe(1, [&](const Revision<int>& revision) { initial = *revision.value; });
    REQUIRE(subscription);
    CHECK(initial == 7);
    loop.refuseTimers = true;
    subscription->cancel();
    CHECK(stops == 1);
}
