set(JGT_SANITIZERS "" CACHE STRING "Sanitizers for JGT code (address,undefined or thread)")
set_property(CACHE JGT_SANITIZERS PROPERTY STRINGS "" "address,undefined" "thread")

if(JGT_SANITIZERS AND NOT JGT_SANITIZERS MATCHES "^(address,undefined|thread)$")
    message(FATAL_ERROR "Unsupported JGT_SANITIZERS value")
endif()

function(jgt_enable_sanitizers target)
    if(JGT_SANITIZERS)
        target_compile_options(${target} PRIVATE -fsanitize=${JGT_SANITIZERS} -fno-omit-frame-pointer)
        if(JGT_BUILD_FUZZERS)
            # Coverage for libFuzzer on sanitized targets only. Their sanitizer runtime provides the
            # coverage callbacks; an unsanitized helper such as jgt_process_test_child would not link.
            target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
        endif()
        # Static library consumers must link the matching sanitizer runtime.
        target_link_options(${target} PUBLIC -fsanitize=${JGT_SANITIZERS})
    endif()
endfunction()
