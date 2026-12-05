// Test-only LD_PRELOAD shim: hides the wp_viewporter global from every wl_registry listener in
// the process, so the shell runs its no-viewporter fallbacks (full-size solid wallpaper shm
// buffers instead of a 1x1 buffer scaled by the compositor). Only the test tree builds it, and
// it has no effect unless a test preloads it explicitly; the shell itself has no switch.
#include <wayland-client-core.h>
#include <wayland-client-protocol.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <dlfcn.h>

namespace {

struct Forward {
    const wl_registry_listener* listener = nullptr;
    void* data = nullptr;
};

// Registries are created once per Wayland connection (the shell's and Mesa's EGL platform);
// a fixed table avoids allocating in the interposer.
std::array<Forward, 32> forwards{};
std::atomic<std::size_t> used{0};

void global(void* data, wl_registry* registry, std::uint32_t name, const char* interface,
            std::uint32_t version) {
    const auto* forward = static_cast<const Forward*>(data);
    if (std::strcmp(interface, "wp_viewporter") == 0 || !forward->listener->global) {
        return;
    }
    forward->listener->global(forward->data, registry, name, interface, version);
}

void globalRemove(void* data, wl_registry* registry, std::uint32_t name) {
    const auto* forward = static_cast<const Forward*>(data);
    if (forward->listener->global_remove) {
        forward->listener->global_remove(forward->data, registry, name);
    }
}

constexpr wl_registry_listener filtered{global, globalRemove};

} // namespace

extern "C" int wl_proxy_add_listener(wl_proxy* proxy, void (**implementation)(void), void* data) {
    using AddListener = int (*)(wl_proxy*, void (**)(void), void*);
    static const auto real = reinterpret_cast<AddListener>(::dlsym(RTLD_NEXT, "wl_proxy_add_listener"));
    if (!real) {
        std::fputs("no_viewporter: wl_proxy_add_listener not found\n", stderr);
        std::abort();
    }
    if (std::strcmp(wl_proxy_get_class(proxy), wl_registry_interface.name) != 0) {
        return real(proxy, implementation, data);
    }
    const auto slot = used.fetch_add(1);
    if (slot >= forwards.size()) {
        // Never fall back to the unfiltered listener: the test would silently see the global.
        std::fputs("no_viewporter: registry table exhausted\n", stderr);
        std::abort();
    }
    forwards[slot] = {reinterpret_cast<const wl_registry_listener*>(implementation), data};
    // libwayland stores the implementation as const void*; it never writes through it.
    return real(proxy, reinterpret_cast<void (**)(void)>(const_cast<wl_registry_listener*>(&filtered)),
                &forwards[slot]);
}
