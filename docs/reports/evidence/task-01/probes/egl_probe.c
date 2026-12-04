// Read-only EGL/GLES capability probe for a Wayland client.
// Connects to the compositor, initializes EGL on the Wayland platform, creates a
// surfaceless GLES 3 context, prints capabilities, and tears everything down.
// No surface is created or mapped. Build:
//   gcc -O1 -o egl_probe egl_probe.c -lEGL -lGLESv2 -l:libwayland-client.so.0
#define _POSIX_C_SOURCE 200809L
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

struct wl_display;
struct wl_display *wl_display_connect(const char *name);
void wl_display_disconnect(struct wl_display *display);

#ifndef EGL_DRM_RENDER_NODE_FILE_EXT
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#endif
#ifndef EGL_DRM_DEVICE_FILE_EXT
#define EGL_DRM_DEVICE_FILE_EXT 0x3233
#endif

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static int has_ext(const char *list, const char *name) {
    if (!list) return 0;
    size_t n = strlen(name);
    for (const char *p = list; (p = strstr(p, name)); p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) return 1;
    return 0;
}

int main(void) {
    double t0 = now_ms();
    struct wl_display *wl = wl_display_connect(NULL);
    if (!wl) { puts("wl_display_connect failed"); return 1; }
    const char *cext = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    printf("client EGL extensions: platform_wayland=%d device_enumeration=%d device_query=%d\n",
           has_ext(cext, "EGL_KHR_platform_wayland") || has_ext(cext, "EGL_EXT_platform_wayland"),
           has_ext(cext, "EGL_EXT_device_enumeration"), has_ext(cext, "EGL_EXT_device_query"));

    EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wl, NULL);
    EGLint maj = 0, min = 0;
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &maj, &min)) {
        printf("EGL init failed: 0x%x\n", eglGetError());
        wl_display_disconnect(wl);
        return 1;
    }
    double t1 = now_ms();
    const char *ext = eglQueryString(dpy, EGL_EXTENSIONS);
    printf("EGL %d.%d vendor=\"%s\" version=\"%s\" apis=\"%s\"\n", maj, min,
           eglQueryString(dpy, EGL_VENDOR), eglQueryString(dpy, EGL_VERSION),
           eglQueryString(dpy, EGL_CLIENT_APIS));

    PFNEGLQUERYDISPLAYATTRIBEXTPROC qda =
        (PFNEGLQUERYDISPLAYATTRIBEXTPROC)eglGetProcAddress("eglQueryDisplayAttribEXT");
    PFNEGLQUERYDEVICESTRINGEXTPROC qds =
        (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
    EGLAttrib dev = 0;
    if (qda && qds && qda(dpy, EGL_DEVICE_EXT, &dev) && dev) {
        const char *dext = qds((EGLDeviceEXT)dev, EGL_EXTENSIONS);
        const char *node = has_ext(dext, "EGL_EXT_device_drm_render_node")
                               ? qds((EGLDeviceEXT)dev, EGL_DRM_RENDER_NODE_FILE_EXT) : NULL;
        const char *card = has_ext(dext, "EGL_EXT_device_drm")
                               ? qds((EGLDeviceEXT)dev, EGL_DRM_DEVICE_FILE_EXT) : NULL;
        printf("EGL device: drm=%s render_node=%s\n", card ? card : "-", node ? node : "-");
    } else {
        puts("EGL device: not queryable");
    }

    const char *want[] = {
        "EGL_KHR_surfaceless_context", "EGL_KHR_no_config_context", "EGL_EXT_buffer_age",
        "EGL_KHR_partial_update", "EGL_EXT_swap_buffers_with_damage",
        "EGL_KHR_swap_buffers_with_damage", "EGL_EXT_present_opaque", "EGL_KHR_image_base",
        "EGL_EXT_image_dma_buf_import", "EGL_EXT_image_dma_buf_import_modifiers",
        "EGL_KHR_fence_sync", "EGL_ANDROID_native_fence_sync", "EGL_KHR_wait_sync",
        "EGL_IMG_context_priority", "EGL_EXT_create_context_robustness",
        "EGL_KHR_create_context_no_error", "EGL_KHR_gl_colorspace", "EGL_MESA_query_driver",
        "EGL_WL_bind_wayland_display", "EGL_KHR_create_context", NULL};
    printf("EGL display extensions present:");
    for (int i = 0; want[i]; i++) if (has_ext(ext, want[i])) printf(" %s", want[i] + 4);
    printf("\nEGL display extensions missing:");
    for (int i = 0; want[i]; i++) if (!has_ext(ext, want[i])) printf(" %s", want[i] + 4);
    puts("");

    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint cfg_attr[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                         EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                         EGL_NONE};
    EGLConfig cfg;
    EGLint ncfg = 0;
    eglChooseConfig(dpy, cfg_attr, &cfg, 1, &ncfg);
    printf("RGBA8888 ES3 window configs available: %d\n", ncfg);

    EGLContext ctx = EGL_NO_CONTEXT;
    int got_minor = -1;
    for (int m = 2; m >= 0 && ctx == EGL_NO_CONTEXT; m--) {
        EGLint ctx_attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, m, EGL_NONE};
        ctx = eglCreateContext(dpy, ncfg ? cfg : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctx_attr);
        if (ctx != EGL_NO_CONTEXT) got_minor = m;
    }
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        printf("GLES 3 context failed: 0x%x\n", eglGetError());
    } else {
        double t2 = now_ms();
        printf("GLES context requested 3.%d\n", got_minor);
        printf("GL_VENDOR=\"%s\"\nGL_RENDERER=\"%s\"\nGL_VERSION=\"%s\"\nGLSL=\"%s\"\n",
               glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION),
               glGetString(GL_SHADING_LANGUAGE_VERSION));
        GLint v[6] = {0};
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &v[0]);
        glGetIntegerv(GL_MAX_SAMPLES, &v[1]);
        glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &v[2]);
        glGetIntegerv(GL_NUM_EXTENSIONS, &v[3]);
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &v[4]);
        glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &v[5]);
        printf("max_texture=%d max_samples=%d max_array_layers=%d gl_extensions=%d "
               "program_binary_formats=%d max_frag_uniform_vec=%d\n",
               v[0], v[1], v[2], v[3], v[4], v[5]);
        const char *gw[] = {"GL_EXT_texture_format_BGRA8888", "GL_OES_EGL_image",
                            "GL_OES_EGL_image_external", "GL_EXT_buffer_storage", "GL_KHR_debug",
                            "GL_EXT_disjoint_timer_query", "GL_EXT_color_buffer_half_float",
                            "GL_KHR_parallel_shader_compile", "GL_EXT_shader_framebuffer_fetch",
                            "GL_EXT_texture_rg", "GL_EXT_sRGB_write_control",
                            "GL_KHR_robustness", "GL_EXT_robustness", NULL};
        printf("GL extensions present:");
        for (int i = 0; gw[i]; i++) {
            int found = 0;
            for (GLint j = 0; j < v[3] && !found; j++)
                found = strcmp((const char *)glGetStringi(GL_EXTENSIONS, (GLuint)j), gw[i]) == 0;
            if (found) printf(" %s", gw[i] + 3);
        }
        puts("");
        printf("timing_ms: connect+eglInitialize=%.1f context+makecurrent=%.1f\n", t1 - t0, t2 - t1);
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(dpy, ctx);
    }
    eglTerminate(dpy);
    eglReleaseThread();
    wl_display_disconnect(wl);
    return 0;
}
