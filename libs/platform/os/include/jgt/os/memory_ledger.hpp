#pragma once

#include <cstddef>
#include <memory>

#include <jgt/core/result.hpp>

namespace jgt::os {

class MemoryLedger {
    struct State;

public:
    class Reservation {
    public:
        Reservation() = default;
        ~Reservation();
        Reservation(Reservation&& other) noexcept;
        Reservation& operator=(Reservation&& other) noexcept;

        Result<void> resize(std::size_t bytes);
        std::size_t bytes() const noexcept { return bytes_; }
        void reset() noexcept;

    private:
        friend class MemoryLedger;
        Reservation(std::shared_ptr<State> state, std::size_t bytes)
            : state_(std::move(state)), bytes_(bytes) {}
        std::shared_ptr<State> state_;
        std::size_t bytes_ = 0;
    };

    explicit MemoryLedger(std::size_t byteLimit);
    Result<Reservation> reserve(std::size_t bytes) const;
    std::size_t used() const noexcept;
    std::size_t peak() const noexcept;
    std::size_t limit() const noexcept;

private:
    // Copies share one aggregate budget.
    std::shared_ptr<State> state_;
};

} // namespace jgt::os
