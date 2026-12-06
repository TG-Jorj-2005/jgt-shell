# Fails if a production-style artifact contains the test-only fault hooks (Task 4, R2).
# FILES: artifacts compiled without JGT_FAULT_INJECTION. CONTROL (optional): an artifact compiled
# with the hooks, which must match, so the pattern is never vacuous.
set(pattern "JGT_FAULT|startup-abort|crash-after-ready|hang-main-loop|provider-failure|runtime-memory-pressure|audio-backoff-ms=")
foreach(file IN LISTS FILES)
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "Missing artifact ${file}")
    endif()
    file(STRINGS "${file}" hook LIMIT_COUNT 1 REGEX "${pattern}")
    if(hook)
        message(FATAL_ERROR "${file} includes a test-only fault hook")
    endif()
endforeach()
if(CONTROL)
    file(STRINGS "${CONTROL}" hook LIMIT_COUNT 1 REGEX "${pattern}")
    if(NOT hook)
        message(FATAL_ERROR "Control ${CONTROL} lacks the fault hooks: the check would be vacuous")
    endif()
endif()
