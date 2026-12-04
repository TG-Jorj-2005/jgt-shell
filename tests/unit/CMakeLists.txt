include(Catch)
find_package(Fontconfig REQUIRED)

add_executable(jgt_unit_tests
    core/error_catalogue.cpp
    diagnostics/logger.cpp
    os/atomic_file.cpp
    os/event_loop.cpp
    os/worker_pool.cpp
    os/xdg.cpp
    config/config.cpp
    theme/theme.cpp
    ipc/ipc.cpp
    wayland/checks.cpp
    gles/batch.cpp
    engine/scene.cpp
    engine/text.cpp
)
target_link_libraries(jgt_unit_tests PRIVATE
    jgt_core jgt_diagnostics jgt_platform_os jgt_config jgt_theme jgt_ipc jgt_platform_wayland
    jgt_render_gles jgt_engine Catch2::Catch2WithMain Fontconfig::Fontconfig
)
target_include_directories(jgt_unit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/libs/platform/wayland/src"
    "${PROJECT_SOURCE_DIR}/backends/rendering/opengles/src")
jgt_set_warnings(jgt_unit_tests)
jgt_enable_sanitizers(jgt_unit_tests)
catch_discover_tests(jgt_unit_tests PROPERTIES LABELS unit TIMEOUT 20)
