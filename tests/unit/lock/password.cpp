#include "password.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <string>

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

using namespace jgt::lock;
using namespace std::chrono_literals;

TEST_CASE("lock password bounds and zeroing") {
    Password password;
    REQUIRE(password.available());
    REQUIRE(password.remaining() == Password::capacity - 1);
    REQUIRE_FALSE(password.commit(Password::capacity));
    std::memset(password.tail(), 'a', password.remaining());
    REQUIRE(password.commit(Password::capacity - 1));
    CHECK(password.remaining() == 0);
    CHECK(password.data()[Password::capacity - 1] == '\0');
    REQUIRE_FALSE(password.commit(1));
    password.eraseLast();
    CHECK(password.remaining() == 1);
    CHECK(password.data()[Password::capacity - 2] == '\0');
    password.clear();
    CHECK(password.size() == 0);
    CHECK(std::all_of(password.data(), password.data() + Password::capacity, [](char c) { return c == 0; }));

    std::memcpy(password.tail(), "x\xc3\xa9", 3);
    REQUIRE(password.commit(3));
    password.eraseLast();
    CHECK(password.size() == 1);
    CHECK(password.data()[0] == 'x');
    CHECK(password.data()[1] == '\0');
    CHECK(password.data()[2] == '\0');
}

// The ASan and TSan runtimes intercept mlock and turn it into a successful no-op, so the
// protection cannot be observed in those builds.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define JGT_MLOCK_INTERCEPTED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define JGT_MLOCK_INTERCEPTED 1
#endif
#endif

namespace {

std::size_t lockedKiB() {
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);) {
        if (line.starts_with("VmLck:")) return std::stoul(line.substr(6));
    }
    return 0;
}

} // namespace

TEST_CASE("lock password buffer is locked in memory or unavailable") {
#ifdef JGT_MLOCK_INTERCEPTED
    SKIP("the sanitizer runtime replaces mlock with a no-op");
#endif
    {
        const auto before = lockedKiB();
        Password password;
        REQUIRE(password.available());
        CHECK(lockedKiB() >= before + 4);
    }
    if (::geteuid() == 0) {
        SKIP("CAP_IPC_LOCK ignores RLIMIT_MEMLOCK");
    }
    // Without mlock the buffer could reach swap, so the locker must refuse to accept a password.
    const auto child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        const rlimit none{0, 0};
        if (::setrlimit(RLIMIT_MEMLOCK, &none) != 0) ::_exit(2);
        const Password password;
        ::_exit(password.available() ? 1 : 0);
    }
    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
}

TEST_CASE("lock authentication backoff saturates") {
    Backoff backoff;
    CHECK(backoff.failure() == 1s);
    CHECK(backoff.failure() == 2s);
    CHECK(backoff.failure() == 4s);
    CHECK(backoff.failure() == 8s);
    CHECK(backoff.failure() == 8s);
}

TEST_CASE("lock PAM service names allow only the service alphabet") {
    CHECK(validService("jgt-lock"));
    CHECK(validService("0123456789_"));
    for (const auto* invalid : {"", "jgt/lock", "../other", "Other", "jgt.lock", "other\n", "two words", "é"}) {
        CHECK_FALSE(validService(invalid));
    }
    CHECK_FALSE(validService(std::string_view("pam\0other", 9)));
}
