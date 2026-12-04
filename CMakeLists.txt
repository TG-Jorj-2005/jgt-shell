cmake_minimum_required(VERSION 3.28)
project(jgt-shell VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(JgtWarnings)
include(JgtSanitizers)
include(JgtAssets)
include(CTest)

add_subdirectory(libs/core)
add_subdirectory(libs/diagnostics)
add_subdirectory(libs/platform/api)
add_subdirectory(libs/platform/os)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
