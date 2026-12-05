#pragma once

#include <cstdlib> // Defines __GLIBC__ through <features.h> before the check below.

#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace jgt::shell {

// Allocations of this size and more (decoded images, wallpaper pixels) use mmap and return to the
// kernel on free.
inline constexpr int largeAllocationBytes = 1 << 20;

// Fix glibc's mmap threshold. Otherwise glibc raises the threshold to the size of the first large
// block freed: Mesa iris frees one during initialization. The next 8 MiB wallpaper decode then came
// from a worker thread's arena, and malloc_trim does not release a non-main arena's free top chunk.
// That kept 8 MiB of free anonymous memory after every output reconfigure (A-1 probe, real niri,
// 2026-12-05). A fixed threshold also keeps the trim threshold at its default. Call this before
// any thread starts. Returns false when the C library has no such control.
inline bool configureAllocator() noexcept {
#ifdef __GLIBC__
    return ::mallopt(M_MMAP_THRESHOLD, largeAllocationBytes) == 1;
#else
    return false;
#endif
}

} // namespace jgt::shell
