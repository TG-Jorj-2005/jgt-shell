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

# Test-only hooks are refused outside a single-config Debug build (Task 4, R8). A multi-config
# generator could otherwise build a Release locker or shell that still carries them.
foreach(attempt IN ITEMS "release-fault" "release-lock" "multi-config-fault" "multi-config-lock")
    set(generator Ninja)
    set(options -DCMAKE_BUILD_TYPE=Release)
    if(attempt MATCHES "^multi-config")
        set(generator "Ninja Multi-Config")
        set(options -DCMAKE_BUILD_TYPE=Debug)
    endif()
    if(attempt MATCHES "fault$")
        list(APPEND options -DJGT_FAULT_INJECTION=ON)
        set(expected "JGT_FAULT_INJECTION requires a single-config Debug build")
    else()
        list(APPEND options -DJGT_LOCK_TEST_AUTH=ON)
        set(expected "JGT_LOCK_TEST_AUTH requires a single-config Debug build")
    endif()
    file(REMOVE_RECURSE "${BUILD_DIR}-${attempt}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_DIR}" -B "${BUILD_DIR}-${attempt}" -G "${generator}"
            -DBUILD_TESTING=OFF ${options}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    file(REMOVE_RECURSE "${BUILD_DIR}-${attempt}")
    if(result EQUAL 0)
        message(FATAL_ERROR "${attempt}: the configuration with a test-only hook was accepted")
    endif()
    string(REPLACE "\n" " " output "${output}")
    if(NOT output MATCHES "${expected}")
        message(FATAL_ERROR "${attempt}: configuration failed for another reason: ${output}")
    endif()
endforeach()
