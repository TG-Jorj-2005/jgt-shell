#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>

#include <jgt/os/event_loop.hpp>
#include <jgt/os/memory_ledger.hpp>

namespace jgt::os {

enum class WorkerProfile { Lite, Balanced, Ultra };
enum class JobPriority { Background, Interactive };
// At most one Uncancellable job runs per pool, counting one whose deadline has passed while
// its native call is still running. Other Uncancellable jobs stay queued until it returns or
// their own deadline expires; Shared jobs keep the remaining workers.
enum class JobLane { Shared, Uncancellable };

struct JobKey {
    std::uint64_t owner;
    std::uint64_t operation;
    bool operator==(const JobKey&) const = default;
};

struct JobStamp {
    JobKey key;
    std::uint64_t generation;
};

class CancellationToken {
public:
    bool stopRequested() const noexcept {
        return stopped_->load(std::memory_order_relaxed) || core::monoNow() >= deadline_;
    }

private:
    friend class WorkerPool;
    CancellationToken(std::shared_ptr<std::atomic_bool> stopped, core::MonoTime deadline)
        : stopped_(std::move(stopped)), deadline_(deadline) {}

    std::shared_ptr<std::atomic_bool> stopped_;
    core::MonoTime deadline_;
};

using RequestHandle = core::Subscription;

template <class T>
using Completion = std::move_only_function<void(Result<T>)>;

class WorkerPool {
public:
    static constexpr std::size_t queueCapacity = 256;
    static constexpr std::size_t interactiveReserve = 32;
    static constexpr std::chrono::milliseconds shutdownGrace{100};

    // The loop must outlive the pool. Submit, cancellation and completion are main-thread only.
    // Shutdown cancels delivery and waits up to shutdownGrace for workers. A native call
    // that ignores cancellation keeps only its worker state until it returns or the process
    // exits. Work callbacks must own anything they use during that call.
    static Result<std::unique_ptr<WorkerPool>> create(EventLoop& loop, WorkerProfile profile,
                                                       MemoryLedger ledger, bool inspect = false);
    ~WorkerPool();

    // Workers detached by any pool in this process. A detached native call may still be
    // running, so the process must not run static destructors (use std::quick_exit).
    static std::size_t detachedThreads() noexcept;

    // A failed admission leaves any previous request for the key intact. Interactive callers
    // retain rejected requests for explicit retry after backpressure clears.
    template <class T>
    Result<RequestHandle> submit(JobStamp stamp, core::MonoTime deadline, JobPriority priority,
                                 std::size_t peakBytes,
                                 std::move_only_function<Result<T>(CancellationToken)> work,
                                 Completion<T> complete, JobLane lane = JobLane::Shared) {
        if (!work || !complete) {
            return fail(ErrorCode::CORE_003, "Missing worker or completion callback");
        }
        try {
            auto result = std::make_shared<std::optional<Result<T>>>();
            return admit(
                stamp, deadline, priority, peakBytes,
                [work = std::move(work), result](CancellationToken token) mutable {
                    try {
                        result->emplace(work(std::move(token)));
                    } catch (const std::bad_alloc&) {
                        result->emplace(fail(ErrorCode::CORE_003, "Worker could not allocate memory"));
                    } catch (...) {
                        result->emplace(fail(ErrorCode::CORE_001, "Worker callback failed"));
                    }
                },
                [complete = std::move(complete), result](std::optional<Error> error) mutable {
                    if (error) {
                        complete(std::unexpected(*error));
                    } else {
                        if (!result->has_value()) std::abort();
                        complete(std::move(**result));
                    }
                }, lane);
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not allocate worker request");
        }
    }

    void invalidate(JobKey key) noexcept;
    void stopAccepting() noexcept;
    std::size_t workerCount() const noexcept;
    struct Usage {
        std::size_t interactiveQueued = 0, backgroundQueued = 0, active = 0, completedQueued = 0;
        std::uint64_t completed = 0, timeouts = 0;
    };
    Usage usage() const noexcept;

private:
    using Work = std::move_only_function<void(CancellationToken)>;
    using Finish = std::move_only_function<void(std::optional<Error>)>;

    struct State;
    explicit WorkerPool(std::shared_ptr<State> state) : state_(std::move(state)) {}
    Result<RequestHandle> admit(JobStamp stamp, core::MonoTime deadline, JobPriority priority,
                                std::size_t peakBytes, Work work, Finish finish, JobLane lane);
    std::shared_ptr<State> state_;
};

} // namespace jgt::os
