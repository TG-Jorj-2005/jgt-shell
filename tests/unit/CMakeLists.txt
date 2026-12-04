include(Catch)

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
)
target_link_libraries(jgt_unit_tests PRIVATE
    jgt_core jgt_diagnostics jgt_platform_os jgt_config jgt_theme jgt_ipc Catch2::Catch2WithMain
)
jgt_set_warnings(jgt_unit_tests)
jgt_enable_sanitizers(jgt_unit_tests)
catch_discover_tests(jgt_unit_tests PROPERTIES LABELS unit TIMEOUT 20)
