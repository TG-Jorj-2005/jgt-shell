#include "allocator.hpp"

#include <cstdlib>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define JGT_TEST_SANITIZED_MALLOC 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define JGT_TEST_SANITIZED_MALLOC 1
#endif
#endif

#if !defined(JGT_TEST_SANITIZED_MALLOC) && defined(__GLIBC__)
namespace {

// Keeps the compiler from eliding malloc/free pairs.
void* volatile escape = nullptr;

void* touched(std::size_t bytes) {
    void* block = std::malloc(bytes);
    REQUIRE(block);
    std::memset(block, 1, bytes);
    escape = block;
    return block;
}

} // namespace
#endif

TEST_CASE("Shell allocator keeps large blocks on mmap after a large block was freed", "[unit][shell]") {
#if defined(JGT_TEST_SANITIZED_MALLOC) || !defined(__GLIBC__)
    SKIP("glibc malloc is replaced by the sanitizer runtime or absent");
#else
    REQUIRE(jgt::shell::configureAllocator());
    // With glibc's dynamic threshold, freeing this mmapped block raises the threshold to 8 MiB.
    std::free(touched(8U << 20));
    const auto before = ::mallinfo2().hblkhd;
    // One 1280x720 decode buffer. It must still come from mmap and return to the kernel on free.
    void* decode = touched(3600U * 1024U);
    const auto during = ::mallinfo2().hblkhd;
    std::free(decode);
    const auto after = ::mallinfo2().hblkhd;
    CHECK(during - before >= 3600U * 1024U);
    CHECK(after == before);
#endif
}
