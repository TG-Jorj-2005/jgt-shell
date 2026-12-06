file(STRINGS "${BINARY}" marker REGEX "JGT_LOCK_TEST_PASSWORD_FILE" LIMIT_COUNT 1)
if(marker)
    message(FATAL_ERROR "The production locker contains the test authenticator marker")
endif()
