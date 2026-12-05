#pragma once

#include <jgt/core/event_loop.hpp>
#include <jgt/core/observable.hpp>

namespace jgt::core {

// The hub, event loop, upstream and its consumers share an owning thread.
template <class Topic, class Value>
class SubscriptionHub {
public:
    using Emit = std::move_only_function<Result<void>(Value)>;
    using Start = std::move_only_function<Result<Subscription>(const Topic&, Emit)>;
    using Callback = typename Observable<Value>::Callback;

    explicit SubscriptionHub(Start start, EventLoop* loop = nullptr, MonoDuration linger = {},
                             MonotonicNow now = monoNow)
        : state_(std::make_shared<State>(std::move(start), loop, linger, std::move(now))) {}

    ~SubscriptionHub() { state_->close(); }
    SubscriptionHub(const SubscriptionHub&) = delete;
    SubscriptionHub& operator=(const SubscriptionHub&) = delete;

    Revision<Value> snapshot(const Topic& topic) const {
        const auto found = state_->topics.find(topic);
        return found == state_->topics.end() ? Revision<Value>{} : found->second->values.observable().snapshot();
    }

    Result<Subscription> subscribe(const Topic& topic, Callback callback) {
        auto state = state_;
        if (state->closed || !state->start) {
            return fail(ErrorCode::CORE_003, "Subscription hub has no active upstream factory");
        }
        std::shared_ptr<Entry> entry;
        try {
            const auto existing = state->topics.find(topic);
            if (existing == state->topics.end()) {
                entry = std::make_shared<Entry>(topic);
                state->topics.emplace(entry->topic, entry);
            } else {
                entry = existing->second;
            }
            if (entry->starting) {
                return fail(ErrorCode::CORE_003, "Subscription upstream is starting");
            }

            auto observation = entry->values.observable().subscribe(std::move(callback));
            if (!observation) {
                state->discardIdle(entry);
                return std::unexpected(observation.error());
            }
            Subscription subscription([owner = std::weak_ptr(state), topicEntry = std::weak_ptr(entry),
                                       observer = std::move(*observation)]() mutable noexcept {
                observer.cancel();
                if (auto hub = owner.lock(); hub && !hub->closed) {
                    if (auto current = topicEntry.lock()) {
                        hub->release(current);
                    }
                }
            });
            ++entry->subscribers;
            ++entry->lingerGeneration;
            entry->lingerTimer.cancel();

            if (!entry->upstream) {
                auto upstream = state->connect(entry);
                if (!upstream) {
                    return std::unexpected(upstream.error());
                }
                if (state->closed) {
                    return fail(ErrorCode::CORE_003, "Subscription hub closed during startup");
                }
                entry->upstream = std::move(*upstream);
            }
            return subscription;
        } catch (const std::bad_alloc&) {
            if (entry) {
                state->discardIdle(entry);
            }
            return fail(ErrorCode::CORE_003, "Could not subscribe to topic");
        }
    }

private:
    struct Entry {
        explicit Entry(const Topic& key) : topic(key) {}

        Topic topic;
        Publisher<Value> values;
        std::size_t subscribers = 0;
        std::uint64_t lingerGeneration = 0;
        bool starting = false;
        Subscription upstream;
        TimerHandle lingerTimer;
    };

    struct State : std::enable_shared_from_this<State> {
        State(Start factory, EventLoop* eventLoop, MonoDuration delay, MonotonicNow clock)
            : start(std::move(factory)), loop(eventLoop), linger(delay),
              now(clock ? std::move(clock) : MonotonicNow(monoNow)) {}

        Result<Subscription> connect(const std::shared_ptr<Entry>& entry) {
            entry->starting = true;
            auto upstream = [&]() noexcept -> Result<Subscription> {
                try {
                    return start(entry->topic, [topic = std::weak_ptr(entry)](Value value) -> Result<void> {
                        if (auto current = topic.lock(); current && (current->starting || current->upstream)) {
                            return current->values.publish(std::move(value));
                        }
                        return {};
                    });
                } catch (...) {
                    return fail(ErrorCode::CORE_001, "Subscription upstream callback threw");
                }
            }();
            entry->starting = false;
            if (upstream && !*upstream) {
                return fail(ErrorCode::CORE_003, "Subscription upstream returned an empty handle");
            }
            return upstream;
        }

        void remove(const std::shared_ptr<Entry>& entry) noexcept {
            const auto found = topics.find(entry->topic);
            if (found != topics.end() && found->second == entry) {
                topics.erase(found);
                entry->lingerTimer.cancel();
                entry->upstream.cancel();
            }
        }

        void discardIdle(const std::shared_ptr<Entry>& entry) noexcept {
            if (entry->subscribers == 0 && !entry->upstream) {
                remove(entry);
            }
        }

        void release(const std::shared_ptr<Entry>& entry) noexcept {
            if (--entry->subscribers != 0) {
                return;
            }
            if (entry->upstream && loop && linger > MonoDuration::zero()) {
                try {
                    const auto generation = entry->lingerGeneration;
                    auto timer = loop->at(deadlineAfter(linger, now()),
                        [owner = this->weak_from_this(), topic = std::weak_ptr(entry), generation] {
                            auto hub = owner.lock();
                            auto current = topic.lock();
                            if (hub && current && current->subscribers == 0 &&
                                current->lingerGeneration == generation) {
                                hub->remove(current);
                            }
                        });
                    if (timer) {
                        entry->lingerTimer = std::move(*timer);
                        return;
                    }
                } catch (...) {
                    // Failure to arm a linger timer releases the upstream immediately.
                }
            }
            remove(entry);
        }

        void close() noexcept {
            closed = true;
            while (!topics.empty()) {
                auto entry = topics.begin()->second;
                remove(entry);
            }
        }

        Start start;
        EventLoop* loop;
        MonoDuration linger;
        MonotonicNow now;
        std::map<Topic, std::shared_ptr<Entry>> topics;
        bool closed = false;
    };

    std::shared_ptr<State> state_;
};

} // namespace jgt::core
