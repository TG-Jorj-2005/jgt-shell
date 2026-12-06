set(builtin_dir "${PROJECT_SOURCE_DIR}/themes/builtin")
file(GLOB builtin_themes CONFIGURE_DEPENDS "${builtin_dir}/*.json")
set(builtin_source "${CMAKE_CURRENT_BINARY_DIR}/builtin_themes.cpp")
add_custom_command(OUTPUT "${builtin_source}"
    COMMAND "${CMAKE_COMMAND}" "-DTHEMES=${builtin_themes}" "-DOUTPUT=${builtin_source}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/EmbedBuiltins.cmake"
    DEPENDS ${builtin_themes} "${CMAKE_CURRENT_SOURCE_DIR}/EmbedBuiltins.cmake"
    VERBATIM)

add_library(jgt_theme OBJECT src/theme.cpp "${builtin_source}")
target_include_directories(jgt_theme PUBLIC include)
target_include_directories(jgt_theme PRIVATE src)
target_link_libraries(jgt_theme PUBLIC jgt_core nlohmann_json::nlohmann_json PRIVATE jgt_platform_os)
jgt_set_warnings(jgt_theme)
jgt_enable_sanitizers(jgt_theme)
