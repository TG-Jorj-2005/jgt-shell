find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

add_library(jgt_platform_os STATIC
    src/atomic_file.cpp
    src/event_loop.cpp
    src/memory_ledger.cpp
    src/memory_pressure.cpp
    src/process.cpp
    src/worker_pool.cpp
    src/xdg.cpp
)
target_include_directories(jgt_platform_os PUBLIC include)
target_link_libraries(jgt_platform_os PUBLIC jgt_core PRIVATE Threads::Threads OpenSSL::Crypto)
jgt_set_warnings(jgt_platform_os)
jgt_enable_sanitizers(jgt_platform_os)
