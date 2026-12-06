#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <dlfcn.h>
#include <signal.h>
#include <unistd.h>

// Only the test target is preloaded. A selected atomic publish has already written and
// synced its temporary file when it reaches renameat2.
extern "C" int renameat2(int source, const char* temporary, int destination, const char* target, unsigned flags) {
    using Rename = decltype(&::renameat2);
    static const auto real = reinterpret_cast<Rename>(::dlsym(RTLD_NEXT, "renameat2"));
    if (!real) std::abort();
    const auto* name = std::getenv("JGT_TEST_STORAGE_TARGET");
    const auto* fault = std::getenv("JGT_TEST_STORAGE_FAULT");
    if (name && fault && source == destination && std::strcmp(target, name) == 0 &&
        std::string_view(temporary).starts_with(".jgt-tmp-")) {
        const std::string_view mode(fault);
        if (mode == "interrupt") {
            ::kill(::getpid(), SIGKILL);
            std::abort();
        }
        if (mode == "enospc" || mode == "eacces") {
            if (std::string_view(target) == "config.last-known-good.json") {
                static std::atomic_flag failedPromotion;
                if (failedPromotion.test_and_set(std::memory_order_relaxed)) {
                    return real(source, temporary, destination, target, flags);
                }
            }
            errno = mode == "enospc" ? ENOSPC : EACCES;
            return -1;
        }
        std::abort();
    }
    return real(source, temporary, destination, target, flags);
}
