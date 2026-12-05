add_library(jgt_compositor_niri STATIC src/adapter.cpp src/protocol.cpp)
target_include_directories(jgt_compositor_niri PUBLIC include)
target_link_libraries(jgt_compositor_niri
    PUBLIC jgt_core jgt_platform_api
    PRIVATE jgt_platform_os nlohmann_json::nlohmann_json)
jgt_set_warnings(jgt_compositor_niri)
jgt_enable_sanitizers(jgt_compositor_niri)
