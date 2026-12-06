add_library(jgt_services_audio STATIC
    src/pw_cli_backend.cpp
    src/pw_protocol.cpp
    src/service.cpp
    src/visualizer.cpp
)
target_include_directories(jgt_services_audio PUBLIC include)
target_link_libraries(jgt_services_audio PUBLIC jgt_core jgt_platform_api PRIVATE jgt_platform_os jgt_recovery)
if(JGT_FAULT_INJECTION)
    target_compile_definitions(jgt_services_audio PRIVATE JGT_FAULT_INJECTION=1)
endif()
jgt_set_warnings(jgt_services_audio)
jgt_enable_sanitizers(jgt_services_audio)
