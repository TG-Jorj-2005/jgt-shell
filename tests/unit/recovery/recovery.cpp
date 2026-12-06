#include <csignal>
#include <cstdlib>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>

#include <catch2/generators/catch_generators.hpp>
#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/recovery/budget.hpp>
#include <jgt/recovery/isolation.hpp>
#include <jgt/recovery/recovery.hpp>

#include "../os/test_directory.hpp"

using namespace jgt;
using namespace jgt::recovery;
using namespace std::chrono_literals;

TEST_CASE("Recovery classifies startups, escalates and clears", "[unit][recovery]") {
    auto state = beginStartup({}, {}, false, "start");
    CHECK(state.mode == Mode::Normal);
    CHECK(state.phase == Phase::Starting);
    state = beginStartup(state, CrashMarker{1, 0, SIGABRT}, false, "retry");
    CHECK(state.mode == Mode::Recovery);
    CHECK(state.consecutiveFailures == 1);
    CHECK(state.lastExit.kind == ExitKind::Crash);
    CHECK(state.lastExit.signal == SIGABRT);
    state.phase = Phase::Ready;
    state = beginStartup(state, {}, false, "safe");
    CHECK(state.mode == Mode::Safe);
    CHECK(state.consecutiveFailures == 2);
    CHECK(state.lastExit.kind == ExitKind::StartupFailure);
    state = beginStartup(state, {}, false, "refuse");
    CHECK(state.mode == Mode::Refused);
    CHECK(state.lastExit.status == 78);
    CHECK(beginStartup(state, {}, true, "again").mode == Mode::Refused);
    CHECK(beginStartup({}, {}, false, "cleared").mode == Mode::Normal);
    CHECK(beginStartup({}, {}, true, "explicit").mode == Mode::Safe);
}

TEST_CASE("Recovery latches escalated Safe Mode but runs explicit Safe Mode for one start", "[unit][recovery]") {
    auto oneShot = beginStartup({}, {}, true, "explicit");
    CHECK(oneShot.mode == Mode::Safe);
    CHECK_FALSE(oneShot.safeLatched);
    finishStartup(oneShot, true, 0, "stop");
    CHECK(oneShot.mode == Mode::Normal);
    CHECK(beginStartup(oneShot, {}, false, "after").mode == Mode::Normal);

    // An explicit Safe Mode start that fails is an ordinary startup failure, not a refusal.
    auto explicitFailure = beginStartup({}, {}, true, "explicit");
    finishStartup(explicitFailure, false, 1, "failed");
    CHECK(explicitFailure.mode == Mode::Safe);
    CHECK(explicitFailure.lastExit.kind == ExitKind::StartupFailure);
    auto next = beginStartup(explicitFailure, {}, false, "next");
    CHECK(next.mode == Mode::Recovery);
    CHECK(next.consecutiveFailures == 1);
    // Also when the explicit Safe Mode run crashed after READY.
    auto crashed = beginStartup({}, {}, true, "explicit");
    crashed.phase = Phase::Running;
    CHECK(beginStartup(crashed, CrashMarker{1, 0, SIGSEGV}, false, "next").mode == Mode::Normal);

    // Escalated Safe Mode survives a clean exit and an explicit request, and its failure refuses.
    StartupState escalated;
    escalated.consecutiveFailures = 1;
    escalated.phase = Phase::Starting;
    escalated = beginStartup(escalated, {}, false, "safe");
    CHECK(escalated.mode == Mode::Safe);
    CHECK(escalated.safeLatched);
    finishStartup(escalated, true, 0, "stop");
    CHECK(escalated.mode == Mode::Safe);
    auto again = beginStartup(escalated, {}, false, "again");
    CHECK(again.mode == Mode::Safe);
    CHECK(again.safeLatched);
    finishStartup(again, false, 78, "failed");
    CHECK(again.mode == Mode::Refused);
    CHECK(again.lastExit.status == 78);
    auto runningSafe = beginStartup(escalated, {}, true, "explicit-too");
    runningSafe.phase = Phase::Running;
    CHECK(beginStartup(runningSafe, CrashMarker{1, 0, SIGSEGV}, false, "next").mode == Mode::Refused);
}

TEST_CASE("Recovery distinguishes running crashes from failures and resets on health or clean exit",
          "[unit][recovery]") {
    auto state = beginStartup({.consecutiveFailures = 1, .lastStart = {}, .readyAt = {}, .lastExit = {}},
                              {}, false, "start");
    state.phase = Phase::Ready;
    advanceStartup(state, 29s, 29s);
    CHECK(state.phase == Phase::Ready);
    advanceStartup(state, 30s, 30s);
    CHECK(state.phase == Phase::Running);
    const auto crashed = beginStartup(state, CrashMarker{4, 0, SIGSEGV}, false, "retry");
    CHECK(crashed.consecutiveFailures == 1);
    CHECK(crashed.lastExit.kind == ExitKind::Crash);
    CHECK(crashed.lastExit.signal == SIGSEGV);
    advanceStartup(state, 120s, 119s);
    CHECK(state.consecutiveFailures == 1);
    advanceStartup(state, 121s, 120s);
    CHECK(state.consecutiveFailures == 0);
    auto clean = crashed;
    finishStartup(clean, true, 0, "stop");
    CHECK(clean.phase == Phase::Stopped);
    CHECK(clean.consecutiveFailures == 0);
    CHECK(beginStartup(clean, {}, false, "start").lastExit.kind == ExitKind::Clean);
}

TEST_CASE("Recovery startup files accept legacy clear and reject symlinks or read-only storage",
          "[unit][recovery]") {
    test::TempDirectory temp;
    const auto directory = openStateDirectory(temp.path);
    REQUIRE(directory);
    const auto fd = directory->get();
    REQUIRE(os::atomicWriteAt(fd, "startup.json", R"({"consecutiveFailures":2,"safeMode":true})"));
    const auto legacy = readStartup(fd);
    REQUIRE(legacy);
    CHECK(legacy->mode == Mode::Safe);
    CHECK(legacy->consecutiveFailures == 2);
    CHECK(legacy->safeLatched);
    const auto explicitSafe = beginStartup({}, {}, true, wallTime());
    REQUIRE(writeStartup(fd, explicitSafe));
    const auto oneShot = readStartup(fd);
    REQUIRE(oneShot);
    CHECK(oneShot->mode == Mode::Safe);
    CHECK_FALSE(oneShot->safeLatched);
    StartupState twice;
    twice.consecutiveFailures = 2;
    auto active = beginStartup(twice, {}, false, wallTime());
    REQUIRE(active.safeLatched);
    finishStartup(active, false, 78, wallTime());
    REQUIRE(writeStartup(fd, active));
    const auto persisted = readStartup(fd);
    REQUIRE(persisted);
    CHECK(persisted->mode == Mode::Refused);
    CHECK(persisted->lastExit.status == 78);
    REQUIRE(os::atomicWriteAt(fd, "startup.json", R"({"schemaVersion":1,"consecutiveFailures":0,"safeMode":false})"));
    REQUIRE(readStartup(fd));
    CHECK(beginStartup(*readStartup(fd), {}, false, wallTime()).mode == Mode::Normal);
    REQUIRE(os::atomicWriteAt(fd, "startup.json", std::string(8193, 'x')));
    CHECK_FALSE(readStartup(fd));
    REQUIRE(std::filesystem::remove(temp.path / "startup.json"));
    std::filesystem::create_symlink("/dev/null", temp.path / "startup.json");
    CHECK_FALSE(readStartup(fd));
    REQUIRE(::chmod(temp.path.c_str(), 0500) == 0);
    CHECK_FALSE(openStateDirectory(temp.path));
    REQUIRE(::chmod(temp.path.c_str(), 0700) == 0);
}

TEST_CASE("Recovery history is bounded and replaces a complete private file", "[unit][recovery]") {
    test::TempDirectory temp;
    const auto directory = openStateDirectory(temp.path);
    REQUIRE(directory);
    RecoveryHistory history(directory->get());
    history.record(ErrorCode::SUP_003, Strategy::EnterSafeMode, 2, core::RecoveryOutcome::NotAttempted);
    REQUIRE(history.flush());
    const auto old = os::openFileForReadAt(directory->get(), "recovery.jsonl");
    REQUIRE(old);
    std::jthread producer([&history] {
        for (std::uint32_t attempt = 1; attempt <= 150; ++attempt)
            history.record(ErrorCode::SUP_002, Strategy::SelectRecovery, attempt, core::RecoveryOutcome::Succeeded);
    });
    for (std::uint32_t attempt = 1; attempt <= 150; ++attempt)
        history.record(ErrorCode::SUP_001, Strategy::CountStartupFailure, attempt, core::RecoveryOutcome::NotAttempted);
    producer.join();
    REQUIRE(history.flush());
    const auto contents = os::readFileBoundedAt(directory->get(), "recovery.jsonl", 128 * 1024);
    REQUIRE(contents);
    CHECK(std::ranges::count(*contents, '\n') == 256);
    CHECK(os::readFileBounded(old->get(), 1024)->find("JGT-SUP-003") != std::string::npos);
    CHECK(contents->find("JGT-SUP-003") == std::string::npos);
    struct stat status {};
    REQUIRE(::fstatat(directory->get(), "recovery.jsonl", &status, 0) == 0);
    CHECK((status.st_mode & 0777) == 0600);
}

TEST_CASE("Recovery fatal handler records SIGSEGV and controlled SIGABRT", "[unit][recovery]") {
    test::TempDirectory temp;
    const auto directory = openStateDirectory(temp.path);
    REQUIRE(directory);
    const CrashHandler handler(directory->get());
    if (!handler.installed()) SKIP("Fatal handlers unavailable in sanitizer builds");
    const int fatalSignal = GENERATE(SIGSEGV, SIGABRT);
    const auto child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        const rlimit limit{0, 0};
        ::setrlimit(RLIMIT_CORE, &limit);
        if (fatalSignal == SIGABRT) std::abort();
        ::raise(fatalSignal);
        ::_exit(1);
    }
    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child);
    REQUIRE(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == fatalSignal);
    const auto marker = readCrashMarker(directory->get());
    REQUIRE(marker);
    REQUIRE(marker->has_value());
    CHECK((*marker)->signal == fatalSignal);
    REQUIRE(removeCrashMarker(directory->get()));
    CHECK_FALSE(readCrashMarker(directory->get())->has_value());
}

TEST_CASE("Runtime retry budget bounds attempts, backoff and cooldown", "[unit][recovery]") {
    using namespace std::chrono_literals;
    RecoveryBudget budget({4, 60s, 1s, 4s, 10s});
    auto now = core::MonoTime{};
    REQUIRE(budget.state() == RecoveryState::Idle);
    for (auto delay : {1s, 2s, 4s, 4s}) {
        REQUIRE(budget.schedule(now) == now + delay);
        CHECK(budget.state() == RecoveryState::Waiting);
        CHECK_FALSE(budget.begin(now));
        now += delay;
        REQUIRE(budget.begin(now));
        CHECK(budget.state() == RecoveryState::Attempting);
        budget.finish(false);
    }
    CHECK_FALSE(budget.schedule(now));
    CHECK(budget.state() == RecoveryState::Exhausted);
    CHECK(budget.attempts() == 4);
    CHECK(budget.coolingDown(now + 9s));
    CHECK_FALSE(budget.rearm(now + 9s));
    REQUIRE(budget.rearm(now + 10s));
    now += 10s;
    REQUIRE(budget.schedule(now) == now + 1s);
    REQUIRE(budget.begin(now + 1s));
    budget.finish(true);
    CHECK(budget.state() == RecoveryState::Succeeded);
    CHECK(budget.attempts() == 0);
    CHECK(budget.schedule(now + 1s) == now + 2s);

    RecoveryBudget late({6, 3s, 1s, 4s, 10s});
    REQUIRE(late.schedule(now) == now + 1s);
    CHECK_FALSE(late.begin(now + 3s));
    CHECK(late.state() == RecoveryState::Exhausted);
    CHECK(late.attempts() == 0);
}

TEST_CASE("Provider isolation counts a rolling window and is session scoped", "[unit][recovery]") {
    using namespace std::chrono_literals;
    const auto now = core::MonoTime{};
    ProviderIsolation calculator;
    ProviderIsolation applications;
    CHECK(calculator.fail(now) == 1);
    CHECK(calculator.fail(now + 59s) == 2);
    CHECK(calculator.fail(now + 60s) == 2);
    CHECK_FALSE(calculator.disabled());
    CHECK(calculator.fail(now + 61s) == 3);
    CHECK(calculator.disabled());
    CHECK(calculator.fail(now + 10min) == 3);
    CHECK_FALSE(applications.disabled());
}
