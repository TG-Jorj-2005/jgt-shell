#pragma once

#include <unistd.h>
#include <utility>

namespace jgt::os {

class UniqueFd {
public:
    explicit UniqueFd(int fd = -1) noexcept : fd_(fd) {}
    ~UniqueFd() { reset(); }

    UniqueFd(UniqueFd&& other) noexcept : fd_(other.release()) {}
    UniqueFd& operator=(UniqueFd&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    int get() const noexcept { return fd_; }
    explicit operator bool() const noexcept { return fd_ >= 0; }
    int release() noexcept { return std::exchange(fd_, -1); }

    void reset(int replacement = -1) noexcept {
        if (replacement != fd_ && fd_ >= 0) {
            // Linux releases the descriptor even when close reports EINTR.
            ::close(fd_);
        }
        fd_ = replacement;
    }

private:
    int fd_;
};

} // namespace jgt::os
