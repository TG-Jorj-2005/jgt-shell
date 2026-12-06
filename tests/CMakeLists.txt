find_package(Catch2 3 REQUIRED)
add_test(NAME renderer_api_boundary COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/renderer-boundary.cmake")
set_tests_properties(renderer_api_boundary PROPERTIES LABELS unit TIMEOUT 20)

# Self-tests of the benchmark evaluation scripts (Phase 3 gate and Task 3 regression comparison).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
foreach(script gate regress)
    add_test(NAME benchmark_${script}_selftest
        COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/benchmarks/${script}.py" --self-test)
    set_tests_properties(benchmark_${script}_selftest PROPERTIES LABELS unit TIMEOUT 30)
endforeach()
add_subdirectory(unit)
add_subdirectory(integration)
add_subdirectory(fuzz)
