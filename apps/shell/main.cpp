#include "allocator.hpp"
#include "shell.hpp"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <iostream>

#include <jgt/build_info.hpp>
#include <jgt/os/worker_pool.hpp>

namespace {

void usage(std::ostream& out) {
    out << "Usage: jgt-shell [--config PATH] [--safe-mode] [--no-extensions] [--no-effects] [--exit-after-frames N]"
           " [--stats-on-exit] [--inspect] [--help] [--version]\n";
}

} // namespace

int main(int argc, char** argv) try {
    jgt::shell::configureAllocator(); // Before any thread starts.
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "jgt-shell " << jgt::build::versionLine << '\n';
        return 0;
    }
    jgt::shell::Options options;
    const auto* inspect = std::getenv("JGT_INSPECT");
    options.inspect = inspect && std::string_view(inspect) == "1";
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help") {
            usage(std::cout);
            return 0;
        }
        if (arg == "--config" && i + 1 < argc && argv[i + 1][0] != '\0' &&
            !std::string_view(argv[i + 1]).starts_with("--")) {
            options.config = argv[++i];
        } else if (arg == "--safe-mode") {
            options.safeMode = true;
        } else if (arg == "--no-extensions") {
            options.noExtensions = true;
        } else if (arg == "--no-effects") {
            options.noEffects = true;
        } else if (arg == "--inspect") {
            options.inspect = true;
        } else if (arg == "--stats-on-exit") {
            options.stats = true;
        } else if (arg == "--exit-after-frames" && i + 1 < argc) {
            const std::string_view count = argv[++i];
            std::uint64_t limit = 0;
            const auto [end, error] = std::from_chars(count.data(), count.data() + count.size(), limit);
            if (error != std::errc{} || end != count.data() + count.size() || limit == 0) {
                usage(std::cerr);
                return 64;
            }
            options.frameLimit = limit;
        } else {
            usage(std::cerr);
            return 64;
        }
    }

    int status = 0;
    if (const auto result = jgt::shell::run(options); !result) {
        std::cerr << jgt::errorInfo(result.error().code)->id << ' ' << result.error().message << '\n';
        status = result.error().code == jgt::ErrorCode::SUP_004 ? 78 : 1;
    }
    if (jgt::os::WorkerPool::detachedThreads() != 0) {
        // A detached native call may still be running: skip static destructors it could race.
        std::cout.flush();
        std::cerr.flush();
        std::fflush(nullptr);
        std::quick_exit(status);
    }
    return status;
} catch (...) {
    std::cerr << "JGT-CORE-001 Shell initialization failed\n";
    return 1;
}
