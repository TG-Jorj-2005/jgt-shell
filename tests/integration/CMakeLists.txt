find_program(JGT_LDD ldd REQUIRED)
find_program(JGT_MKTEMP mktemp REQUIRED)

add_test(NAME jgtctl_offline
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DMKTEMP=${JGT_MKTEMP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl.cmake")
add_test(NAME jgtctl_link_isolation
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DLDD=${JGT_LDD}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl-link.cmake")
set_tests_properties(jgtctl_offline jgtctl_link_isolation PROPERTIES LABELS integration TIMEOUT 20)

add_executable(jgt_wayland_smoke wayland_smoke.cpp)
target_link_libraries(jgt_wayland_smoke PRIVATE jgt_platform_wayland jgt_diagnostics)
jgt_set_warnings(jgt_wayland_smoke)
jgt_enable_sanitizers(jgt_wayland_smoke)
add_test(NAME wayland_smoke
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh" $<TARGET_FILE:jgt_wayland_smoke>)
set_tests_properties(wayland_smoke PROPERTIES LABELS "integration;wayland"
    SKIP_RETURN_CODE 77 TIMEOUT 20)
