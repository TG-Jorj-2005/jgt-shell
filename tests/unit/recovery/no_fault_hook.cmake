file(STRINGS "${SHELL}" hook LIMIT_COUNT 1 REGEX "JGT_FAULT|startup-abort|crash-after-ready|hang-main-loop")
if(hook)
    message(FATAL_ERROR "The shell includes a test-only fault hook")
endif()
