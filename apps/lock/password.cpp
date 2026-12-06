#include "password.hpp"

#include <string.h>
#include <sys/mman.h>

namespace jgt::lock {

Password::Password() noexcept {
    void* mapping = mmap(nullptr, capacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
        return;
    }
    // A fork must never carry a copy of the UI password into the PAM process, and the buffer must
    // never reach swap or a core dump. Without all three protections the buffer is unavailable and
    // the locker refuses to start (JGT-LOCK-004) before it requests the session lock.
    if (madvise(mapping, capacity, MADV_DONTFORK) < 0 ||
        madvise(mapping, capacity, MADV_DONTDUMP) < 0 ||
        mlock(mapping, capacity) < 0) {
        munmap(mapping, capacity);
        return;
    }
    bytes_ = static_cast<char*>(mapping);
}

Password::~Password() {
    if (bytes_) {
        clear();
        munmap(bytes_, capacity);
    }
}

bool Password::commit(std::size_t length) {
    if (length > remaining()) {
        return false;
    }
    size_ += length;
    bytes_[size_] = '\0';
    return true;
}

void Password::eraseLast() {
    if (size_ == 0) {
        return;
    }
    const auto previous = size_;
    do {
        --size_;
    } while (size_ != 0 && (static_cast<unsigned char>(bytes_[size_]) & 0xC0) == 0x80);
    explicit_bzero(tail(), previous - size_);
}

void Password::clear() {
    if (bytes_) {
        explicit_bzero(bytes_, capacity);
    }
    size_ = 0;
}

} // namespace jgt::lock
