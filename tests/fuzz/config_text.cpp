// The config file and the shortcut chords are user-editable text read on every reload.
// The harness checks that validation is deterministic and never throws, and that chord
// normalization is idempotent: a normalized chord normalizes to itself.

#include <jgt/config/config.hpp>
#include <jgt/config/shortcuts.hpp>

#include "fuzz_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, input] = jgt::fuzz::select(data, size);
    if (selector & 1) {
        if (const auto chord = jgt::config::normalizeShortcut(input)) {
            const auto again = jgt::config::normalizeShortcut(*chord);
            JGT_FUZZ_CHECK(again && *again == *chord);
            JGT_FUZZ_CHECK(jgt::fuzz::validUtf8(*chord));
        }
        return 0;
    }
    const auto first = jgt::config::validate(input);
    const auto second = jgt::config::validate(input);
    JGT_FUZZ_CHECK(first.valid() == second.valid());
    JGT_FUZZ_CHECK(first.issues.size() == second.issues.size());
    return 0;
}
