find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_NOTIFY REQUIRED IMPORTED_TARGET libsystemd)
pkg_get_variable(glvnd_data_dir libglvnd datadir)
if(NOT glvnd_data_dir)
    set(glvnd_data_dir /usr/share)
endif()

add_library(jgt_shell_egl_vendor STATIC egl_vendor.cpp)
target_include_directories(jgt_shell_egl_vendor PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(jgt_shell_egl_vendor PRIVATE JGT_GLVND_DATA_DIR="${glvnd_data_dir}")
target_link_libraries(jgt_shell_egl_vendor PUBLIC jgt_config PRIVATE jgt_platform_os nlohmann_json::nlohmann_json)
jgt_set_warnings(jgt_shell_egl_vendor)
jgt_enable_sanitizers(jgt_shell_egl_vendor)

add_executable(jgt-shell main.cpp shell.cpp wallpaper.cpp)
target_sources(jgt-shell PRIVATE desktop_services.cpp app_launcher.cpp supervision.cpp)
target_link_libraries(jgt-shell PRIVATE
    jgt_build_info jgt_core jgt_diagnostics jgt_platform_api jgt_platform_os jgt_engine jgt_config
    jgt_theme jgt_ipc jgt_platform_wayland jgt_render_gles jgt_compositor_niri jgt_desktop
    jgt_shell_egl_vendor jgt_recovery jgt_services_launcher jgt_services_clipboard PkgConfig::JGT_NOTIFY)
jgt_set_warnings(jgt-shell)
jgt_enable_sanitizers(jgt-shell)
if(JGT_FAULT_INJECTION)
    target_compile_definitions(jgt-shell PRIVATE JGT_FAULT_INJECTION=1)
endif()
