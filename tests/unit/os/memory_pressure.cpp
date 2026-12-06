#include <cerrno>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/memory_pressure.hpp>

#include "../fake_event_loop.hpp"

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::core;
using namespace jgt::os;

namespace {

struct SourceState {
    std::shared_ptr<MemoryPressureSource::Watch> callback;
    int watchError = 0;
    int psiReads = 0;
    int memInfoReads = 0;
    double avg10 = 1.99;
    std::uint64_t available = 20;
    bool psiReadFails = false;

    void emit(PsiEvent event) const {
        auto watch = callback;
        REQUIRE(watch);
        (*watch)(event);
    }
};

class FakePressureSource final : public MemoryPressureSource {
public:
    explicit FakePressureSource(SourceState& state) : state_(state) {}

    Result<Subscription> watchPsi(Watch callback) override {
        if (state_.watchError) {
            return fail(ErrorCode::CORE_003, "Fake PSI trigger unavailable", state_.watchError);
        }
        state_.callback = std::make_shared<Watch>(std::move(callback));
        return Subscription([&state = state_]() noexcept { state.callback.reset(); });
    }

    Result<double> readPsiAvg10() noexcept override {
        ++state_.psiReads;
        if (state_.psiReadFails) {
            return fail(ErrorCode::CORE_003, "Fake PSI read unavailable");
        }
        return state_.avg10;
    }

    Result<MemoryInfo> readMemInfo() noexcept override {
        ++state_.memInfoReads;
        return MemoryInfo{100, state_.available};
    }

private:
    SourceState& state_;
};

} // namespace

TEST_CASE("Linux memory pressure parsers use bounded typed conversions", "[unit]") {
    const auto psi = parsePsiSomeAvg10(
        "full avg10=9.00 avg60=2.00 avg300=0.00 total=127\n"
        "some avg10=1.75 avg60=1.04 avg300=0.00 total=210\n");
    REQUIRE(psi);
    CHECK(*psi == 1.75);
    CHECK_FALSE(parsePsiSomeAvg10("full avg10=1.0"));
    CHECK_FALSE(parsePsiSomeAvg10("some avg10=nan"));
    CHECK_FALSE(parsePsiSomeAvg10("some avg10=-0.1"));
    CHECK_FALSE(parsePsiSomeAvg10("some avg10=100.1"));
    CHECK_FALSE(parsePsiSomeAvg10("some avg10=1.0junk"));
    CHECK_FALSE(parsePsiSomeAvg10("some avg60=1.0"));

    const auto info = parseMemoryInfo("MemTotal:      6000 kB\nMemFree: 1000 kB\nMemAvailable:\t900 kB\n");
    REQUIRE(info);
    CHECK(info->totalBytes == 6000u * 1024);
    CHECK(info->availableBytes == 900u * 1024);
    const auto totalOnly = parseMemoryInfo("MemTotal: 10 kB");
    REQUIRE(totalOnly);
    CHECK_FALSE(totalOnly->availableBytes);
    CHECK_FALSE(parseMemoryInfo("MemAvailable: 2 kB"));
    CHECK_FALSE(parseMemoryInfo("MemTotal: 12 MB"));
    CHECK_FALSE(parseMemoryInfo("MemTotal: 18446744073709551615 kB"));
    CHECK_FALSE(parseMemoryInfo("MemTotal: 1 kB\nMemAvailable: 2 kB"));
    CHECK_FALSE(parseMemoryInfo("MemTotal: 1 kB\nMemTotal: 1 kB"));
}

TEST_CASE("PSI totals parse and confirm trigger wakeups against real stall growth", "[unit]") {
    const auto total = parsePsiSomeTotal(
        "some avg10=0.00 avg60=0.00 avg300=0.06 total=48957164\n"
        "full avg10=0.00 avg60=0.00 avg300=0.04 total=27786868\n");
    REQUIRE(total);
    CHECK(*total == 48957164u);
    CHECK_FALSE(parsePsiSomeTotal("full total=1"));
    CHECK_FALSE(parsePsiSomeTotal("some total=-1"));
    CHECK_FALSE(parsePsiSomeTotal("some total=1junk"));
    CHECK_FALSE(parsePsiSomeTotal("some total=18446744073709551616"));

    using Verdict = PsiTriggerFilter::Verdict;
    PsiTriggerFilter filter;
    filter.baseline(1'000'000);
    // The 7.3.6 pattern: wakeups with tens of microseconds of stall.
    CHECK(filter.onWakeup(1'000'014) == Verdict::Ignored);
    CHECK(filter.onWakeup(1'000'038) == Verdict::Ignored);
    // Real pressure resets the streak.
    CHECK(filter.onWakeup(1'150'038) == Verdict::Confirmed);
    CHECK(filter.onWakeup(1'150'050) == Verdict::Ignored);
    CHECK(filter.onWakeup(1'150'060) == Verdict::Ignored);
    CHECK(filter.onWakeup(1'150'070) == Verdict::Unreliable);
    // Unreadable or reset totals cannot disprove a wakeup.
    PsiTriggerFilter unknown;
    CHECK(unknown.onWakeup(std::nullopt) == Verdict::Confirmed);
    CHECK(unknown.onWakeup(5) == Verdict::Confirmed);
    CHECK(unknown.onWakeup(4) == Verdict::Confirmed);
}

TEST_CASE("PSI trigger enters Reduce immediately and samples only until recovery", "[unit]") {
    FakeEventLoop loop;
    ResourcePolicy policy;
    SourceState fixtures;
    auto monitor = MemoryPressureMonitor::start(loop, policy,
        std::make_unique<FakePressureSource>(fixtures), [&]() noexcept { return loop.now; });
    REQUIRE(monitor);
    CHECK(loop.pending() == 0);
    CHECK(fixtures.psiReads == 0);

    fixtures.emit(PsiEvent::Triggered);
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    CHECK(fixtures.psiReads == 0);
    loop.advance(60s);
    CHECK(fixtures.psiReads == 60);

    fixtures.avg10 = 2.0;
    loop.advance(1s);
    fixtures.avg10 = 1.99;
    loop.advance(120s);
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    loop.advance(1s);
    CHECK(policy.effective().pressure == MemoryPressure::Normal);
    CHECK(loop.pending() == 0);
    const auto previousReads = fixtures.psiReads;
    loop.advance(20s);
    CHECK(fixtures.psiReads == previousReads);
    CHECK(fixtures.memInfoReads == 0);

    fixtures.emit(PsiEvent::Triggered);
    REQUIRE(loop.pending() == 1);
    monitor->reset();
    CHECK(loop.pending() == 0);
    CHECK_FALSE(fixtures.callback);
}

TEST_CASE("Unavailable PSI switches to ten second MemAvailable sampling", "[unit]") {
    FakeEventLoop loop;
    ResourcePolicy policy;
    SourceState fixtures;
    fixtures.available = 9;
    SECTION("Trigger open denied") { fixtures.watchError = EACCES; }
    SECTION("PSI absent") { fixtures.watchError = ENOENT; }
    SECTION("Trigger rejected") { fixtures.watchError = EINVAL; }
    SECTION("PSI reading fails at runtime") { fixtures.psiReadFails = true; }
    SECTION("PSI watcher reports loss at runtime") {}

    auto monitor = MemoryPressureMonitor::start(loop, policy,
        std::make_unique<FakePressureSource>(fixtures), [&]() noexcept { return loop.now; });
    REQUIRE(monitor);
    if (fixtures.psiReadFails) {
        fixtures.emit(PsiEvent::Triggered);
        loop.advance(1s);
        REQUIRE((*monitor)->lastError());
    } else if (fixtures.watchError == 0) {
        fixtures.emit(PsiEvent::Unavailable);
    }

    CHECK_FALSE(fixtures.callback);
    CHECK(fixtures.memInfoReads == 1);
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    fixtures.available = 16;
    loop.advance(9s);
    CHECK(fixtures.memInfoReads == 1);
    CHECK(policy.effective().pressure == MemoryPressure::Reduce);
    loop.advance(1s);
    CHECK(fixtures.memInfoReads == 2);
    CHECK(policy.effective().pressure == MemoryPressure::Normal);
}
