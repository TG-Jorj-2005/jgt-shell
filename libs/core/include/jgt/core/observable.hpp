#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>

#include <jgt/core/result.hpp>
#include <jgt/core/subscription.hpp>

namespace jgt::core {

enum class Availability { Unknown, Available, Unavailable };

template <class T>
struct Revision {
    std::uint64_t number = 0;
    Availability availability = Availability::Unknown;
    std::shared_ptr<const T> value;
};

template <class T>
class Publisher;

// All reads, notifications and subscription changes belong to the owning loop thread.
template <class T>
class Observable {
public:
    using Callback = std::move_only_function<void(const Revision<T>&)>;

    Revision<T> snapshot() const { return state_->current; }

    Result<Subscription> subscribe(Callback callback) const {
        if (!callback) {
            return fail(ErrorCode::CORE_003, "Missing observable callback");
        }
        try {
            const auto id = state_->nextId++;
            Subscription handle([state = std::weak_ptr(state_), id]() noexcept {
                if (auto owner = state.lock()) {
                    owner->callbacks.erase(id);
                }
            });
            state_->callbacks.emplace(id, std::make_shared<Observer>(
                Observer{state_->current.number, std::move(callback)}));
            return handle;
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not subscribe to observable");
        }
    }

private:
    struct Observer {
        std::uint64_t afterRevision;
        Callback callback;
    };
    struct State {
        Revision<T> current;
        std::deque<Revision<T>> pending;
        std::map<std::uint64_t, std::shared_ptr<Observer>> callbacks;
        std::uint64_t nextId = 1;
        bool dispatching = false;
    };
    friend class Publisher<T>;

    Observable() : state_(std::make_shared<State>()) {}
    std::shared_ptr<State> state_;
};

template <class T>
class Publisher {
public:
    Publisher() = default;
    Publisher(const Publisher&) = delete;
    Publisher& operator=(const Publisher&) = delete;

    const Observable<T>& observable() const noexcept { return view_; }

    Result<void> publish(std::shared_ptr<const T> value,
                         Availability availability = Availability::Available) {
        if ((availability == Availability::Available) != static_cast<bool>(value)) {
            return fail(ErrorCode::CORE_003, "Observable availability and payload disagree");
        }
        auto state = view_.state_;
        if (state->pending.size() >= 256) {
            return fail(ErrorCode::CORE_003, "Observable publication queue is full");
        }

        Revision<T> revision{state->current.number + 1, availability, std::move(value)};
        try {
            state->pending.push_back(revision);
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not queue observable revision");
        }
        state->current = std::move(revision);
        if (state->dispatching) {
            return {};
        }

        state->dispatching = true;
        bool callbackFailed = false;
        while (!state->pending.empty()) {
            auto committed = std::move(state->pending.front());
            state->pending.pop_front();
            std::uint64_t id = 0;
            while (true) {
                const auto next = state->callbacks.upper_bound(id);
                if (next == state->callbacks.end()) {
                    break;
                }
                id = next->first;
                auto observer = next->second;
                if (observer->afterRevision >= committed.number) {
                    break;
                }
                try {
                    observer->callback(committed);
                } catch (...) {
                    callbackFailed = true;
                }
            }
        }
        state->dispatching = false;
        if (callbackFailed) {
            return fail(ErrorCode::CORE_001, "Observable callback failed");
        }
        return {};
    }

    Result<void> publish(T value) {
        try {
            return publish(std::make_shared<const T>(std::move(value)));
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not allocate observable snapshot");
        }
    }

private:
    Observable<T> view_;
};

} // namespace jgt::core
