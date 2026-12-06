#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <string_view>

#include <fcntl.h>
#include <unistd.h>

namespace {

bool output(std::string_view bytes) {
    while (!bytes.empty()) {
        const auto written = ::write(STDOUT_FILENO, bytes.data(), bytes.size());
        if (written > 0) {
            bytes.remove_prefix(static_cast<std::size_t>(written));
        } else if (written == 0 || errno != EINTR) {
            return false;
        }
    }
    return true;
}

bool monitor() {
    const auto* path = std::getenv("JGT_TEST_MONITOR_INPUT");
    const int fd = path ? ::open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0) {
        return false;
    }
    std::array<char, 4096> buffer;
    for (;;) {
        const auto count = ::read(fd, buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0 || !output({buffer.data(), static_cast<std::size_t>(count)})) {
            ::close(fd);
            return count == 0;
        }
    }
}

bool capture(int argc, char** argv) {
    const auto* serial = std::getenv("JGT_TEST_CAPTURE_SERIAL");
    for (int i = 2; serial && i + 1 < argc; ++i) {
        if (std::string_view(argv[i]) == "--target" && std::string_view(argv[i + 1]) == serial) {
            const std::array<float, 2> samples{0.25F, -0.25F};
            return output({reinterpret_cast<const char*>(samples.data()), sizeof(samples)});
        }
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        if (std::signal(SIGTERM, SIG_IGN) == SIG_ERR || !output("ready")) {
            return 1;
        }
    } else {
        const std::string_view mode(argv[1]);
        if (!(mode == "--monitor" ? monitor() : mode == "--record" && capture(argc, argv))) {
            return 1;
        }
    }
    // Keep an exhausted monitor or capture alive until the backend closes it.
    for (;;) {
        ::pause();
    }
}
