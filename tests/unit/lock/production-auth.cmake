execute_process(
    COMMAND "${CMAKE_COMMAND}" --preset release -B "${BUILD_DIR}" -DBUILD_TESTING=OFF
    WORKING_DIRECTORY "${SOURCE_DIR}"
    COMMAND_ERROR_IS_FATAL ANY)
load_cache("${BUILD_DIR}" READ_WITH_PREFIX production_ CMAKE_BUILD_TYPE JGT_LOCK_TEST_AUTH)
if(NOT production_CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT production_JGT_LOCK_TEST_AUTH STREQUAL "OFF")
    message(FATAL_ERROR "The release preset must set JGT_LOCK_TEST_AUTH=OFF")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target jgt-lock
    COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${BUILD_DIR}/apps/lock/jgt-lock" marker REGEX "JGT_LOCK_TEST_PASSWORD_FILE" LIMIT_COUNT 1)
if(marker)
    message(FATAL_ERROR "The production locker contains the test authenticator marker")
endif()
