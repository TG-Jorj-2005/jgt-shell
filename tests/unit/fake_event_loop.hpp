#pragma once

#include <map>

#include <jgt/core/event_loop.hpp>

class FakeEventLoop final : public jgt::core::EventLoop {
public:
    jgt::Result<jgt::core::WatchHandle> watch(jgt::core::BorrowedFd, jgt::core::ReadyMask,
                                              WatchCallback) override {
        return jgt::fail(jgt::ErrorCode::CORE_003, "Fake loop only handles timers");
    }

    jgt::Result<void> modify(const jgt::core::WatchHandle&, jgt::core::ReadyMask) override {
        return jgt::fail(jgt::ErrorCode::CORE_003, "Fake loop only handles timers");
    }

    jgt::Result<jgt::core::TimerHandle> at(jgt::core::MonoTime deadline, jgt::core::Task task) override {
        if (refuseTimers) {
            return jgt::fail(jgt::ErrorCode::CORE_003, "Fake timer unavailable");
        }
        const Key key{deadline, nextTimer_++};
        timers_.emplace(key, std::move(task));
        return jgt::core::TimerHandle([this, key]() noexcept { timers_.erase(key); });
    }

    jgt::Result<void> post(jgt::core::Task task) override {
        task();
        return {};
    }

    jgt::Result<void> run() override { return {}; }
    void stop() noexcept override {}

    void advance(jgt::core::MonoDuration duration) {
        const auto end = now + duration;
        while (!timers_.empty() && timers_.begin()->first.first <= end) {
            auto timer = timers_.extract(timers_.begin());
            now = timer.key().first;
            timer.mapped()();
        }
        now = end;
    }

    std::size_t pending() const noexcept { return timers_.size(); }

    jgt::core::MonoTime now{};
    bool refuseTimers = false;

private:
    using Key = std::pair<jgt::core::MonoTime, unsigned>;
    std::map<Key, jgt::core::Task> timers_;
    unsigned nextTimer_ = 0;
};
