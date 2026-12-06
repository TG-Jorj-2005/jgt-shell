#pragma once

#include <chrono>
#include <cstddef>
#include <string_view>

namespace jgt::lock {

class Password {
public:
    static constexpr std::size_t capacity = 1024; // Includes the PAM conversation terminator.

    Password() noexcept;
    ~Password();
    Password(const Password&) = delete;
    Password& operator=(const Password&) = delete;

    [[nodiscard]] bool available() const { return bytes_ != nullptr; }
    [[nodiscard]] std::size_t size() const { return size_; }
    [[nodiscard]] const char* data() const { return bytes_; }
    [[nodiscard]] char* tail() { return bytes_ + size_; }
    [[nodiscard]] std::size_t remaining() const { return capacity - size_ - 1; }
    bool commit(std::size_t length);
    void eraseLast();
    void clear();

private:
    char* bytes_ = nullptr;
    std::size_t size_ = 0;
};

constexpr bool validService(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

class Backoff {
public:
    std::chrono::seconds failure() {
        const auto delay = std::chrono::seconds(1 << exponent_);
        if (exponent_ < 3) {
            ++exponent_;
        }
        return delay;
    }

private:
    unsigned exponent_ = 0;
};

} // namespace jgt::lock
