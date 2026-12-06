// /proc/pressure/memory and /proc/meminfo drive the adaptive resource policy. The harness
// checks that the parsers accept only finite percentages and consistent memory totals.

#include <cmath>

#include <jgt/os/memory_pressure.hpp>

#include "fuzz_support.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto input = jgt::fuzz::text(data, size);
    if (const auto avg10 = jgt::os::parsePsiSomeAvg10(input)) {
        JGT_FUZZ_CHECK(std::isfinite(*avg10) && *avg10 >= 0.0 && *avg10 <= 100.0);
    }
    // The cumulative stall total only needs to parse without overflow; the filter tolerates resets.
    (void)jgt::os::parsePsiSomeTotal(input);
    if (const auto info = jgt::os::parseMemoryInfo(input)) {
        JGT_FUZZ_CHECK(info->totalBytes > 0);
        JGT_FUZZ_CHECK(!info->availableBytes || *info->availableBytes <= info->totalBytes);
    }
    return 0;
}
