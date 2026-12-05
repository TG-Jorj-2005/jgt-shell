add_library(jgt_services_launcher STATIC
    src/applications.cpp
    src/calculator.cpp
    src/desktop_entry.cpp
)
target_include_directories(jgt_services_launcher PUBLIC include)
target_link_libraries(jgt_services_launcher PUBLIC jgt_core jgt_extensions PRIVATE jgt_platform_os)
jgt_set_warnings(jgt_services_launcher)
jgt_enable_sanitizers(jgt_services_launcher)
