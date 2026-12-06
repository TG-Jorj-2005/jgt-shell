cmake_minimum_required(VERSION 3.28)

file(READ "${INPUT}" table)
if(table MATCHES "\\)jgt_emoji\"")
    message(FATAL_ERROR "The emoji table contains the C++ raw-string delimiter")
endif()
file(WRITE "${OUTPUT}" "#include <string_view>\n\nnamespace jgt::launcher::detail {\n"
    "std::string_view emojiData() noexcept {\n"
    "    static constexpr char data[] = R\"jgt_emoji(${table})jgt_emoji\";\n"
    "    return {data, sizeof(data) - 1};\n}\n}\n")
