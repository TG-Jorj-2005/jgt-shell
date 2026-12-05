#include <cstdlib>
#include <cstring>

#include <dlfcn.h>
#include <EGL/egl.h>

namespace {

thread_local EGLint pendingError = EGL_SUCCESS;

template <class Function>
Function eglSymbol(const char* name) {
    return reinterpret_cast<Function>(::dlsym(RTLD_NEXT, name));
}

} // namespace

extern "C" EGLBoolean EGLAPIENTRY eglSwapBuffers(EGLDisplay display, EGLSurface surface) {
    static const auto realSwap = eglSymbol<decltype(&eglSwapBuffers)>("eglSwapBuffers");
    static unsigned swaps = 0;
    ++swaps;
    if (const auto* fault = std::getenv("JGT_TEST_EGL_SWAP_FAULT")) {
        if (std::strcmp(fault, "bad-surface") == 0 ||
            (std::strcmp(fault, "bad-surface-once") == 0 && swaps == 1)) {
            pendingError = EGL_BAD_SURFACE;
            return EGL_FALSE;
        }
        if (std::strcmp(fault, "context-twice") == 0 ||
            (std::strcmp(fault, "context-once") == 0 && swaps == 1)) {
            pendingError = EGL_CONTEXT_LOST;
            return EGL_FALSE;
        }
    }
    return realSwap(display, surface);
}

extern "C" EGLint EGLAPIENTRY eglGetError() {
    static const auto realGetError = eglSymbol<decltype(&eglGetError)>("eglGetError");
    if (pendingError == EGL_SUCCESS) {
        return realGetError();
    }
    const auto error = pendingError;
    pendingError = EGL_SUCCESS;
    return error;
}

extern "C" __eglMustCastToProperFunctionPointerType EGLAPIENTRY eglGetProcAddress(const char* name) {
    static const auto realGetProcAddress = eglSymbol<decltype(&eglGetProcAddress)>("eglGetProcAddress");
    // Exercise the same presentation path on drivers with and without swap damage.
    if (std::strcmp(name, "eglSwapBuffersWithDamageKHR") == 0 ||
        std::strcmp(name, "eglSwapBuffersWithDamageEXT") == 0) {
        return nullptr;
    }
    return realGetProcAddress(name);
}
