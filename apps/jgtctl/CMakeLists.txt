add_executable(jgtctl main.cpp gpu_probe.cpp)
set_target_properties(jgtctl PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# Offline theme validation shares the implementation without a library link edge.
target_sources(jgtctl PRIVATE $<TARGET_OBJECTS:jgt_theme>)
target_include_directories(jgtctl PRIVATE "$<TARGET_PROPERTY:jgt_theme,INTERFACE_INCLUDE_DIRECTORIES>")
target_link_libraries(jgtctl PRIVATE
    jgt_build_info jgt_core jgt_diagnostics jgt_config jgt_ipc jgt_platform_os)
jgt_set_warnings(jgtctl)
jgt_enable_sanitizers(jgtctl)
