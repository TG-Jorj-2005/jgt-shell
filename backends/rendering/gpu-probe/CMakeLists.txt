find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_PROBE_GL REQUIRED IMPORTED_TARGET egl glesv2 wayland-client)
add_executable(jgt-gpu-probe main.cpp)
set_target_properties(jgt-gpu-probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_link_libraries(jgt-gpu-probe PRIVATE
    jgt_platform_os PkgConfig::JGT_PROBE_GL nlohmann_json::nlohmann_json)
jgt_set_warnings(jgt-gpu-probe)
jgt_enable_sanitizers(jgt-gpu-probe)
