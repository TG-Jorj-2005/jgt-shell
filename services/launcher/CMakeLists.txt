set(emoji_table "${PROJECT_SOURCE_DIR}/third_party/unicode-emoji/emoji-table.tsv")
set(emoji_source "${CMAKE_CURRENT_BINARY_DIR}/emoji_table.cpp")
add_custom_command(OUTPUT "${emoji_source}"
    COMMAND "${CMAKE_COMMAND}" "-DINPUT=${emoji_table}" "-DOUTPUT=${emoji_source}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/EmbedEmoji.cmake"
    DEPENDS "${emoji_table}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedEmoji.cmake"
    VERBATIM)
# The generated table is one 0.8 MB raw string. GCC and Clang (the supported compilers) accept it;
# only the ISO minimum-length portability warning is disabled, and only for this generated file.
set_source_files_properties("${emoji_source}" PROPERTIES COMPILE_OPTIONS "-Wno-overlength-strings")

add_library(jgt_services_launcher STATIC
    "${emoji_source}"
    src/applications.cpp
    src/calculator.cpp
    src/desktop_entry.cpp
    src/emoji.cpp
    src/windows.cpp
)
target_include_directories(jgt_services_launcher PUBLIC include)
target_link_libraries(jgt_services_launcher PUBLIC jgt_core jgt_extensions jgt_platform_api PRIVATE jgt_platform_os)
jgt_set_warnings(jgt_services_launcher)
jgt_enable_sanitizers(jgt_services_launcher)
