find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(error_header "${CMAKE_CURRENT_BINARY_DIR}/generated/jgt/core/error_codes.hpp")
set(generator "${PROJECT_SOURCE_DIR}/cmake/GenerateErrorCodes.py")
add_custom_command(
    OUTPUT "${error_header}"
    COMMAND Python3::Interpreter "${generator}" "${CMAKE_CURRENT_SOURCE_DIR}/error_catalogue.json" "${error_header}"
    DEPENDS "${generator}" error_catalogue.json
    VERBATIM
)

add_library(jgt_core STATIC src/module.cpp src/resource_policy.cpp src/time.cpp)
target_sources(jgt_core PUBLIC
    FILE_SET generated_headers TYPE HEADERS
    BASE_DIRS "${CMAKE_CURRENT_BINARY_DIR}/generated"
    FILES "${error_header}"
)
target_include_directories(jgt_core PUBLIC include)
target_compile_features(jgt_core PUBLIC cxx_std_23)
jgt_set_warnings(jgt_core)
jgt_enable_sanitizers(jgt_core)
