// Launcher queries reach the calculator on every keystroke. The harness checks that any
// accepted expression produces a short, non-empty, printable ASCII result.

#include <jgt/launcher/calculator.hpp>

#include "fuzz_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto result = jgt::launcher::evaluateCalculator(jgt::fuzz::text(data, size));
    if (!result) {
        return 0;
    }
    JGT_FUZZ_CHECK(!result->empty() && result->size() <= 64);
    for (const char c : *result) {
        JGT_FUZZ_CHECK(c > ' ' && c < 127);
    }
    return 0;
}
