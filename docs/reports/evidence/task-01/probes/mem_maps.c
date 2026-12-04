// Memory-floor probe: measures RSS/PSS of a minimal native Wayland + EGL/GLES3 +
// fontconfig/FreeType/HarfBuzz client at successive stages. Creates no visible
// surface (offscreen FBO only). Read-only with respect to the system.
// Build: gcc -O1 -o mem_floor mem_floor.c -lEGL -lGLESv2 -l:libwayland-client.so.0 -ldl
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct wl_display;
struct wl_display *wl_display_connect(const char *name);
void wl_display_disconnect(struct wl_display *display);

static long field_kb(const char *path, const char *key) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    long v = -1;
    size_t n = strlen(key);
    while (fgets(line, sizeof line, f))
        if (strncmp(line, key, n) == 0) { v = strtol(line + n, NULL, 10); break; }
    fclose(f);
    return v;
}

static void stage(const char *name) {
    printf("%-44s RSS %7.1f MiB  anon %6.1f  file %6.1f  PSS %6.1f MiB\n", name,
           field_kb("/proc/self/status", "VmRSS:") / 1024.0,
           field_kb("/proc/self/status", "RssAnon:") / 1024.0,
           field_kb("/proc/self/status", "RssFile:") / 1024.0,
           field_kb("/proc/self/smaps_rollup", "Pss:") / 1024.0);
}


static void top_maps(int n) {
    FILE *f = fopen("/proc/self/smaps", "r");
    char line[512], cur[300] = "";
    struct { char name[300]; long rss, pss; } agg[512];
    int na = 0;
    while (fgets(line, sizeof line, f)) {
        char perms[8]; unsigned long a, b;
        if (sscanf(line, "%lx-%lx %7s", &a, &b, perms) == 3) {
            char *p = strchr(line, '/'); if (!p) p = strchr(line, '[');
            snprintf(cur, sizeof cur, "%s", p ? p : "[anon]");
            cur[strcspn(cur, "\n")] = 0;
            continue;
        }
        long kb;
        if (sscanf(line, "Rss: %ld kB", &kb) == 1 || sscanf(line, "Pss: %ld kB", &kb) == 1) {
            int i; for (i = 0; i < na && strcmp(agg[i].name, cur); i++);
            if (i == na && na < 512) { snprintf(agg[na].name, 300, "%s", cur); agg[na].rss = agg[na].pss = 0; na++; }
            if (i < 512) { if (line[0] == 'R') agg[i].rss += kb; else agg[i].pss += kb; }
        }
    }
    fclose(f);
    for (int k = 0; k < n; k++) {
        int best = -1; for (int i = 0; i < na; i++) if (agg[i].rss >= 0 && (best < 0 || agg[i].rss > agg[best].rss)) best = i;
        if (best < 0) break;
        printf("   %7.1f MiB rss %6.1f MiB pss  %s\n", agg[best].rss / 1024.0, agg[best].pss / 1024.0, agg[best].name);
        agg[best].rss = -1;
    }
}

#define LOAD(lib, sym) void *sym = dlsym(lib, #sym); if (!sym) { printf("missing %s\n", #sym); return 1; }

int main(void) {
    stage("0 process start (libc+EGL/GLES stubs linked)");
    struct wl_display *wl = wl_display_connect(NULL);
    if (!wl) { puts("no wayland display"); return 1; }
    stage("1 wl_display_connect");

    EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wl, NULL);
    EGLint maj, min;
    if (!eglInitialize(dpy, &maj, &min)) { puts("eglInitialize failed"); return 1; }
    stage("2 eglInitialize (Wayland platform)");

    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        puts("context failed"); return 1;
    }
    stage("3 GLES3 context current");
    top_maps(10);

    // A bar-sized and a panel-sized render target, cleared and drawn once.
    GLuint tex[2], fbo[2];
    int dims[2][2] = {{1920, 48}, {800, 600}};
    glGenTextures(2, tex);
    glGenFramebuffers(2, fbo);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, dims[i][0], dims[i][1]);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
        glViewport(0, 0, dims[i][0], dims[i][1]);
        glClearColor(0.1f, 0.1f, 0.1f, 0.9f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    // Compile one trivial shader program, as every renderer needs at least one.
    const char *vs = "#version 300 es\nin vec2 p; void main(){gl_Position=vec4(p,0.,1.);}";
    const char *fs = "#version 300 es\nprecision mediump float; out vec4 c; uniform vec4 u; void main(){c=u;}";
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), prog;
    glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
    glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
    prog = glCreateProgram(); glAttachShader(prog, v); glAttachShader(prog, f); glLinkProgram(prog);
    glUseProgram(prog);
    glFinish();
    stage("4 2 FBOs (1920x48, 800x600) + shader + glFinish");

    void *fc = dlopen("libfontconfig.so.1", RTLD_NOW);
    void *ft = dlopen("libfreetype.so.6", RTLD_NOW);
    void *hb = dlopen("libharfbuzz.so.0", RTLD_NOW);
    if (!fc || !ft || !hb) { puts("font libs missing"); return 1; }
    LOAD(fc, FcInit) LOAD(fc, FcNameParse) LOAD(fc, FcConfigSubstitute) LOAD(fc, FcDefaultSubstitute)
    LOAD(fc, FcFontSort) LOAD(fc, FcFontMatch) LOAD(fc, FcPatternGetString)
    ((int (*)(void))FcInit)();
    void *pat = ((void *(*)(const unsigned char *))FcNameParse)((const unsigned char *)"sans-serif");
    ((int (*)(void *, void *, int))FcConfigSubstitute)(NULL, pat, 0);
    ((void (*)(void *))FcDefaultSubstitute)(pat);
    int res = 0;
    void *set = ((void *(*)(void *, void *, int, void **, int *))FcFontSort)(NULL, pat, 1, NULL, &res);
    void *m = ((void *(*)(void *, void *, int *))FcFontMatch)(NULL, pat, &res);
    unsigned char *file = NULL;
    ((int (*)(void *, const char *, int, unsigned char **))FcPatternGetString)(m, "file", 0, &file);
    (void)set;
    stage("5 fontconfig init + match + fallback sort");

    LOAD(ft, FT_Init_FreeType) LOAD(ft, FT_New_Face) LOAD(ft, FT_Set_Pixel_Sizes) LOAD(ft, FT_Load_Char)
    void *lib = NULL, *face = NULL;
    ((int (*)(void **))FT_Init_FreeType)(&lib);
    ((int (*)(void *, const char *, long, void **))FT_New_Face)(lib, (const char *)file, 0, &face);
    ((int (*)(void *, unsigned, unsigned))FT_Set_Pixel_Sizes)(face, 0, 16);
    for (unsigned long c = 32; c < 127; c++) ((int (*)(void *, unsigned long, int))FT_Load_Char)(face, c, 1 << 2);
    stage("6 FreeType face + 95 glyphs rasterized");

    LOAD(hb, hb_blob_create_from_file) LOAD(hb, hb_face_create) LOAD(hb, hb_font_create)
    LOAD(hb, hb_buffer_create) LOAD(hb, hb_buffer_add_utf8) LOAD(hb, hb_buffer_guess_segment_properties)
    LOAD(hb, hb_shape)
    void *blob = ((void *(*)(const char *))hb_blob_create_from_file)((const char *)file);
    void *hface = ((void *(*)(void *, unsigned))hb_face_create)(blob, 0);
    void *hfont = ((void *(*)(void *))hb_font_create)(hface);
    void *buf = ((void *(*)(void))hb_buffer_create)();
    const char *txt = "Workspace 3 \xe2\x80\x94 Firefox \xc8\x99i ceas 21:45";
    ((void (*)(void *, const char *, int, unsigned, int))hb_buffer_add_utf8)(buf, txt, -1, 0, -1);
    ((void (*)(void *))hb_buffer_guess_segment_properties)(buf);
    ((void (*)(void *, void *, const void *, unsigned))hb_shape)(hfont, buf, NULL, 0);
    stage("7 HarfBuzz face + shape one UTF-8 line");

    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    wl_display_disconnect(wl);
    return 0;
}
