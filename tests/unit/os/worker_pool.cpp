#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <jgt/os/worker_pool.hpp>

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::os;
using jgt::core::MonoTime;
using jgt::core::deadlineAfter;

namespace {

class Gate {
public:
    Result<int> run(CancellationToken token) {
        std::unique_lock lock(mutex_);
        started_ = true;
        changed_.notify_all();
        if (!changed_.wait_for(lock, 10s, [&] { return open_; })) {
            return fail(ErrorCode::CORE_003, "Test gate was not released");
        }
        return token.stopRequested() ? -1 : 0;
    }

    bool waitUntilStarted() {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 5s, [&] { return started_; });
    }

    void open() {
        const std::scoped_lock lock(mutex_);
        open_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool started_ = false;
    bool open_ = false;
};

class Workers {
public:
    explicit Workers(WorkerProfile profile = WorkerProfile::Lite) {
        auto createdLoop = EventLoop::create();
        REQUIRE(createdLoop);
        loop = std::move(*createdLoop);
        auto createdPool = WorkerPool::create(*loop, profile, ledger);
        REQUIRE(createdPool);
        pool = std::move(*createdPool);
    }

    ~Workers() {
        for (auto& gate : gates) {
            gate.open();
        }
        pool.reset();
    }

    void block(std::size_t count) {
        for (std::size_t index = 0; index < count; ++index) {
            auto job = pool->submit<int>(
                {{0, index}, 1}, MonoTime::max(), JobPriority::Background, 0,
                [&gate = gates[index]](CancellationToken token) { return gate.run(token); },
                [](Result<int>) {});
            REQUIRE(job);
            requests.push_back(std::move(*job));
            REQUIRE(gates[index].waitUntilStarted());
        }
    }

    Result<RequestHandle> submit(JobStamp stamp, int value, Completion<int> complete,
                                 JobPriority priority = JobPriority::Background,
                                 std::size_t bytes = 0, MonoTime deadline = MonoTime::max()) {
        return pool->submit<int>(stamp, deadline, priority, bytes,
                                 [value](CancellationToken) { return value; }, std::move(complete));
    }

    void keep(Result<RequestHandle> job) {
        REQUIRE(job);
        requests.push_back(std::move(*job));
    }

    void run() {
        bool expired = false;
        const auto watchdog = loop->after(5s, [&] {
            expired = true;
            loop->stop();
        });
        REQUIRE(watchdog);
        REQUIRE(loop->run());
        REQUIRE_FALSE(expired);
    }

    std::array<Gate, 4> gates;
    MemoryLedger ledger{64};
    std::unique_ptr<EventLoop> loop;
    std::unique_ptr<WorkerPool> pool;
    // A deque never relocates handles. GCC 16 -O3 reports a false -Wmaybe-uninitialized
    // when std::vector relocates std::move_only_function members.
    std::deque<RequestHandle> requests;
};

void ignore(Result<int>) {}

} // namespace

TEST_CASE("Worker shutdown is bounded while an expired native decoder is still running", "[unit]") {
    auto loop = EventLoop::create().value();
    MemoryLedger ledger(64);
    auto pool = WorkerPool::create(*loop, WorkerProfile::Lite, ledger).value();
    auto slow = std::make_shared<Gate>();
    bool expired = false;
    const auto request = pool->submit<int>(
        {{1, 1}, 1}, deadlineAfter(500ms), JobPriority::Background, 16,
        [slow](CancellationToken token) { return slow->run(token); },
        [&](Result<int> result) {
            expired = !result;
            loop->stop();
        });
    REQUIRE(request);
    REQUIRE(slow->waitUntilStarted());
    const auto watchdog = loop->after(2s, [&] { loop->stop(); });
    REQUIRE(watchdog);
    REQUIRE(loop->run());
    REQUIRE(expired);

    const auto detachedBefore = WorkerPool::detachedThreads();
    const auto start = jgt::core::monoNow();
    pool.reset();
    CHECK(jgt::core::monoNow() - start < 1s);
    CHECK(WorkerPool::detachedThreads() > detachedBefore);
    CHECK(ledger.used() == 16);
    loop.reset();
    slow->open();
    const auto limit = deadlineAfter(2s);
    while (ledger.used() != 0 && jgt::core::monoNow() < limit) {
        std::this_thread::sleep_for(1ms);
    }
    CHECK(ledger.used() == 0);
}

TEST_CASE("Worker profiles start lazily and enforce their thread caps", "[unit]") {
    const auto profile = GENERATE(WorkerProfile::Lite, WorkerProfile::Balanced, WorkerProfile::Ultra);
    const std::size_t cap = profile == WorkerProfile::Lite ? 2 :
                            profile == WorkerProfile::Balanced ? 3 : 4;
    Workers workers(profile);
    CHECK(workers.pool->workerCount() == 0);
    workers.block(cap);
    for (std::uint64_t id = 0; id < 8; ++id) {
        workers.keep(workers.submit({{1, id}, 1}, 0, ignore));
    }
    CHECK(workers.pool->workerCount() == cap);
}

TEST_CASE("Worker exceptions release the reservation and allow a follow-up job", "[unit]") {
    Workers workers;
    workers.keep(workers.pool->submit<int>(
        {{0, 0}, 1}, MonoTime::max(), JobPriority::Background, 64,
        [](CancellationToken) -> Result<int> { throw std::runtime_error("fixture failure"); },
        [&](Result<int> result) {
            REQUIRE_FALSE(result);
            CHECK(result.error().code == ErrorCode::CORE_001);
            REQUIRE(workers.loop->post([&] {
                workers.keep(workers.submit({{0, 0}, 2}, 42, [&](Result<int> next) {
                    REQUIRE(next);
                    CHECK(*next == 42);
                    workers.loop->stop();
                }, JobPriority::Interactive, 64));
            }));
        }));
    workers.run();
}

TEST_CASE("Queued requests coalesce and cancelled work never runs", "[unit]") {
    std::atomic_int workCalls{0};
    std::vector<int> values;
    Workers workers;
    workers.block(2);
    const auto obsolete = [&](JobKey key, int value) {
        return workers.pool->submit<int>(
            {key, 1}, MonoTime::max(), JobPriority::Background, 0,
            [&](CancellationToken) { return ++workCalls; },
            [&, value](Result<int>) { values.push_back(value); });
    };
    workers.keep(obsolete({1, 1}, -1));
    auto cancelled = obsolete({1, 2}, -2);
    REQUIRE(cancelled);
    cancelled->cancel();
    workers.keep(workers.submit({{1, 1}, 2}, 42, [&](Result<int> result) {
        values.push_back(result.value_or(-3));
        workers.loop->stop();
    }));
    workers.gates[0].open();
    workers.run();
    CHECK(workCalls == 0);
    CHECK(values == std::vector<int>{42});
}

TEST_CASE("Worker pool drops a superseded running generation", "[unit]") {
    std::atomic_bool oldSawCancellation{false};
    bool oldDelivered = false;
    int delivered = 0;
    Workers workers;
    workers.block(1);
    workers.keep(workers.pool->submit<int>(
        {{1, 0}, 2}, MonoTime::max(), JobPriority::Background, 0,
        [&](CancellationToken token) -> Result<int> {
            const auto outcome = workers.gates[1].run(token);
            oldSawCancellation = outcome == -1;
            return 2;
        },
        [&](Result<int>) { oldDelivered = true; }));
    REQUIRE(workers.gates[1].waitUntilStarted());
    const auto stale = workers.submit({{1, 0}, 1}, 1, ignore);
    REQUIRE_FALSE(stale);
    workers.keep(workers.submit({{1, 0}, 3}, 3, [&](Result<int> result) {
        delivered = result.value_or(-1);
        workers.loop->stop();
    }));
    // The sole unblocked lane finishes the old generation before it runs the new one.
    workers.gates[1].open();
    workers.run();
    CHECK(oldSawCancellation);
    CHECK_FALSE(oldDelivered);
    CHECK(delivered == 3);
}

TEST_CASE("Worker deadline reports timeout for an admitted job", "[unit]") {
    std::optional<Result<int>> completion;
    Workers workers;
    workers.block(2);
    workers.keep(workers.submit({{1, 1}, 1}, 7, [&](Result<int> result) {
        completion.emplace(std::move(result));
        workers.loop->stop();
    }, JobPriority::Interactive, 0, deadlineAfter(100ms)));
    workers.run();
    REQUIRE(completion);
    REQUIRE_FALSE(*completion);
    CHECK(completion->error().code == ErrorCode::CORE_003);
    CHECK(completion->error().message == "Worker request deadline elapsed");
}

TEST_CASE("Worker memory limit rejects excess and releases cancelled reservations", "[unit]") {
    Workers workers;
    workers.block(2);
    auto reservation = workers.submit({{1, 1}, 1}, 0, ignore, JobPriority::Background, 48);
    REQUIRE(reservation);
    const auto excess = workers.submit({{1, 2}, 1}, 0, ignore, JobPriority::Interactive, 17);
    REQUIRE_FALSE(excess);
    CHECK(excess.error().code == ErrorCode::RES_002);
    CHECK(workers.ledger.used() == 48);

    const auto replacement = workers.submit({{1, 1}, 2}, 0, ignore, JobPriority::Background, 65);
    REQUIRE_FALSE(replacement);
    CHECK(replacement.error().code == ErrorCode::RES_002);
    CHECK(workers.ledger.used() == 48);
    reservation->cancel();
    CHECK(workers.ledger.used() == 0);
    workers.keep(workers.submit({{1, 2}, 1}, 0, ignore, JobPriority::Interactive, 64));
    CHECK(workers.ledger.peak() == 64);
}

TEST_CASE("Worker queue reserves slots for interactive requests and enforces the cap", "[unit]") {
    Workers workers;
    workers.block(2);
    constexpr auto capacity = WorkerPool::queueCapacity;
    constexpr auto background = capacity - WorkerPool::interactiveReserve;
    for (std::size_t index = 0; index < background; ++index) {
        workers.keep(workers.submit({{1, index}, 1}, 0, ignore));
    }
    CHECK_FALSE(workers.submit({{1, background}, 1}, 0, ignore));
    for (std::size_t index = background; index < capacity; ++index) {
        workers.keep(workers.submit({{1, index}, 1}, 0, ignore, JobPriority::Interactive));
    }
    CHECK_FALSE(workers.submit({{1, capacity}, 1}, 0, ignore, JobPriority::Interactive));
    workers.keep(workers.submit({{1, capacity - 1}, 2}, 0, ignore, JobPriority::Interactive));
}

TEST_CASE("Worker pool runs one uncancellable job at a time and keeps shared work flowing", "[unit]") {
    Workers workers;
    std::optional<Result<int>> stuck;
    std::optional<Result<int>> queuedExpired;
    std::optional<Result<int>> next;
    std::optional<Result<int>> shared;
    bool released = false;
    // The first job ignores its deadline, as a native rasterizer without cancellation does.
    workers.keep(workers.pool->submit<int>({{1, 1}, 1}, deadlineAfter(100ms), JobPriority::Interactive, 0,
        [&gate = workers.gates[0]](CancellationToken token) { return gate.run(token); },
        [&](Result<int> result) { stuck.emplace(std::move(result)); }, JobLane::Uncancellable));
    REQUIRE(workers.gates[0].waitUntilStarted());
    workers.keep(workers.pool->submit<int>({{1, 2}, 1}, deadlineAfter(200ms), JobPriority::Interactive, 0,
        [](CancellationToken) { return 2; },
        [&](Result<int> result) { queuedExpired.emplace(std::move(result)); }, JobLane::Uncancellable));
    workers.keep(workers.pool->submit<int>({{1, 3}, 1}, MonoTime::max(), JobPriority::Interactive, 0,
        [](CancellationToken) { return 3; },
        [&](Result<int> result) {
            CHECK(released);
            next.emplace(std::move(result));
            workers.loop->stop();
        }, JobLane::Uncancellable));
    workers.keep(workers.submit({{1, 4}, 1}, 4, [&](Result<int> result) { shared.emplace(std::move(result)); },
        JobPriority::Background));
    // New work after the first deadline wakes the idle worker, which must still skip the lane.
    std::optional<Result<int>> late;
    const auto wake = workers.loop->after(150ms, [&] {
        REQUIRE(stuck);
        workers.keep(workers.submit({{1, 5}, 1}, 5, [&](Result<int> result) { late.emplace(std::move(result)); },
            JobPriority::Background));
    });
    REQUIRE(wake);
    const auto release = workers.loop->after(400ms, [&] {
        CHECK(late == Result<int>(5));
        // Both deadlines passed while the first job still held the lane.
        CHECK(shared == Result<int>(4));
        REQUIRE(stuck);
        CHECK_FALSE(*stuck);
        REQUIRE(queuedExpired);
        REQUIRE_FALSE(*queuedExpired);
        CHECK(queuedExpired->error().code == ErrorCode::CORE_003);
        CHECK_FALSE(next);
        released = true;
        workers.gates[0].open();
    });
    REQUIRE(release);
    workers.run();
    CHECK(released);
    CHECK(next == Result<int>(3));
}
