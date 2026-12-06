#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

// Shared helpers for the libFuzzer harnesses. A harness reports a broken invariant with
// JGT_FUZZ_CHECK, which aborts so that libFuzzer and the corpus replay both record a failure.
#define JGT_FUZZ_CHECK(condition)                                                              \
    do {                                                                                       \
        if (!(condition)) {                                                                    \
            std::fprintf(stderr, "fuzz invariant failed: %s (%s:%d)\n", #condition, __FILE__,  \
                         __LINE__);                                                            \
            std::abort();                                                                      \
        }                                                                                      \
    } while (false)

namespace jgt::fuzz {

// Exit status for "the code under test is not built or cannot start". CTest reports it as a
// skip, so a replay never passes without exercising the code. It must differ from libFuzzer's
// error (77) and timeout (70) exit codes, or a real failure would be reported as a skip.
inline constexpr int unavailableExitCode = 78;

[[noreturn]] inline void unavailable(const char* what) noexcept {
    std::fprintf(stderr, "SKIP: %s\n", what);
    std::fflush(stderr);
    std::_Exit(unavailableExitCode);
}

inline std::string_view text(const std::uint8_t* data, std::size_t size) noexcept {
    return {reinterpret_cast<const char*>(data), size};
}

// Splits an input into a selector byte and the remaining payload.
struct Selector {
    std::uint8_t value = 0;
    std::string_view rest;
};

inline Selector select(const std::uint8_t* data, std::size_t size) noexcept {
    if (size == 0) {
        return {};
    }
    return {data[0], text(data + 1, size - 1)};
}

inline bool validUtf8(std::string_view value) noexcept {
    std::size_t i = 0;
    while (i < value.size()) {
        const auto lead = static_cast<unsigned char>(value[i]);
        std::size_t length = 0;
        std::uint32_t point = 0;
        if (lead < 0x80) {
            ++i;
            continue;
        } else if ((lead & 0xE0) == 0xC0) {
            length = 2;
            point = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            point = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            point = lead & 0x07;
        } else {
            return false;
        }
        if (value.size() - i < length) {
            return false;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(value[i + k]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            point = (point << 6) | (next & 0x3F);
        }
        constexpr std::uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
        if (point < minimum[length] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF)) {
            return false;
        }
        i += length;
    }
    return true;
}

} // namespace jgt::fuzz
