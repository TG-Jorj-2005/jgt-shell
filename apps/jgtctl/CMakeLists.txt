find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_CTL_SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(JGT_CTL_WAYLAND REQUIRED wayland-client)
add_executable(jgtctl main.cpp doctor.cpp session_checks.cpp recovery_cli.cpp gpu_probe.cpp report.cpp)
set_target_properties(jgtctl PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# Registry queries load Wayland at runtime, so the CLI only needs its headers here.
target_include_directories(jgtctl PRIVATE ${JGT_CTL_WAYLAND_INCLUDE_DIRS})
target_link_libraries(jgtctl PRIVATE
    jgt_build_info jgt_core jgt_diagnostics jgt_config jgt_ipc jgt_platform_os jgt_recovery jgt_theme
    PkgConfig::JGT_CTL_SYSTEMD ${CMAKE_DL_LIBS})
jgt_set_warnings(jgtctl)
jgt_enable_sanitizers(jgtctl)
