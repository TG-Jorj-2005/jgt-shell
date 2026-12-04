#pragma once

#include <expected>
#include <optional>
#include <string_view>

#include <jgt/core/error_codes.hpp>

namespace jgt {

enum class ErrorOutcome { Unspecified, NotApplied, DurabilityUncertain };

struct Error {
    ErrorCode code;
    // Use fixed, diagnostic-safe text with static storage duration.
    std::string_view message;
    std::optional<int> systemError = {};
    ErrorOutcome outcome = ErrorOutcome::Unspecified;
};

template <class T>
using Result = std::expected<T, Error>;

inline std::unexpected<Error> fail(ErrorCode code, std::string_view message,
                                   std::optional<int> systemError = {},
                                   ErrorOutcome outcome = ErrorOutcome::Unspecified) noexcept {
    return std::unexpected(Error{code, message, systemError, outcome});
}

} // namespace jgt
