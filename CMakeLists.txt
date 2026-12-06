cmake_minimum_required(VERSION 3.28)
project(jgt-shell VERSION 0.1.0 LANGUAGES C CXX)

add_link_options("LINKER:--build-id")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(JgtWarnings)
include(JgtSanitizers)
include(JgtAssets)
include(CTest)

option(JGT_FAULT_INJECTION "Compile test-only shell fault hooks" OFF)
# Test-only hooks must never reach an optimized or shipped binary. A multi-config generator can build
# a Release configuration from a tree whose CMAKE_BUILD_TYPE says Debug, so it is refused as well.
get_property(JGT_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
function(jgt_require_debug_only option)
    if(${option} AND (JGT_MULTI_CONFIG OR NOT CMAKE_BUILD_TYPE STREQUAL "Debug"))
        message(FATAL_ERROR "${option} requires a single-config Debug build")
    endif()
endfunction()
jgt_require_debug_only(JGT_FAULT_INJECTION)
option(JGT_BUILD_SVG_SPIKE "Build the librsvg and LunaSVG comparison benchmark" OFF)
option(JGT_BUILD_FUZZERS "Link the parser fuzzing harnesses with libFuzzer (Clang only)" OFF)
if(JGT_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "JGT_BUILD_FUZZERS requires Clang")
    endif()
    # jgt_enable_sanitizers adds the libFuzzer coverage instrumentation. Every target that gets it
    # links a sanitizer runtime, which provides the coverage callbacks.
    if(NOT JGT_SANITIZERS)
        message(FATAL_ERROR "JGT_BUILD_FUZZERS requires JGT_SANITIZERS")
    endif()
endif()

find_package(Git QUIET)
set(jgt_build_info_dir "${PROJECT_BINARY_DIR}/generated")
add_custom_target(jgt_build_info_header ALL
    BYPRODUCTS "${jgt_build_info_dir}/jgt/build_info.hpp"
    COMMAND "${CMAKE_COMMAND}"
        "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHEADER=${jgt_build_info_dir}/jgt/build_info.hpp"
        "-DVERSION=${PROJECT_VERSION}" "-DBUILD_TYPE=${CMAKE_BUILD_TYPE}"
        "-DCOMPILER=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
        -P "${PROJECT_SOURCE_DIR}/cmake/BuildInfo.cmake"
    VERBATIM)
add_library(jgt_build_info INTERFACE)
add_dependencies(jgt_build_info jgt_build_info_header)
target_include_directories(jgt_build_info INTERFACE "${jgt_build_info_dir}")

add_subdirectory(libs/core)
add_subdirectory(libs/diagnostics)
add_subdirectory(libs/platform/api)
add_subdirectory(libs/platform/os)
add_subdirectory(libs/platform/wayland)
add_subdirectory(libs/engine)
add_subdirectory(backends/rendering/opengles)
find_package(nlohmann_json 3.11 REQUIRED)
add_subdirectory(backends/compositors/niri)
add_subdirectory(libs/config)
add_subdirectory(libs/theme)
add_subdirectory(libs/ipc)
add_subdirectory(libs/recovery)
add_subdirectory(extensions)
add_subdirectory(services)
add_subdirectory(apps/jgtctl)
add_subdirectory(apps/lock)
add_subdirectory(backends/rendering/gpu-probe)
add_subdirectory(modules)
add_subdirectory(apps/shell)

if(JGT_BUILD_SVG_SPIKE)
    add_executable(jgt_svg_spike benchmarks/svg_spike.cpp)
    target_link_libraries(jgt_svg_spike PRIVATE jgt_engine nlohmann_json::nlohmann_json)
    jgt_set_warnings(jgt_svg_spike)
    jgt_enable_sanitizers(jgt_svg_spike)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
