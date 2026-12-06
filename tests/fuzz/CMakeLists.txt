# Parser fuzzing harnesses (T9). Every harness defines LLVMFuzzerTestOneInput.
# - With JGT_BUILD_FUZZERS=ON (Clang, the `fuzz` preset) each harness links libFuzzer, and CTest
#   replays the committed corpus through libFuzzer with -runs=0. Campaigns use
#   scripts/fuzz/run.sh.
# - Otherwise each harness links the replay driver, so the debug, ASan+UBSan and TSan presets
#   replay the same corpus as ordinary tests.
set(jgt_fuzz_targets
    bounded_json
    niri_protocol
    config_text
    desktop_entry
    calculator
    notification_text
    pipewire_dump
    proc_files
    dbus_messages
    image_decoder
    svg_document
    ipc_frames
    theme_import
)

set(jgt_fuzz_links_bounded_json jgt_core)
set(jgt_fuzz_links_niri_protocol jgt_compositor_niri)
set(jgt_fuzz_links_config_text jgt_config)
set(jgt_fuzz_links_desktop_entry jgt_services_launcher)
set(jgt_fuzz_links_calculator jgt_services_launcher)
set(jgt_fuzz_links_notification_text jgt_services)
set(jgt_fuzz_links_pipewire_dump jgt_services_audio)
set(jgt_fuzz_links_proc_files jgt_platform_os)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JGT_FUZZ_SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
set(jgt_fuzz_links_dbus_messages jgt_services PkgConfig::JGT_FUZZ_SYSTEMD)
set(jgt_fuzz_links_image_decoder jgt_engine)
set(jgt_fuzz_links_svg_document jgt_engine)
set(jgt_fuzz_links_ipc_frames jgt_ipc jgt_platform_os)
set(jgt_fuzz_links_theme_import jgt_theme)

foreach(target IN LISTS jgt_fuzz_targets)
    set(executable "jgt_fuzz_${target}")
    add_executable(${executable} "${target}.cpp")
    target_link_libraries(${executable} PRIVATE ${jgt_fuzz_links_${target}} nlohmann_json::nlohmann_json)
    target_include_directories(${executable} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${PROJECT_SOURCE_DIR}/services"
        "${PROJECT_SOURCE_DIR}/services/audio/src"
        "${PROJECT_SOURCE_DIR}/backends/compositors/niri/src")
    jgt_set_warnings(${executable})
    jgt_enable_sanitizers(${executable})
    set(corpus "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${target}")
    if(JGT_BUILD_FUZZERS)
        target_compile_options(${executable} PRIVATE -fsanitize=fuzzer)
        target_link_options(${executable} PRIVATE -fsanitize=fuzzer)
        # libFuzzer runs file arguments once each, in the order given, without fuzzing. A sorted
        # list keeps the replay order independent of the checkout, as the replay driver does.
        file(GLOB corpus_files CONFIGURE_DEPENDS "${corpus}/*")
        list(SORT corpus_files)
        if(NOT corpus_files)
            message(FATAL_ERROR "No seeds in ${corpus}")
        endif()
        add_test(NAME "fuzz_replay_${target}" COMMAND ${executable} ${corpus_files})
    else()
        target_sources(${executable} PRIVATE replay_main.cpp)
        add_test(NAME "fuzz_replay_${target}" COMMAND ${executable} "${corpus}")
    endif()
    # A UBSan report must fail the replay, not only print.
    set_tests_properties("fuzz_replay_${target}" PROPERTIES LABELS "unit;fuzz" TIMEOUT 60
        SKIP_RETURN_CODE 78 ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
endforeach()
