#include <csignal>
#include <unistd.h>

int main() {
    if (std::signal(SIGTERM, SIG_IGN) == SIG_ERR || ::write(STDOUT_FILENO, "ready", 5) != 5) {
        return 1;
    }
    for (;;) {
        ::pause();
    }
}
