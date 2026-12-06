// Notification bodies are markup from any session-bus client. The harness checks that the
// plain-text conversion stays within its byte limit as valid UTF-8, and that truncation always
// returns a prefix on a code-point boundary.

#include "fuzz_support.hpp"
#include "notifications/model.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, input] = jgt::fuzz::select(data, size);
    namespace notifications = jgt::services::notifications;
    const std::size_t limit = selector;
    const auto truncated = notifications::truncateText(input, limit);
    JGT_FUZZ_CHECK(truncated.size() <= limit && input.starts_with(truncated));
    if (jgt::fuzz::validUtf8(input)) {
        JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(truncated));
    }
    if (notifications::validText(input, limit)) {
        JGT_FUZZ_CHECK(input.size() <= limit && jgt::fuzz::validUtf8(input));
    }
    if (const auto body = notifications::plainBody(input)) {
        JGT_FUZZ_CHECK(body->size() <= notifications::maxBodyBytes);
        JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(*body));
    }
    return 0;
}
