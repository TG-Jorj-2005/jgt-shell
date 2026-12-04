#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <nlohmann/json.hpp>
#include <wayland-client.h>

namespace {

using Json = nlohmann::json;

std::string_view text(const char* value) { return value ? value : ""; }

bool extension(std::string_view list, std::string_view name) {
    while (!list.empty()) {
        const auto next = list.find(' ');
        if (list.substr(0, next) == name) {
            return true;
        }
        if (next == list.npos) {
            break;
        }
        list.remove_prefix(next + 1);
    }
    return false;
}

struct Display {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    bool initialized = false;
    bool current = false;

    ~Display() {
        if (current) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (context != EGL_NO_CONTEXT) {
            eglDestroyContext(display, context);
        }
        if (initialized) {
            eglTerminate(display);
        }
        eglReleaseThread();
    }
};

int unavailable(const char* stage, int exitCode, EGLint eglError = EGL_SUCCESS) {
    std::cout << Json{{"schemaVersion", 1}, {"status", "unavailable"}, {"stage", stage},
                      {"eglError", eglError}}.dump() << '\n';
    return exitCode;
}

std::string_view glText(GLenum property) {
    return text(reinterpret_cast<const char*>(glGetString(property)));
}

int probe() {
    const char* waylandDisplay = std::getenv("WAYLAND_DISPLAY");
    const bool useWayland = waylandDisplay && *waylandDisplay;
    std::unique_ptr<wl_display, decltype(&wl_display_disconnect)> wayland(nullptr, wl_display_disconnect);
    const auto clientExtensions = text(eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS));
    if (useWayland) {
        wayland.reset(wl_display_connect(waylandDisplay));
        if (!wayland) {
            return unavailable("wayland-connect", 2);
        }
    } else if (!extension(clientExtensions, "EGL_MESA_platform_surfaceless")) {
        return unavailable("surfaceless-platform", 1);
    }
    Display egl;
    egl.display = eglGetPlatformDisplay(useWayland ? EGL_PLATFORM_WAYLAND_KHR : EGL_PLATFORM_SURFACELESS_MESA,
                                        wayland.get(), nullptr);
    if (egl.display == EGL_NO_DISPLAY || eglInitialize(egl.display, nullptr, nullptr) != EGL_TRUE) {
        return unavailable("egl-initialize", 2, eglGetError());
    }
    egl.initialized = true;
    const auto displayExtensions = text(eglQueryString(egl.display, EGL_EXTENSIONS));
    if (!extension(displayExtensions, "EGL_KHR_surfaceless_context")) {
        return unavailable("egl-surfaceless-context", 2);
    }
    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
        return unavailable("egl-bind-api", 2, eglGetError());
    }

    // Ignore the default window-surface selection. No surface is created.
    const EGLint configAttributes[] = {EGL_SURFACE_TYPE, EGL_DONT_CARE,
                                       EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint configCount = 0;
    if (eglChooseConfig(egl.display, configAttributes, &config, 1, &configCount) != EGL_TRUE) {
        return unavailable("egl-choose-config", 2, eglGetError());
    }
    if (configCount == 0 && !extension(displayExtensions, "EGL_KHR_no_config_context") &&
        !extension(displayExtensions, "EGL_MESA_configless_context")) {
        return unavailable("egl-choose-config", 2);
    }
    const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    egl.context = eglCreateContext(egl.display, config, EGL_NO_CONTEXT, contextAttributes);
    if (egl.context == EGL_NO_CONTEXT ||
        eglMakeCurrent(egl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, egl.context) != EGL_TRUE) {
        return unavailable("egl-create-context", 2, eglGetError());
    }
    egl.current = true;

    GLint major = 0;
    GLint minor = 0;
    GLint maxTexture = 0;
    GLint count = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    if (major < 3 || maxTexture <= 0 || count < 0 || count > 32768) {
        return unavailable("gles-capabilities", 2);
    }
    auto glExtensions = Json::array();
    bool robust = major > 3 || (major == 3 && minor >= 2);
    for (GLint index = 0; index < count; ++index) {
        const auto name = text(reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(index))));
        if (name == "GL_KHR_robustness" || name == "GL_EXT_robustness") {
            robust = true;
        }
        if (name == "GL_KHR_robustness" || name == "GL_EXT_robustness" ||
            name == "GL_KHR_debug" || name == "GL_OES_EGL_image" ||
            name == "GL_EXT_texture_format_BGRA8888" || name == "GL_EXT_disjoint_timer_query") {
            glExtensions.push_back(name);
        }
    }
    auto eglExtensions = Json::array();
    for (const auto* name : {"EGL_KHR_surfaceless_context", "EGL_KHR_no_config_context",
                             "EGL_KHR_create_context", "EGL_EXT_create_context_robustness",
                             "EGL_EXT_buffer_age", "EGL_KHR_swap_buffers_with_damage",
                             "EGL_EXT_swap_buffers_with_damage", "EGL_EXT_image_dma_buf_import",
                             "EGL_EXT_image_dma_buf_import_modifiers"}) {
        if (extension(displayExtensions, name)) {
            eglExtensions.push_back(name);
        }
    }
    const auto renderer = glText(GL_RENDERER);
    const auto software = std::ranges::any_of(std::initializer_list<std::string_view>{
        "llvmpipe", "softpipe", "swrast", "Software Rasterizer"},
        [&](std::string_view name) { return renderer.find(name) != renderer.npos; });
    const Json report{{"schemaVersion", 1}, {"status", "ok"},
        {"platform", useWayland ? "wayland" : "surfaceless"},
        {"egl", {{"vendor", text(eglQueryString(egl.display, EGL_VENDOR))},
                 {"version", text(eglQueryString(egl.display, EGL_VERSION))},
                 {"clientApis", text(eglQueryString(egl.display, EGL_CLIENT_APIS))},
                 {"extensions", std::move(eglExtensions)}}},
        {"gl", {{"vendor", glText(GL_VENDOR)}, {"renderer", renderer},
                {"version", glText(GL_VERSION)}, {"shadingLanguageVersion", glText(GL_SHADING_LANGUAGE_VERSION)},
                {"maxTextureSize", maxTexture}, {"extensions", std::move(glExtensions)}}},
        {"softwareRenderer", software}, {"robustness", robust}};
    std::cout << report.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    return 0;
}

} // namespace

int main() {
    // Also scrub a direct invocation before the first EGL call.
    if (::unsetenv("__EGL_VENDOR_LIBRARY_FILENAMES") != 0) {
        return unavailable("environment", 3);
    }
    return probe();
}
