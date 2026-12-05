#pragma once

#include <cstddef>
#include <string_view>

namespace jgt::launcher::detail {

constexpr bool asciiDigit(char ch) noexcept { return ch >= '0' && ch <= '9'; }
constexpr bool asciiLetter(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}
constexpr char asciiLower(char ch) noexcept {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

constexpr bool utf8Continuation(char ch) noexcept {
    return (static_cast<unsigned char>(ch) & 0xC0u) == 0x80u;
}

inline bool validUtf8(std::string_view text) noexcept {
    for (std::size_t offset = 0; offset < text.size();) {
        const auto first = static_cast<unsigned char>(text[offset++]);
        if (first < 0x80) {
            if (first == 0) return false;
            continue;
        }
        if (first < 0xC2 || first > 0xF4) return false;
        const std::size_t continuationCount = first < 0xE0 ? 1 : first < 0xF0 ? 2 : 3;
        if (text.size() - offset < continuationCount) return false;
        const auto second = static_cast<unsigned char>(text[offset]);
        if ((first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0) ||
            (first == 0xF0 && second < 0x90) || (first == 0xF4 && second >= 0x90))
            return false;
        for (std::size_t i = 0; i < continuationCount; ++i) {
            if (!utf8Continuation(text[offset++])) return false;
        }
    }
    return true;
}

} // namespace jgt::launcher::detail
