find_program(JGT_LDD ldd REQUIRED)
find_program(JGT_MKTEMP mktemp REQUIRED)

add_test(NAME jgtctl_offline
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DMKTEMP=${JGT_MKTEMP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl.cmake")
add_test(NAME jgtctl_link_isolation
    COMMAND "${CMAKE_COMMAND}" "-DJGTCTL=$<TARGET_FILE:jgtctl>" "-DLDD=${JGT_LDD}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl-link.cmake")
set_tests_properties(jgtctl_offline jgtctl_link_isolation PROPERTIES LABELS integration TIMEOUT 20)
add_test(NAME jgtctl_report_privacy
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl_report.py" $<TARGET_FILE:jgtctl>)
set_tests_properties(jgtctl_report_privacy PROPERTIES LABELS integration TIMEOUT 30)

if(NOT JGT_SANITIZERS)
    add_library(jgt_storage_fault SHARED storage_fault.cpp)
    target_link_libraries(jgt_storage_fault PRIVATE ${CMAKE_DL_LIBS})
    jgt_set_warnings(jgt_storage_fault)
    foreach(mode IN ITEMS report interrupt)
        add_test(NAME "storage_fault_${mode}" COMMAND "${Python3_EXECUTABLE}" -E -B
            "${CMAKE_CURRENT_SOURCE_DIR}/storage_faults.py" "${mode}" $<TARGET_FILE:jgt_storage_fault>
            --jgtctl $<TARGET_FILE:jgtctl>)
        set_tests_properties("storage_fault_${mode}" PROPERTIES LABELS "integration;fault" TIMEOUT 45)
    endforeach()
    foreach(mode IN ITEMS enospc eacces)
        add_test(NAME "storage_fault_${mode}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/storage_faults.py" "${mode}"
            $<TARGET_FILE:jgt_storage_fault> --shell $<TARGET_FILE:jgt-shell>)
        set_tests_properties("storage_fault_${mode}" PROPERTIES LABELS "integration;wayland;fault"
            SKIP_RETURN_CODE 77 TIMEOUT 90)
    endforeach()
endif()

add_subdirectory(dbus)

add_executable(jgt_wayland_smoke wayland_smoke.cpp)
target_link_libraries(jgt_wayland_smoke PRIVATE jgt_platform_wayland jgt_diagnostics)
jgt_set_warnings(jgt_wayland_smoke)
jgt_enable_sanitizers(jgt_wayland_smoke)
add_test(NAME wayland_smoke
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh" $<TARGET_FILE:jgt_wayland_smoke>)
set_tests_properties(wayland_smoke PROPERTIES LABELS "integration;wayland"
    SKIP_RETURN_CODE 77 TIMEOUT 20)

find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_TEST_GLES REQUIRED IMPORTED_TARGET glesv2)
find_package(Fontconfig REQUIRED)
find_package(PNG REQUIRED)
add_executable(jgt_gles_smoke gles_smoke.cpp gles_golden.cpp)
target_link_libraries(jgt_gles_smoke PRIVATE
    jgt_render_gles jgt_platform_wayland jgt_diagnostics jgt_engine
    PkgConfig::JGT_TEST_GLES Fontconfig::Fontconfig PNG::PNG)
jgt_set_warnings(jgt_gles_smoke)
jgt_enable_sanitizers(jgt_gles_smoke)

set(mesa_vendor /usr/share/glvnd/egl_vendor.d/50_mesa.json)
if(EXISTS "${mesa_vendor}")
    add_test(NAME gles_smoke COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
        "${CMAKE_COMMAND}" -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES LIBGL_ALWAYS_SOFTWARE=1
        $<TARGET_FILE:jgt_gles_smoke> "${mesa_vendor}")
else()
    add_test(NAME gles_smoke COMMAND "${CMAKE_COMMAND}" -E echo "SKIP: Mesa glvnd vendor file unavailable")
    set_tests_properties(gles_smoke PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
add_executable(jgt_gles_partial gles_partial.cpp)
target_link_libraries(jgt_gles_partial PRIVATE
    jgt_render_gles jgt_platform_wayland jgt_diagnostics PkgConfig::JGT_TEST_GLES)
jgt_set_warnings(jgt_gles_partial)
jgt_enable_sanitizers(jgt_gles_partial)
if(EXISTS "${mesa_vendor}")
    add_test(NAME gles_partial_redraw COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
        "${CMAKE_COMMAND}" -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES LIBGL_ALWAYS_SOFTWARE=1
        $<TARGET_FILE:jgt_gles_partial> "${mesa_vendor}")
else()
    add_test(NAME gles_partial_redraw COMMAND sh -c "echo 'SKIP: Mesa glvnd vendor file unavailable'; exit 77")
endif()
# The same check on the boot-VGA hardware GPU, where the compositor holds dmabuf buffers and
# back buffers reach ages 2 and 3; software rendering under Pixman only ever reuses age 1.
add_test(NAME gles_partial_redraw_hw COMMAND "${CMAKE_COMMAND}" -E env JGT_HEADLESS_SWAY_RENDERER=gles2
    "JGT_HEADLESS_SWAY_MESA_VENDOR=${mesa_vendor}" "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
    "${CMAKE_COMMAND}" -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES --unset=LIBGL_ALWAYS_SOFTWARE
    $<TARGET_FILE:jgt_gles_partial> "${mesa_vendor}")
set_tests_properties(gles_partial_redraw gles_partial_redraw_hw PROPERTIES LABELS "integration;gpu"
    SKIP_RETURN_CODE 77 TIMEOUT 30)
add_test(NAME gles_init_failure COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
    "${CMAKE_COMMAND}" -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES LIBGL_ALWAYS_SOFTWARE=1
    $<TARGET_FILE:jgt_gles_smoke> "${CMAKE_CURRENT_BINARY_DIR}/absent-vendor.json" --expect-init-failure)
set_tests_properties(gles_smoke gles_init_failure PROPERTIES LABELS "integration;gpu"
    SKIP_RETURN_CODE 77 TIMEOUT 20)

foreach(kind IN ITEMS geometry text)
    foreach(scale IN ITEMS 100 150)
        set(test_name "gles_golden_${kind}_${scale}")
        if(EXISTS "${mesa_vendor}")
            add_test(NAME "${test_name}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
                "${CMAKE_COMMAND}" -E env --unset=__EGL_VENDOR_LIBRARY_FILENAMES
                LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe
                $<TARGET_FILE:jgt_gles_smoke> "${mesa_vendor}" --golden "${kind}" "${scale}"
                "${PROJECT_SOURCE_DIR}/tests/goldens" "${CMAKE_CURRENT_BINARY_DIR}/golden-artifacts")
        else()
            add_test(NAME "${test_name}" COMMAND sh -c "echo 'SKIP: Mesa glvnd vendor file unavailable'; exit 77")
        endif()
        set_tests_properties("${test_name}" PROPERTIES LABELS "integration;gpu;golden"
            SKIP_RETURN_CODE 77 TIMEOUT 20)
    endforeach()
endforeach()

foreach(mode IN ITEMS frames signal)
    if(EXISTS "${mesa_vendor}")
        add_test(NAME shell_smoke_${mode} COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${CMAKE_COMMAND}" -E env LIBGL_ALWAYS_SOFTWARE=1
            "__EGL_VENDOR_LIBRARY_FILENAMES=${mesa_vendor}"
            sh "${CMAKE_CURRENT_SOURCE_DIR}/shell_smoke.sh" $<TARGET_FILE:jgt-shell> ${mode})
    else()
        add_test(NAME shell_smoke_${mode} COMMAND sh -c "echo 'SKIP: Mesa glvnd vendor file unavailable'; exit 77")
    endif()
    set_tests_properties(shell_smoke_${mode} PROPERTIES LABELS "integration;wayland;gpu"
        SKIP_RETURN_CODE 77 TIMEOUT 20)
endforeach()

option(JGT_ENABLE_ASAN_UBSAN_E2E "Run the shell lifecycle E2E test with ASan and UBSan" OFF)

if(NOT JGT_SANITIZERS OR (JGT_SANITIZERS STREQUAL "address,undefined" AND JGT_ENABLE_ASAN_UBSAN_E2E))
    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    add_test(NAME jgtctl_report_live COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
        "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/jgtctl_report_live.py"
        $<TARGET_FILE:jgt-shell> $<TARGET_FILE:jgtctl> --mesa-vendor "${mesa_vendor}")
    set_tests_properties(jgtctl_report_live PROPERTIES LABELS "integration;wayland"
        SKIP_RETURN_CODE 77 TIMEOUT 60)

    foreach(mode IN ITEMS disabled enabled budgets)
        add_test(NAME "inspector_e2e_${mode}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/inspector_e2e.py"
            $<TARGET_FILE:jgt-shell> $<TARGET_FILE:jgtctl> "${mode}" --mesa-vendor "${mesa_vendor}")
        set_tests_properties("inspector_e2e_${mode}" PROPERTIES LABELS "integration;wayland;inspector"
            SKIP_RETURN_CODE 77 TIMEOUT 60)
    endforeach()

    function(add_shell_e2e name mode timeout)
        add_test(NAME "${name}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/shell_e2e.py"
            $<TARGET_FILE:jgt-shell> "${mode}" --mesa-vendor "${mesa_vendor}" ${ARGN})
        set_tests_properties("${name}" PROPERTIES LABELS "integration;wayland"
            SKIP_RETURN_CODE 77 TIMEOUT "${timeout}")
    endfunction()

    # Resource soak (Task 3, T9): niri reconnect churn and hostile IPC peers.
    function(add_shell_soak name timeout)
        add_test(NAME "${name}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/shell_soak.py"
            $<TARGET_FILE:jgt-shell> --mesa-vendor "${mesa_vendor}" ${ARGN})
        set_tests_properties("${name}" PROPERTIES LABELS "integration;wayland;slow"
            SKIP_RETURN_CODE 77 TIMEOUT "${timeout}")
    endfunction()

    if(JGT_SANITIZERS)
        add_shell_e2e(shell_e2e_asan_ubsan lifecycle 360 --sanitized)
        add_shell_soak(shell_soak_asan_ubsan 300 --sanitized --cycles 40)
    else()
        add_shell_soak(shell_soak 120)
        add_shell_e2e(shell_e2e_lifecycle lifecycle 180)
        add_shell_e2e(shell_e2e_fractional fractional 60)
        add_shell_e2e(shell_e2e_corrupt_config corrupt-config 60)
        add_shell_e2e(shell_e2e_gpu_failure gpu-failure 60)
        add_shell_e2e(shell_e2e_unicode unicode 60)
        add_shell_e2e(shell_e2e_wallpaper_reconfigure wallpaper-reconfigure 60)
        add_shell_e2e(shell_e2e_monitor_layout_privacy monitor-layout-privacy 60)
        add_shell_e2e(shell_e2e_control_center_and_osd control_center_and_osd 60 --jgtctl $<TARGET_FILE:jgtctl>)
        add_shell_e2e(shell_e2e_notifications_dock_wallpaper notifications_dock_wallpaper 60)
        add_shell_e2e(shell_e2e_launcher_pickers launcher_pickers 60 --jgtctl $<TARGET_FILE:jgtctl>)
        add_shell_e2e(shell_e2e_studio_settings studio_settings 90 --jgtctl $<TARGET_FILE:jgtctl>)
        add_shell_e2e(shell_e2e_clipboard_history clipboard_history 60)
        add_test(NAME shell_e2e_config_contract COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/shell_e2e.py"
            $<TARGET_FILE:jgt-shell> config-contract $<TARGET_FILE:jgtctl>)
        set_tests_properties(shell_e2e_config_contract PROPERTIES LABELS "integration;wayland"
            SKIP_RETURN_CODE 77 TIMEOUT 60)
        add_library(jgt_egl_swap_fault SHARED egl_swap_fault.cpp)
        target_link_libraries(jgt_egl_swap_fault PRIVATE PkgConfig::JGT_TEST_GLES ${CMAKE_DL_LIBS})
        jgt_set_warnings(jgt_egl_swap_fault)
        add_test(NAME shell_e2e_graphics_recovery COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/shell_e2e.py"
            $<TARGET_FILE:jgt-shell> graphics-recovery $<TARGET_FILE:jgt_egl_swap_fault>)
        set_tests_properties(shell_e2e_graphics_recovery PROPERTIES LABELS "integration;wayland;gpu"
            SKIP_RETURN_CODE 77 TIMEOUT 60)
        # Test-only LD_PRELOAD shim that hides wp_viewporter; the shell has no switch for it.
        pkg_check_modules(JGT_TEST_WAYLAND REQUIRED IMPORTED_TARGET wayland-client)
        add_library(jgt_no_viewporter SHARED no_viewporter.cpp)
        target_link_libraries(jgt_no_viewporter PRIVATE PkgConfig::JGT_TEST_WAYLAND ${CMAKE_DL_LIBS})
        jgt_set_warnings(jgt_no_viewporter)
        add_shell_e2e(shell_e2e_ledger_pressure ledger-pressure 90 --preload $<TARGET_FILE:jgt_no_viewporter>)
        if(JGT_FAULT_INJECTION)
            # Task 4: supervision state machine, Safe Mode and watchdog through test-only fault hooks.
            foreach(mode escalation clean-reset last-known-good safe-flags watchdog watchdog-disabled
                         runtime-audio audio-disconnect runtime-provider runtime-wallpaper runtime-memory partial-ipc
                         storage-latch)
                add_test(NAME "supervision_e2e_${mode}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
                    "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/supervision_e2e.py"
                    $<TARGET_FILE:jgt-shell> "${mode}" --jgtctl $<TARGET_FILE:jgtctl>)
                set_tests_properties("supervision_e2e_${mode}" PROPERTIES LABELS "integration;wayland;supervision"
                    SKIP_RETURN_CODE 77 TIMEOUT 90)
            endforeach()
            set_tests_properties(supervision_e2e_runtime-audio PROPERTIES TIMEOUT 15)
        endif()
    endif()
endif()

add_executable(jgt_pipewire_integration pipewire/pipewire.cpp)
target_link_libraries(jgt_pipewire_integration PRIVATE jgt_services_audio jgt_platform_os)
jgt_set_warnings(jgt_pipewire_integration)
jgt_enable_sanitizers(jgt_pipewire_integration)
add_test(NAME pipewire_private
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/pipewire/run_private.sh" $<TARGET_FILE:jgt_pipewire_integration>)
set_tests_properties(pipewire_private PROPERTIES LABELS "integration;pipewire" SKIP_RETURN_CODE 77 TIMEOUT 30)

find_program(JGT_WL_COPY wl-copy)
find_program(JGT_WL_PASTE wl-paste)
if(JGT_WL_COPY AND JGT_WL_PASTE)
    add_executable(jgt_clipboard_smoke clipboard_smoke.cpp)
    target_link_libraries(jgt_clipboard_smoke PRIVATE jgt_platform_wayland jgt_services_clipboard jgt_diagnostics)
    jgt_set_warnings(jgt_clipboard_smoke)
    jgt_enable_sanitizers(jgt_clipboard_smoke)
    add_test(NAME clipboard_smoke COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
        $<TARGET_FILE:jgt_clipboard_smoke> "${JGT_WL_COPY}" "${JGT_WL_PASTE}")
else()
    add_test(NAME clipboard_smoke COMMAND sh -c "echo 'SKIP: wl-copy or wl-paste unavailable'; exit 77")
endif()
set_tests_properties(clipboard_smoke PROPERTIES LABELS "integration;wayland" SKIP_RETURN_CODE 77 TIMEOUT 15)

if(JGT_LOCK_TEST_AUTH)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(mode IN ITEMS flow crash editing missing-pam)
        add_test(NAME "lock_e2e_${mode}" COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/headless-sway.sh"
            "${Python3_EXECUTABLE}" -E -B "${CMAKE_CURRENT_SOURCE_DIR}/lock_e2e.py"
            $<TARGET_FILE:jgt-lock> "${mode}")
        set_tests_properties("lock_e2e_${mode}" PROPERTIES LABELS "integration;wayland"
            ENVIRONMENT "JGT_HEADLESS_SWAY_RENDERER=pixman" SKIP_RETURN_CODE 77 TIMEOUT 65)
    endforeach()
endif()
