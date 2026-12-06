include(Catch)
find_package(Fontconfig REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_TEST_WEBP REQUIRED IMPORTED_TARGET libwebp)
pkg_check_modules(JGT_TEST_SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)

add_executable(jgt_unit_tests
    core/error_catalogue.cpp
    core/module.cpp
    core/resource_policy.cpp
    core/subscription_hub.cpp
    core/token_bucket.cpp
    diagnostics/logger.cpp
    recovery/recovery.cpp
    extensions/widgets.cpp
    launcher/applications.cpp
    launcher/calculator.cpp
    launcher/desktop_entry.cpp
    launcher/emoji.cpp
    launcher/windows.cpp
    os/atomic_file.cpp
    os/event_loop.cpp
    os/memory_pressure.cpp
    os/worker_pool.cpp
    os/xdg.cpp
    services/clipboard.cpp
    services/power.cpp
    services/notifications.cpp
    config/config.cpp
    theme/theme.cpp
    ipc/ipc.cpp
    wayland/checks.cpp
    gles/batch.cpp
    gles/vendor_pin.cpp
    engine/images.cpp
    engine/scene.cpp
    engine/text.cpp
    desktop/views.cpp
    desktop/control_center.cpp
    shell/allocator.cpp
    shell/inspector.cpp
    shell/egl_vendor.cpp
)
target_link_libraries(jgt_unit_tests PRIVATE
    jgt_core jgt_diagnostics jgt_recovery jgt_platform_os jgt_config jgt_theme jgt_ipc jgt_platform_wayland
    jgt_render_gles jgt_engine jgt_desktop jgt_extensions jgt_services
    jgt_services_clipboard jgt_services_launcher
    Catch2::Catch2WithMain Fontconfig::Fontconfig
    PNG::PNG JPEG::JPEG PkgConfig::JGT_TEST_WEBP PkgConfig::JGT_TEST_SYSTEMD jgt_shell_egl_vendor
)
target_include_directories(jgt_unit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/services"
    "${PROJECT_SOURCE_DIR}/apps/shell"
    "${PROJECT_SOURCE_DIR}/libs/platform/wayland/src"
    "${PROJECT_SOURCE_DIR}/backends/rendering/opengles/src")
get_target_property(jgt_logger_definitions jgt_diagnostics COMPILE_DEFINITIONS)
if("JGT_HAVE_JOURNALD=1" IN_LIST jgt_logger_definitions)
    target_compile_definitions(jgt_unit_tests PRIVATE JGT_TEST_JOURNALD=1)
    target_link_options(jgt_unit_tests PRIVATE "LINKER:--wrap=sd_journal_send")
endif()
jgt_set_warnings(jgt_unit_tests)
jgt_enable_sanitizers(jgt_unit_tests)
catch_discover_tests(jgt_unit_tests PROPERTIES LABELS unit TIMEOUT 20)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME error_catalogue_documentation
    COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/core/error_catalogue.py"
            "${PROJECT_SOURCE_DIR}/libs/core/error_catalogue.json" "${PROJECT_SOURCE_DIR}/TROUBLESHOOTING.md")
set_tests_properties(error_catalogue_documentation PROPERTIES LABELS unit TIMEOUT 20)
if(NOT JGT_SANITIZERS)
    target_compile_definitions(jgt_unit_tests PRIVATE JGT_TEST_LOGGER_HEAP=1)
endif()
foreach(check IN ITEMS deterministic frozen_bytes provenance invariants)
    add_test(NAME "theme_builtin_${check}"
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/theme/builtins.py"
            "BuiltinTests.test_${check}")
    set_tests_properties("theme_builtin_${check}" PROPERTIES LABELS unit TIMEOUT 20)
endforeach()
add_test(NAME launcher_emoji_table
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/launcher/emoji_table.py")
set_tests_properties(launcher_emoji_table PROPERTIES LABELS unit TIMEOUT 20)

# The allocation test replaces the global operator new to count heap allocations per frame.
# Sanitizer runtimes own operator new (TSan links its own definition), so the count is only
# meaningful, and the test is only built, without sanitizers. Debug, release and Clang run it.
if(NOT JGT_SANITIZERS)
    add_executable(jgt_gles_allocation_tests gles/allocations.cpp)
    target_link_libraries(jgt_gles_allocation_tests PRIVATE jgt_render_gles Catch2::Catch2WithMain)
    target_include_directories(jgt_gles_allocation_tests PRIVATE
        "${PROJECT_SOURCE_DIR}/backends/rendering/opengles/src")
    jgt_set_warnings(jgt_gles_allocation_tests)
    catch_discover_tests(jgt_gles_allocation_tests PROPERTIES LABELS unit TIMEOUT 20)
endif()

add_executable(jgt_niri_protocol_tests niri/protocol.cpp)
target_link_libraries(jgt_niri_protocol_tests PRIVATE jgt_compositor_niri Catch2::Catch2WithMain)
target_include_directories(jgt_niri_protocol_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/backends/compositors/niri/src")
jgt_set_warnings(jgt_niri_protocol_tests)
jgt_enable_sanitizers(jgt_niri_protocol_tests)
catch_discover_tests(jgt_niri_protocol_tests PROPERTIES LABELS unit TIMEOUT 20)

add_executable(jgt_niri_adapter_tests niri/adapter.cpp)
target_link_libraries(jgt_niri_adapter_tests PRIVATE
    jgt_compositor_niri jgt_platform_os Catch2::Catch2WithMain)
jgt_set_warnings(jgt_niri_adapter_tests)
jgt_enable_sanitizers(jgt_niri_adapter_tests)
catch_discover_tests(jgt_niri_adapter_tests PROPERTIES LABELS integration TIMEOUT 20)

add_executable(jgt_process_test_child os/process_child.cpp)
jgt_set_warnings(jgt_process_test_child)

add_executable(jgt_audio_tests os/process.cpp services/audio.cpp)
target_link_libraries(jgt_audio_tests PRIVATE jgt_services_audio jgt_platform_os Catch2::Catch2WithMain)
target_include_directories(jgt_audio_tests PRIVATE "${PROJECT_SOURCE_DIR}/services/audio/src")
target_compile_definitions(jgt_audio_tests PRIVATE
    JGT_AUDIO_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/services/fixtures/pw_dump.json"
    JGT_PROCESS_TEST_CHILD="$<TARGET_FILE:jgt_process_test_child>")
add_dependencies(jgt_audio_tests jgt_process_test_child)
jgt_set_warnings(jgt_audio_tests)
jgt_enable_sanitizers(jgt_audio_tests)
catch_discover_tests(jgt_audio_tests PROPERTIES LABELS unit TIMEOUT 20)

target_sources(jgt_unit_tests PRIVATE services/tray.cpp)
target_sources(jgt_unit_tests PRIVATE services/media.cpp)
target_sources(jgt_unit_tests PRIVATE services/network_bluetooth.cpp)

target_sources(jgt_unit_tests PRIVATE desktop/t6c.cpp desktop/launcher.cpp desktop/style.cpp desktop/list_panel.cpp)

# The supervision unit compiled as release builds compile it, without the fault hooks, in every
# configuration. Fault builds also check the shell itself as a positive control.
find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_TEST_NOTIFY REQUIRED IMPORTED_TARGET libsystemd)
add_library(jgt_supervision_production OBJECT "${PROJECT_SOURCE_DIR}/apps/shell/supervision.cpp")
target_link_libraries(jgt_supervision_production PRIVATE
    jgt_core jgt_diagnostics jgt_platform_os jgt_recovery PkgConfig::JGT_TEST_NOTIFY)
jgt_set_warnings(jgt_supervision_production)
if(JGT_FAULT_INJECTION)
    set(jgt_no_fault_files "$<TARGET_OBJECTS:jgt_supervision_production>")
    set(jgt_no_fault_control "-DCONTROL=$<TARGET_FILE:jgt-shell>")
else()
    set(jgt_no_fault_files "$<TARGET_OBJECTS:jgt_supervision_production>;$<TARGET_FILE:jgt-shell>")
    set(jgt_no_fault_control "")
endif()
add_test(NAME shell_no_fault_hook
    COMMAND "${CMAKE_COMMAND}" "-DFILES=${jgt_no_fault_files}" ${jgt_no_fault_control}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/recovery/no_fault_hook.cmake")
set_tests_properties(shell_no_fault_hook PROPERTIES LABELS unit TIMEOUT 20)

add_executable(jgt_lock_unit_tests lock/password.cpp "${PROJECT_SOURCE_DIR}/apps/lock/password.cpp")
target_include_directories(jgt_lock_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/apps/lock")
target_link_libraries(jgt_lock_unit_tests PRIVATE Catch2::Catch2WithMain)
jgt_set_warnings(jgt_lock_unit_tests)
jgt_enable_sanitizers(jgt_lock_unit_tests)
catch_discover_tests(jgt_lock_unit_tests DISCOVERY_MODE PRE_TEST PROPERTIES LABELS unit TIMEOUT 20)

add_test(NAME lock_production_auth_only COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/lock-production"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/lock/production-auth.cmake")
set_tests_properties(lock_production_auth_only PROPERTIES LABELS unit TIMEOUT 240)
