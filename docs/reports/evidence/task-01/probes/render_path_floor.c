// Render-path memory-floor probe for JGT Shell Task 1 (research only).
// Compares the memory floor of two ways to draw a bar-sized surface plus text:
//   mode "shm": CPU raster (cairo/pixman) into memfd buffers, as a wl_shm client would.
//   mode "egl": EGL + GLES3 context + 2 FBOs, then the same Pango/cairo text path uploaded as a texture.
// Creates no Wayland surface and maps nothing on screen. Buffers are never sent to the compositor,
// so shared-memory buffers count fully in this process (a real wl_shm client shares them with the compositor).
// Build: gcc -O1 -o render_path_floor render_path_floor.c -lEGL -lGLESv2 -l:libwayland-client.so.0 -ldl
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

struct wl_display;
struct wl_display *wl_display_connect(const char *name);

static long kb(const char *path, const char *key) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    long v = 0, n = (long)strlen(key), found = 0;
    while (fgets(line, sizeof line, f))
        if (strncmp(line, key, n) == 0) { v += strtol(line + n, NULL, 10); found = 1; }
    fclose(f);
    return found ? v : -1;
}

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void stage(const char *name) {
    long uss = kb("/proc/self/smaps_rollup", "Private_Clean:") + kb("/proc/self/smaps_rollup", "Private_Dirty:");
    printf("%-46s RSS %6.1f  anon %5.1f  file %5.1f  shmem %5.1f  PSS %5.1f  USS %5.1f MiB\n", name,
           kb("/proc/self/status", "VmRSS:") / 1024.0, kb("/proc/self/status", "RssAnon:") / 1024.0,
           kb("/proc/self/status", "RssFile:") / 1024.0, kb("/proc/self/status", "RssShmem:") / 1024.0,
           kb("/proc/self/smaps_rollup", "Pss:") / 1024.0, uss / 1024.0);
    fflush(stdout);
}

typedef void *P;
#define SYM(lib, name, ret, args) ret (*name) args = (ret (*) args)dlsym(lib, #name); if (!name) { printf("missing %s\n", #name); return 1; }

static unsigned char *shm_buffer(int w, int h) {
    int fd = memfd_create("jgt-probe-shm", MFD_CLOEXEC);
    size_t sz = (size_t)w * h * 4;
    if (fd < 0 || ftruncate(fd, (off_t)sz) != 0) return NULL;
    unsigned char *p = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    memset(p, 0, sz);
    return p;
}

int main(int argc, char **argv) {
    int egl = argc > 1 && strcmp(argv[1], "egl") == 0;
    printf("mode=%s\n", egl ? "egl" : "shm");
    stage("0 process start");
    struct wl_display *wl = wl_display_connect(NULL);
    if (!wl) { puts("no wayland display"); return 1; }
    stage("1 wl_display_connect");

    GLuint tex[3] = {0};
    if (egl) {
        double t0 = now_ms();
        EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wl, NULL);
        EGLint maj, min;
        if (!eglInitialize(dpy, &maj, &min)) { puts("eglInitialize failed"); return 1; }
        double t1 = now_ms();
        stage("2 eglInitialize");
        eglBindAPI(EGL_OPENGL_ES_API);
        EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
        EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
        if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { puts("context failed"); return 1; }
        double t2 = now_ms();
        printf("renderer: %s | timing_ms: connect+init=%.1f context=%.1f\n", (const char *)glGetString(GL_RENDERER), t1 - t0, t2 - t1);
        stage("3 GLES3 context current");
        GLuint fbo[2];
        int dims[2][2] = {{1920, 48}, {800, 600}};
        glGenTextures(2, tex); glGenFramebuffers(2, fbo);
        for (int i = 0; i < 2; i++) {
            glBindTexture(GL_TEXTURE_2D, tex[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, dims[i][0], dims[i][1], 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
            glClearColor(0.03f, 0.03f, 0.03f, 1.0f); glClear(GL_COLOR_BUFFER_BIT);
        }
        // Same trivial program as mem_floor.c, plus one draw, so the shader-compiler cost is included.
        const char *vs = "#version 300 es\nin vec2 p; void main(){gl_Position=vec4(p,0.,1.);}";
        const char *fs = "#version 300 es\nprecision mediump float; out vec4 c; uniform vec4 u; void main(){c=u;}";
        GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), prog;
        glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
        glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
        prog = glCreateProgram(); glAttachShader(prog, v); glAttachShader(prog, f); glLinkProgram(prog);
        glUseProgram(prog);
        GLint linked = 0; glGetProgramiv(prog, GL_LINK_STATUS, &linked);
        static const float tri[] = {-1, -1, 3, -1, -1, 3};
        GLuint vbo; glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
        glUniform4f(glGetUniformLocation(prog, "u"), 0.2f, 0.2f, 0.2f, 1.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFinish();
        printf("program linked=%d\n", linked);
        stage("4 2 FBOs (1920x48, 800x600) + shader + draw");
    } else {
        // Double-buffered bar (1920x48) and panel (800x600), as a wl_shm client would allocate.
        if (!shm_buffer(1920, 48) || !shm_buffer(1920, 48) || !shm_buffer(800, 600) || !shm_buffer(800, 600)) { puts("memfd failed"); return 1; }
        stage("4 2x2 memfd buffers (bar 1920x48, panel 800x600)");
    }

    P cairo = dlopen("libcairo.so.2", RTLD_NOW);
    if (!cairo) { puts("no cairo"); return 1; }
    SYM(cairo, cairo_image_surface_create, P, (int, int, int));
    SYM(cairo, cairo_create, P, (P));
    SYM(cairo, cairo_set_source_rgba, void, (P, double, double, double, double));
    SYM(cairo, cairo_paint, void, (P));
    SYM(cairo, cairo_rectangle, void, (P, double, double, double, double));
    SYM(cairo, cairo_fill, void, (P));
    SYM(cairo, cairo_move_to, void, (P, double, double));
    SYM(cairo, cairo_surface_flush, void, (P));
    SYM(cairo, cairo_image_surface_get_data, unsigned char *, (P));
    P surf = cairo_image_surface_create(0 /* ARGB32 */, 1920, 48);
    P cr = cairo_create(surf);
    cairo_set_source_rgba(cr, 0.03, 0.03, 0.03, 1); cairo_paint(cr);
    cairo_set_source_rgba(cr, 0.08, 0.08, 0.08, 1);
    for (int i = 0; i < 12; i++) { cairo_rectangle(cr, 8 + i * 150, 6, 140, 36); cairo_fill(cr); }
    cairo_surface_flush(surf);
    stage("5 cairo/pixman: 12 rects into 1920x48");

    P pango = dlopen("libpango-1.0.so.0", RTLD_NOW);
    P pc = dlopen("libpangocairo-1.0.so.0", RTLD_NOW);
    if (!pango || !pc) { puts("no pango"); return 1; }
    SYM(pc, pango_cairo_create_layout, P, (P));
    SYM(pc, pango_cairo_show_layout, void, (P, P));
    SYM(pango, pango_font_description_from_string, P, (const char *));
    SYM(pango, pango_layout_set_font_description, void, (P, P));
    SYM(pango, pango_layout_set_text, void, (P, const char *, int));
    SYM(pango, pango_layout_get_pixel_size, void, (P, int *, int *));
    P layout = pango_cairo_create_layout(cr);
    pango_layout_set_font_description(layout, pango_font_description_from_string("Sans 11"));
    pango_layout_set_text(layout, "Workspaces 1 2 3  |  Firefox - JGT Shell  |  Mon 4 Dec 22:30  |  CPU 3%  RAM 41%  Vol 45%", -1);
    int w, h; pango_layout_get_pixel_size(layout, &w, &h);
    cairo_set_source_rgba(cr, 1, 1, 1, 1); cairo_move_to(cr, 16, 14); pango_cairo_show_layout(cr, layout);
    cairo_surface_flush(surf);
    stage("6 Pango layout + render one Latin line");

    pango_layout_set_text(layout, "Fallback: ăîșțâ ĂÎȘȚÂ αβγ АБВ 日本語 한국어 ✓ → ★ 😀 🎵", -1);
    pango_layout_get_pixel_size(layout, &w, &h);
    pango_cairo_show_layout(cr, layout);
    cairo_surface_flush(surf);
    stage("7 + fallback line (Romanian, Greek, CJK, emoji)");

    if (egl) {
        glBindTexture(GL_TEXTURE_2D, tex[0]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1920, 48, GL_RGBA, GL_UNSIGNED_BYTE, cairo_image_surface_get_data(surf));
        glFinish();
        stage("8 upload text surface as texture");
    }
    return 0;
}
