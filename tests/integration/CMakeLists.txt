find_program(JGT_LDD ldd REQUIRED)
find_program(JGT_MKTEMP mktemp REQUIRED)

add_test(NAME jgtctl_offline
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DMKTEMP=${JGT_MKTEMP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl.cmake")
add_test(NAME jgtctl_link_isolation
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DLDD=${JGT_LDD}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl-link.cmake")
set_tests_properties(jgtctl_offline jgtctl_link_isolation PROPERTIES LABELS integration TIMEOUT 20)
