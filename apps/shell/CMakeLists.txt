find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_NOTIFY REQUIRED IMPORTED_TARGET libsystemd)

add_executable(jgt-shell main.cpp shell.cpp wallpaper.cpp wallpaper_decode.c)
target_link_libraries(jgt-shell PRIVATE
    jgt_core jgt_diagnostics jgt_platform_api jgt_platform_os jgt_engine jgt_config
    jgt_theme jgt_ipc jgt_platform_wayland jgt_render_gles jgt_compositor_niri jgt_desktop
    PNG::PNG JPEG::JPEG PkgConfig::JGT_NOTIFY)
jgt_set_warnings(jgt-shell)
jgt_enable_sanitizers(jgt-shell)
