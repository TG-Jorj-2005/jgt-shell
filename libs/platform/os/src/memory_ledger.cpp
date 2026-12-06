#include <jgt/os/memory_ledger.hpp>

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace jgt::os {

struct MemoryLedger::State {
    explicit State(std::size_t maximum) : limit(maximum) {}

    bool resize(std::size_t previous, std::size_t next) noexcept {
        // An inconsistent ledger cannot safely enforce the process's memory budget.
        // SIGABRT reaches the shell's crash marker handler without allocating or unwinding.
        if (previous > used || used > peak || peak > limit) std::abort();
        const auto remaining = used - previous;
        if (next > limit - remaining) {
            return false;
        }
        used = remaining + next;
        peak = std::max(peak, used);
        return true;
    }

    std::mutex mutex;
    const std::size_t limit;
    std::size_t used = 0;
    std::size_t peak = 0;
};

MemoryLedger::MemoryLedger(std::size_t byteLimit) : state_(std::make_shared<State>(byteLimit)) {}

Result<MemoryLedger::Reservation> MemoryLedger::reserve(std::size_t bytes) const {
    const std::scoped_lock lock(state_->mutex);
    if (!state_->resize(0, bytes)) {
        return fail(ErrorCode::RES_002, "Memory reservation exceeds aggregate budget");
    }
    return Reservation(state_, bytes);
}

std::size_t MemoryLedger::used() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return state_->used;
}

std::size_t MemoryLedger::peak() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return state_->peak;
}

std::size_t MemoryLedger::limit() const noexcept {
    return state_->limit;
}

MemoryLedger::Reservation::~Reservation() {
    reset();
}

MemoryLedger::Reservation::Reservation(Reservation&& other) noexcept
    : state_(std::move(other.state_)), bytes_(std::exchange(other.bytes_, 0)) {}

MemoryLedger::Reservation& MemoryLedger::Reservation::operator=(Reservation&& other) noexcept {
    if (this != &other) {
        reset();
        state_ = std::move(other.state_);
        bytes_ = std::exchange(other.bytes_, 0);
    }
    return *this;
}

Result<void> MemoryLedger::Reservation::resize(std::size_t bytes) {
    if (!state_) {
        return fail(ErrorCode::CORE_003, "Memory reservation is inactive");
    }
    const std::scoped_lock lock(state_->mutex);
    if (!state_->resize(bytes_, bytes)) {
        return fail(ErrorCode::RES_002, "Memory reservation exceeds aggregate budget");
    }
    bytes_ = bytes;
    return {};
}

void MemoryLedger::Reservation::reset() noexcept {
    if (auto state = std::exchange(state_, {})) {
        const std::scoped_lock lock(state->mutex);
        state->resize(std::exchange(bytes_, 0), 0);
    }
}

} // namespace jgt::os
