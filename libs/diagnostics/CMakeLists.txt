option(JGT_ENABLE_JOURNALD "Build the optional journald sink when libsystemd is available" ON)

add_library(jgt_diagnostics STATIC src/logger.cpp src/health.cpp)
target_include_directories(jgt_diagnostics PUBLIC include)
target_link_libraries(jgt_diagnostics PUBLIC jgt_core)

if(JGT_ENABLE_JOURNALD)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEMD QUIET IMPORTED_TARGET libsystemd)
        if(TARGET PkgConfig::SYSTEMD)
            target_link_libraries(jgt_diagnostics PRIVATE PkgConfig::SYSTEMD)
            target_compile_definitions(jgt_diagnostics PRIVATE JGT_HAVE_JOURNALD=1)
        endif()
    endif()
endif()

jgt_set_warnings(jgt_diagnostics)
jgt_enable_sanitizers(jgt_diagnostics)
