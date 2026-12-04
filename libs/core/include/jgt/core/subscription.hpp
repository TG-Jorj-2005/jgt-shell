#pragma once

#include <functional>
#include <utility>

namespace jgt::core {

using Task = std::move_only_function<void()>;

class Subscription {
public:
    Subscription() = default;
    explicit Subscription(std::move_only_function<void() noexcept> cancel)
        : cancel_(std::move(cancel)) {}

    ~Subscription() { cancel(); }
    Subscription(Subscription&& other) noexcept : cancel_(std::exchange(other.cancel_, {})) {}
    Subscription& operator=(Subscription&& other) noexcept {
        if (this != &other) {
            cancel();
            cancel_ = std::exchange(other.cancel_, {});
        }
        return *this;
    }

    void cancel() noexcept {
        if (auto cancel = std::exchange(cancel_, {})) {
            cancel();
        }
    }

    explicit operator bool() const noexcept { return static_cast<bool>(cancel_); }

private:
    std::move_only_function<void() noexcept> cancel_;
};

} // namespace jgt::core
