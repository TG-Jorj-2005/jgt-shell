find_package(Catch2 3 REQUIRED)
add_test(NAME renderer_api_boundary COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/renderer-boundary.cmake")
set_tests_properties(renderer_api_boundary PROPERTIES LABELS unit TIMEOUT 20)
add_subdirectory(unit)
add_subdirectory(integration)
add_subdirectory(fuzz)
