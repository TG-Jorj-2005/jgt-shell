#include <jgt/os/worker_pool.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <list>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

namespace jgt::os {
namespace {

constexpr Error timedOut{ErrorCode::CORE_003, "Worker request deadline elapsed"};
constexpr std::size_t maxWorkers = 4;

std::size_t capFor(WorkerProfile profile) noexcept {
    switch (profile) {
    case WorkerProfile::Lite: return 2;
    case WorkerProfile::Balanced: return 3;
    case WorkerProfile::Ultra: return maxWorkers;
    }
    return 0;
}

} // namespace

struct WorkerPool::State {
    struct Job {
        JobStamp stamp;
        core::MonoTime deadline;
        JobPriority priority;
        JobLane lane;
        Work work;
        Finish finish;
        std::shared_ptr<std::atomic_bool> stopped;
        MemoryLedger::Reservation reservation;
        core::TimerHandle timer;

        bool interactive() const noexcept { return priority == JobPriority::Interactive; }
        bool uncancellable() const noexcept { return lane == JobLane::Uncancellable; }
        bool cancelled() const noexcept { return stopped->load(std::memory_order_relaxed); }

        void cancel() noexcept {
            stopped->store(true, std::memory_order_relaxed);
            timer.cancel();
        }
    };
    using Jobs = std::list<std::shared_ptr<Job>>;

    State(EventLoop& eventLoop, std::size_t maximum, MemoryLedger memory, bool inspect)
        : loop(eventLoop), cap(maximum), ledger(std::move(memory)), inspectJobs(inspect) {
        threads.reserve(cap);
    }

    EventLoop& loop;
    const std::size_t cap;
    MemoryLedger ledger;
    std::optional<EventLoop::ControlRegistration> control;
    mutable std::mutex mutex;
    std::condition_variable ready;
    std::condition_variable exited;
    bool stopping = false;
    std::size_t liveWorkers = 0;
    const bool inspectJobs;
    std::uint64_t completedJobs = 0, timeouts = 0;
    Jobs queued;
    Jobs running;
    Jobs completed;
    std::vector<std::thread> threads;

    template <class Match>
    void cancelMatching(Match match, Jobs& removed) noexcept {
        for (auto& job : running) {
            if (match(*job)) {
                job->cancel();
            }
        }
        for (auto* list : {&queued, &completed}) {
            for (auto it = list->begin(); it != list->end();) {
                const auto current = it++;
                if (match(**current)) {
                    (*current)->cancel();
                    removed.splice(removed.end(), *list, current);
                }
            }
        }
    }

    void cancel(const Job* target) noexcept {
        Jobs removed;
        const std::scoped_lock lock(mutex);
        cancelMatching([target](const Job& job) { return &job == target; }, removed);
    }

    void expire(const std::shared_ptr<Job>& job) {
        Jobs removed;
        Finish finish;
        {
            const std::scoped_lock lock(mutex);
            if (job->cancelled()) {
                return;
            }
            cancelMatching([target = job.get()](const Job& current) { return &current == target; },
                           removed);
            finish = std::move(job->finish);
            if (inspectJobs && finish) ++timeouts;
        }
        if (finish) {
            finish(timedOut);
        }
    }

    // Requires mutex. A running Uncancellable job blocks the lane even after it expires.
    Jobs::iterator nextRunnable() noexcept {
        const bool laneBusy = std::ranges::any_of(running, [](const auto& job) { return job->uncancellable(); });
        const auto runnable = [laneBusy](const auto& candidate) { return !laneBusy || !candidate->uncancellable(); };
        auto job = std::ranges::find_if(queued, [&](const auto& candidate) {
            return candidate->interactive() && runnable(candidate);
        });
        return job != queued.end() ? job : std::ranges::find_if(queued, runnable);
    }

    void work() {
        for (;;) {
            std::unique_lock lock(mutex);
            Jobs::iterator job;
            ready.wait(lock, [&] { return stopping || (job = nextRunnable()) != queued.end(); });
            if (stopping) {
                --liveWorkers;
                exited.notify_one();
                return;
            }
            running.splice(running.end(), queued, job);
            lock.unlock();

            const auto& current = **job;
            CancellationToken token(current.stopped, current.deadline);
            const bool started = !token.stopRequested();
            if (started) {
                (*job)->work(std::move(token));
            }

            lock.lock();
            if (inspectJobs && started) ++completedJobs;
            const bool freedLane = (*job)->uncancellable();
            if (stopping) {
                Jobs discarded;
                discarded.splice(discarded.end(), running, job);
                lock.unlock();
            } else {
                completed.splice(completed.end(), running, job);
                control->signal.signal();
                lock.unlock();
                if (freedLane) {
                    ready.notify_one(); // A queued Uncancellable job may now run on an idle worker.
                }
            }
        }
    }

    void deliver() {
        constexpr std::size_t completionBatch = 32;
        for (std::size_t count = 0; count < completionBatch; ++count) {
            Jobs delivery;
            bool cancelled;
            {
                const std::scoped_lock lock(mutex);
                if (completed.empty() || stopping) {
                    return;
                }
                delivery.splice(delivery.end(), completed, completed.begin());
                auto& job = *delivery.front();
                cancelled = job.cancelled();
                job.timer.cancel();
            }
            auto& job = *delivery.front();
            if (!cancelled) {
                const bool expired = core::monoNow() >= job.deadline;
                if (expired) {
                    if (inspectJobs) {
                        const std::scoped_lock lock(mutex);
                        ++timeouts;
                    }
                    job.cancel();
                }
                job.finish(expired ? std::optional{timedOut} : std::nullopt);
            }
        }
        const std::scoped_lock lock(mutex);
        if (!completed.empty()) {
            control->signal.signal();
        }
    }

    bool stale(const Job& incoming) const noexcept {
        for (const auto* list : {&queued, &running, &completed}) {
            if (std::ranges::any_of(*list, [&](const auto& existing) {
                return existing->stamp.key == incoming.stamp.key && !existing->cancelled() &&
                       existing->stamp.generation > incoming.stamp.generation;
            })) {
                return true;
            }
        }
        return false;
    }

    bool full(const Job& incoming, const Job* replacement) const noexcept {
        const auto credit = replacement ? 1U : 0U;
        const auto outstanding = queued.size() + running.size() + completed.size() - credit;
        if (outstanding >= queueCapacity + cap || queued.size() - credit >= queueCapacity) {
            return true;
        }
        if (incoming.interactive()) {
            return false;
        }
        const auto backgroundCount = [replacement](const Jobs& list) {
            return static_cast<std::size_t>(std::ranges::count_if(list, [&](const auto& candidate) {
                return candidate.get() != replacement && !candidate->interactive();
            }));
        };
        return backgroundCount(queued) >= queueCapacity - interactiveReserve ||
               backgroundCount(queued) + backgroundCount(running) + backgroundCount(completed) >=
                   queueCapacity + cap - interactiveReserve;
    }

    void stop() noexcept {
        Jobs removed;
        std::array<Finish, maxWorkers> discarded;
        {
            const std::scoped_lock lock(mutex);
            stopping = true;
            cancelMatching([](const Job&) { return true; }, removed);
            std::ranges::transform(running, discarded.begin(), [](auto& job) {
                return std::move(job->finish);
            });
            control.reset();
        }
        ready.notify_all();
    }
};

Result<std::unique_ptr<WorkerPool>> WorkerPool::create(EventLoop& loop, WorkerProfile profile,
                                                       MemoryLedger ledger, bool inspect) {
    const auto cap = capFor(profile);
    if (cap == 0) {
        return fail(ErrorCode::CORE_003, "Invalid worker profile");
    }
    try {
        auto state = std::make_shared<State>(loop, cap, std::move(ledger), inspect);
        auto reserved = loop.reserveControl([weak = std::weak_ptr(state)] {
            if (auto owner = weak.lock()) {
                owner->deliver();
            }
        });
        if (!reserved) {
            return std::unexpected(reserved.error());
        }
        state->control.emplace(std::move(*reserved));
        return std::unique_ptr<WorkerPool>(new WorkerPool(std::move(state)));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate worker pool");
    }
}

WorkerPool::Usage WorkerPool::usage() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    const auto interactive = static_cast<std::size_t>(std::ranges::count_if(
        state_->queued, [](const auto& job) { return job->interactive(); }));
    return {interactive, state_->queued.size() - interactive, state_->running.size(),
            state_->completed.size(), state_->completedJobs, state_->timeouts};
}

namespace {
std::atomic_size_t detachedWorkerThreads{0};
} // namespace

std::size_t WorkerPool::detachedThreads() noexcept {
    return detachedWorkerThreads.load(std::memory_order_acquire);
}

WorkerPool::~WorkerPool() {
    state_->stop();
    std::unique_lock lock(state_->mutex);
    const bool joined = state_->exited.wait_for(lock, shutdownGrace, [this] {
        return state_->liveWorkers == 0;
    });
    lock.unlock();
    for (auto& thread : state_->threads) {
        if (joined) {
            thread.join();
        } else {
            thread.detach();
            detachedWorkerThreads.fetch_add(1, std::memory_order_release);
        }
    }
    state_->threads.clear();
}

Result<RequestHandle> WorkerPool::admit(JobStamp stamp, core::MonoTime deadline,
                                       JobPriority priority, std::size_t peakBytes, Work work,
                                       Finish finish, JobLane lane) {
    if (deadline <= core::monoNow()) {
        return std::unexpected(timedOut);
    }

    auto job = std::make_shared<State::Job>(State::Job{
        stamp, deadline, priority, lane, std::move(work), std::move(finish),
        std::make_shared<std::atomic_bool>(false), {}, {}});
    auto weakState = std::weak_ptr(state_);
    auto weakJob = std::weak_ptr(job);
    RequestHandle handle([weakState, weakJob]() noexcept {
        if (auto owner = weakState.lock()) {
            if (auto current = weakJob.lock()) {
                owner->cancel(current.get());
            }
        }
    });
    if (deadline != core::MonoTime::max()) {
        auto timer = state_->loop.at(deadline, [weakState, weakJob] {
            if (auto owner = weakState.lock()) {
                if (auto current = weakJob.lock()) {
                    owner->expire(current);
                }
            }
        });
        if (!timer) {
            return std::unexpected(timer.error());
        }
        job->timer = std::move(*timer);
    }

    State::Jobs incoming;
    incoming.push_back(job);
    State::Jobs removed;
    {
        const std::scoped_lock lock(state_->mutex);
        if (state_->stopping || state_->stale(*job)) {
            return fail(ErrorCode::CORE_003, "Worker pool stopped or generation is stale");
        }
        const auto previous = std::ranges::find_if(state_->queued, [&](const auto& candidate) {
            return candidate->stamp.key == stamp.key;
        });
        auto* replacement = previous != state_->queued.end() ? previous->get() : nullptr;
        if (state_->full(*job, replacement)) {
            return fail(ErrorCode::CORE_003, "Worker admission queue is full");
        }

        if (replacement) {
            if (auto resized = replacement->reservation.resize(peakBytes); !resized) {
                return std::unexpected(resized.error());
            }
            job->reservation = std::move(replacement->reservation);
        } else {
            auto reservation = state_->ledger.reserve(peakBytes);
            if (!reservation) {
                return std::unexpected(reservation.error());
            }
            job->reservation = std::move(*reservation);
            if (state_->threads.size() < state_->cap &&
                state_->threads.size() <= state_->queued.size() + state_->running.size()) {
                try {
                    state_->threads.emplace_back([state = state_] { state->work(); });
                    ++state_->liveWorkers;
                } catch (const std::system_error& error) {
                    if (state_->threads.empty()) {
                        return fail(ErrorCode::CORE_003, "Could not start worker thread",
                                    error.code().value());
                    }
                }
            }
        }
        state_->cancelMatching([key = stamp.key](const State::Job& current) {
            return current.stamp.key == key;
        }, removed);
        state_->queued.splice(state_->queued.end(), incoming);
    }
    state_->ready.notify_one();
    return handle;
}

void WorkerPool::invalidate(JobKey key) noexcept {
    State::Jobs removed;
    const std::scoped_lock lock(state_->mutex);
    state_->cancelMatching([key](const State::Job& job) { return job.stamp.key == key; }, removed);
}

void WorkerPool::stopAccepting() noexcept {
    state_->stop();
}

std::size_t WorkerPool::workerCount() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return state_->threads.size();
}

} // namespace jgt::os
