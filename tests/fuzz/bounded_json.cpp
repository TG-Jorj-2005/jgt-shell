// BoundedJson is the DOM builder behind the IPC, niri and pw-dump readers. The harness checks
// that an accepted document respects the depth and node limits, is valid JSON for nlohmann's
// own parser, and survives a serialization round trip under the same limits.

#include <jgt/core/detail/bounded_json.hpp>

#include "fuzz_support.hpp"

namespace {

using Json = nlohmann::json;

std::size_t nesting(const Json& value) {
    if (!value.is_structured()) {
        return 0;
    }
    std::size_t deepest = 0;
    for (const auto& child : value) {
        deepest = std::max(deepest, nesting(child));
    }
    return deepest + 1;
}

std::size_t nodes(const Json& value) {
    std::size_t count = 1;
    if (value.is_structured()) {
        for (const auto& child : value) {
            count += nodes(child);
        }
    }
    return count;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, input] = jgt::fuzz::select(data, size);
    const std::size_t depth = selector % 16;
    const std::size_t limit = 1 + (static_cast<std::size_t>(selector) >> 4) * 64;
    const auto parsed = jgt::core::detail::BoundedJson::parse(input, depth, limit);
    if (!parsed) {
        return 0;
    }
    JGT_FUZZ_CHECK(nesting(*parsed) <= depth);
    JGT_FUZZ_CHECK(nodes(*parsed) <= limit);
    JGT_FUZZ_CHECK(Json::accept(input.begin(), input.end()));
    // Strings were validated as UTF-8 by the lexer, so strict serialization cannot throw.
    const auto encoded = parsed->dump(-1, ' ', false, Json::error_handler_t::strict);
    const auto again = jgt::core::detail::BoundedJson::parse(encoded, depth, limit);
    JGT_FUZZ_CHECK(again && *again == *parsed);
    return 0;
}
