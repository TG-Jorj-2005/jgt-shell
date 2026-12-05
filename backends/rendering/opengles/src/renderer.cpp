#include <jgt/gles/renderer.hpp>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <string>
#include <utility>

#include <jgt/wayland/egl_window_bridge.hpp>

#include "batch.hpp"
#include "gl_objects.hpp"
#include "quad_frag.hpp"
#include "quad_vert.hpp"
#include "vendor_pin.hpp"

#if defined(__SANITIZE_THREAD__)
#define JGT_GLES_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define JGT_GLES_TSAN 1
#endif
#endif

namespace jgt::gles {
namespace {

using namespace engine;
using namespace detail;

// Mesa copies client memory in its own uninstrumented loops, so ThreadSanitizer never sees the
// driver read an upload buffer. tests/sanitizers/tsan.supp also suppresses data races with a
// libgallium frame (Mesa-internal shader-thread allocations). Under TSan, every byte of an
// upload is read here, in instrumented JGT code, before the driver gets it. A JGT thread that
// still writes the buffer is then reported with JGT-only stacks, which the suppression does not
// cover. Other builds compile this to nothing.
void observeUploadBytes([[maybe_unused]] std::span<const std::byte> bytes) noexcept {
#ifdef JGT_GLES_TSAN
    std::byte folded{};
    for (const auto byte : bytes) {
        folded |= byte;
    }
    [[maybe_unused]] volatile std::byte sink = folded;
#endif
}

template <class Proc>
Proc proc(const char* name) {
    return reinterpret_cast<Proc>(eglGetProcAddress(name));
}

std::string graphicsString(const char* value) {
    std::string text;
    for (std::size_t i = 0; value && i < 256 && value[i] != '\0'; ++i) {
        const auto character = value[i];
        text += character >= ' ' && character <= '~' ? character : '?';
    }
    return text;
}

bool extension(const char* extensions, std::string_view wanted) {
    std::string_view list = extensions ? extensions : "";
    while (!list.empty()) {
        const auto end = list.find(' ');
        if (list.substr(0, end) == wanted) {
            return true;
        }
        if (end == list.npos) {
            break;
        }
        list.remove_prefix(end + 1);
    }
    return false;
}

bool glExtension(std::string_view name, GLint count) {
    for (GLint i = 0; i < count; ++i) {
        const auto* value = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (value && name == value) {
            return true;
        }
    }
    return false;
}

auto graphicsError(std::string_view message) {
    return fail(ErrorCode::GPU_002, message);
}

auto targetError(std::string_view message) {
    return fail(ErrorCode::WAYLAND_004, message);
}

auto lostError() {
    return fail(ErrorCode::GPU_003, "Graphics context was lost or reset");
}

std::array<EGLint, 4> eglRect(PhysicalRect rect, PhysicalSize size) {
    rect = flipY(rect, size);
    return {rect.x, rect.y, rect.width, rect.height};
}

struct FrameGeometry {
    PhysicalSize size;
    Scale scale;
    Color clearColor;
    std::uint64_t generation;

    bool operator==(const FrameGeometry& other) const {
        return size == other.size && scale.x == other.scale.x && scale.y == other.scale.y &&
               clearColor == other.clearColor && generation == other.generation;
    }
};

struct Target {
    wayland::Surface* owner = nullptr;
    std::unique_ptr<wayland::EglWindowBridge> window;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    std::uint64_t resizeGeneration = 0;
    // Geometry of the last presented frame; reset by an abandoned or failed frame.
    std::optional<FrameGeometry> lastFrame;
    RepairHistory history;
    TargetRenderStats stats;
    bool intervalSet = false;
    bool damageRegionSet = false;

    Target() = default;
    Target(wayland::Surface& value, std::unique_ptr<wayland::EglWindowBridge> bridge)
        : owner(&value), window(std::move(bridge)) {}
    ~Target() { releaseSurface(); }

    void releaseSurface() noexcept {
        if (surface != EGL_NO_SURFACE) {
            eglDestroySurface(display, surface);
            surface = EGL_NO_SURFACE;
        }
        intervalSet = false;
        resizeGeneration = 0;
        lastFrame.reset();
        history.reset();
        stats = {};
        damageRegionSet = false;
    }
};

struct TextureRecord {
    Texture object;
    PhysicalSize size;
    TextureFormat format;
    std::size_t bytes;
};

struct ActiveFrame {
    FramePlan plan;
    FrameGeometry geometry;
    PhysicalRect sceneDamage;
    PhysicalRect repair;
    bool partial;
    std::size_t verticesUsed = 0;
    std::size_t indicesUsed = 0;
    bool failed = false;
};

struct Uniforms {
    GLint viewport, mode, size, radii, borderWidth, borderColor;
    GLint stopCount, gradientLine, stopOffsets, stopColors;
    GLint clipCount;
};

constexpr auto vertexCapacity = static_cast<GLsizeiptr>(maxQuads * 4 * sizeof(Vertex));
constexpr auto indexCapacity = static_cast<GLsizeiptr>(maxQuads * 6 * sizeof(std::uint32_t));
static_assert(maxClipDepth == 64); // Matches ClipMasks in quad.frag.glsl.
constexpr std::size_t clipFloats = 3 * 4; // Three std140 vec4 rows per mask.
constexpr auto clipMaskBytes = static_cast<GLsizeiptr>(clipFloats * sizeof(GLfloat));
constexpr auto clipCapacity = static_cast<GLsizeiptr>(maxClipDepth) * clipMaskBytes;
constexpr GLuint clipBinding = 0;
constexpr auto maxTargets = 64U;
constexpr auto maxTextures = 4096U;

void orphanStream() {
    glBufferData(GL_ARRAY_BUFFER, vertexCapacity, nullptr, GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indexCapacity, nullptr, GL_STREAM_DRAW);
}

void configureVertices(std::size_t start) {
    constexpr auto stride = static_cast<GLsizei>(sizeof(Vertex));
    constexpr std::array offsets{offsetof(Vertex, pixel), offsetof(Vertex, local),
                                 offsetof(Vertex, uv), offsetof(Vertex, color)};
    for (GLuint i = 0; i < offsets.size(); ++i) {
        glVertexAttribPointer(i, i == 3 ? 4 : 2, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(start + offsets[i]));
    }
}

void setColor(GLint location, Color value) {
    glUniform4f(location, value.r, value.g, value.b, value.a);
}

void setScissor(PhysicalRect box, PhysicalSize size) {
    box = flipY(box, size);
    glScissor(box.x, box.y, box.width, box.height);
}

void setStyle(const Uniforms& u, const BatchKey& key, std::span<const ClipMask> masks, GLuint texture) {
    glUniform1i(u.mode, static_cast<GLint>(key.mode));
    glBindTexture(GL_TEXTURE_2D, texture);
    GLsizei count = 0;
    if (key.mask) {
        std::array<GLfloat, maxClipDepth * clipFloats> data;
        auto out = data.begin();
        for (auto index = key.mask; index; ++count) {
            const auto& clip = masks[index - 1];
            const auto& t = clip.pixelToLocal;
            const std::array values{t.xx, t.xy, t.tx, 0.0F, t.yx, t.yy, t.ty, 0.0F,
                                    clip.size.width, clip.size.height, clip.radius, 0.0F};
            out = std::ranges::copy(values, out).out;
            index = clip.parent;
        }
        glBufferSubData(GL_UNIFORM_BUFFER, 0, count * clipMaskBytes, data.data());
    }
    glUniform1i(u.clipCount, count);
    if (key.mode != Mode::Rounded) {
        return;
    }
    const auto& rounded = key.rounded;
    const auto& r = rounded.radii;
    glUniform2f(u.size, rounded.size.width, rounded.size.height);
    glUniform4f(u.radii, r.topLeft, r.topRight, r.bottomRight, r.bottomLeft);
    glUniform1f(u.borderWidth, rounded.borderWidth);
    setColor(u.borderColor, rounded.border);
    const auto& g = rounded.gradient;
    glUniform1i(u.stopCount, g.count);
    if (g.count) {
        glUniform4f(u.gradientLine, g.start.x, g.start.y, g.end.x, g.end.y);
        glUniform4f(u.stopOffsets, g.stops[0].offset, g.stops[1].offset,
                    g.stops[2].offset, g.stops[3].offset);
        std::array<float, 16> colors{};
        for (std::size_t i = 0; i < g.count; ++i) {
            const auto c = g.stops[i].color;
            colors[i * 4] = c.r;
            colors[i * 4 + 1] = c.g;
            colors[i * 4 + 2] = c.b;
            colors[i * 4 + 3] = c.a;
        }
        glUniform4fv(u.stopColors, g.count, colors.data());
    }
}

Shader compile(GLenum stage, std::string_view source) {
    Shader shader(glCreateShader(stage));
    if (shader.get()) {
        const auto* bytes = source.data();
        const auto length = static_cast<GLint>(source.size());
        glShaderSource(shader.get(), 1, &bytes, &length);
        glCompileShader(shader.get());
    }
    return shader;
}

} // namespace

struct Renderer::Impl {
    explicit Impl(RendererOptions supplied) : options(std::move(supplied)) {}
    ~Impl() { shutdown(); }

    RendererOptions options;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config = nullptr;
    wl_display* nativeDisplay = nullptr;
    Target* bound = nullptr;
    PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC createWindowExt = nullptr;
    PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC swapDamage = nullptr;
    PFNEGLSETDAMAGEREGIONKHRPROC setDamageRegion = nullptr;
    bool bufferAge = false;
    PFNGLGETGRAPHICSRESETSTATUSKHRPROC resetStatus = nullptr;
    bool initialized = false;
    bool surfaceless = false;
    bool lost = false;
    bool recoveryAttempted = false;
    std::map<std::uint64_t, std::unique_ptr<Target>> targets;
    std::map<std::uint64_t, TextureRecord> textures;
    Program program;
    Buffer vbo;
    Buffer ibo;
    Buffer clipBuffer;
    VertexArray vao;
    Uniforms uniforms{};
    std::string renderer;
    std::string eglVendor, eglVersion, glVendor, glVersion;
    bool software = false;
    GLint maxTextureSize = 0;
    std::array<GLint, 2> maxViewport{};
    Geometry geometry;
    std::optional<ActiveFrame> frame;
    RenderStats counters;
    std::uint64_t nextTarget = 1;
    std::uint64_t nextTexture = 1;
    std::uint64_t nextFrame = 1;

    Result<void> init(const std::filesystem::path& vendorLibraryFile = {}, VendorPinResult* = nullptr);
    Result<void> makeSurface(Target& target);
    Result<void> makeCurrent(Target* target);
    Result<void> resourcesCurrent();
    Result<void> createPipeline();
    Result<FramePlan> startFrame(TargetId id, Target& target, const FrameInput& input, EGLint age,
                                 bool canSetDamageRegion = false);
    PresentReceipt recordPresented(Target& target, const ActiveFrame& frame) noexcept;
    void shutdown() noexcept;
    void unbind() noexcept;
    Result<void> checkGl(std::string_view message);
    Result<void> checkReset();
    std::unexpected<Error> eglError(std::string_view message);
    std::unexpected<Error> shaderError(std::string_view message, GLuint object, bool linking = false);
    bool active(const FramePlan& plan) const noexcept {
        return frame && plan.target == frame->plan.target && plan.serial == frame->plan.serial;
    }
};

std::unexpected<Error> Renderer::Impl::eglError(std::string_view message) {
    const auto code = eglGetError();
    if (code == EGL_CONTEXT_LOST) {
        lost = true;
        return lostError();
    }
    return fail(ErrorCode::GPU_001, message, code);
}

Result<void> Renderer::Impl::checkReset() {
    if (lost || (resetStatus && resetStatus() != GL_NO_ERROR)) {
        lost = true;
        return lostError();
    }
    return {};
}

Result<void> Renderer::Impl::checkGl(std::string_view message) {
    if (auto reset = checkReset(); !reset) {
        return reset;
    }
    const auto error = glGetError();
    if (error == GL_CONTEXT_LOST_KHR) {
        lost = true;
        return lostError();
    }
    if (error != GL_NO_ERROR) {
        return fail(ErrorCode::GPU_002, message, static_cast<int>(error));
    }
    return {};
}

Result<void> Renderer::Impl::makeSurface(Target& target) {
    target.display = display;
    if (createWindowExt) {
        target.surface = createWindowExt(display, config, target.window->window(), nullptr);
    } else {
        target.surface = eglCreatePlatformWindowSurface(display, config, target.window->window(), nullptr);
    }
    if (target.surface == EGL_NO_SURFACE) {
        return eglError("Could not create the Wayland EGL window surface");
    }
    return {};
}

Result<void> Renderer::Impl::makeCurrent(Target* target) {
    if (lost) {
        return lostError();
    }
    const auto surface = target ? target->surface : EGL_NO_SURFACE;
    if (eglGetCurrentContext() != context || bound != target) {
        if (!eglMakeCurrent(display, surface, surface, context)) {
            return eglError("Could not make the GLES context current");
        }
        bound = target;
    }
    if (auto reset = checkReset(); !reset) {
        return reset;
    }
    if (target && !target->intervalSet) {
        if (!eglSwapInterval(display, 0)) {
            return eglError("Could not set EGL swap interval to zero");
        }
        target->intervalSet = true;
    }
    return {};
}

Result<void> Renderer::Impl::resourcesCurrent() {
    if (bound) {
        return makeCurrent(bound);
    }
    if (surfaceless || lost) {
        return makeCurrent(nullptr);
    }
    if (!targets.empty()) {
        return makeCurrent(targets.begin()->second.get());
    }
    return graphicsError("Attach a configured target to access GLES textures");
}

void Renderer::Impl::unbind() noexcept {
    if (context != EGL_NO_CONTEXT && eglGetCurrentContext() == context) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    bound = nullptr;
}

void Renderer::Impl::shutdown() noexcept {
    frame.reset();
    if (context != EGL_NO_CONTEXT) {
        bool canDelete = !lost && eglGetCurrentContext() == context;
        if (!canDelete && !lost && surfaceless) {
            canDelete = eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context) == EGL_TRUE;
        }
        if (!canDelete) {
            // Destroying the context releases objects when it cannot be bound.
            for (auto& [id, texture] : textures) {
                texture.object.release();
            }
            vao.release();
            vbo.release();
            ibo.release();
            clipBuffer.release();
            program.release();
        }
        textures.clear();
        vao.reset();
        vbo.reset();
        ibo.reset();
        clipBuffer.reset();
        program.reset();
        unbind();
    }
    for (auto& [id, target] : targets) {
        target->releaseSurface();
    }
    if (context != EGL_NO_CONTEXT) {
        eglDestroyContext(display, context);
    }
    if (initialized) {
        eglTerminate(display);
    }
    display = EGL_NO_DISPLAY;
    context = EGL_NO_CONTEXT;
    config = nullptr;
    initialized = false;
    surfaceless = false;
    resetStatus = nullptr;
    createWindowExt = nullptr;
    swapDamage = nullptr;
    setDamageRegion = nullptr;
    bufferAge = false;
    counters = {};
}

Result<void> Renderer::Impl::init(const std::filesystem::path& vendorLibraryFile, VendorPinResult* pinResult) {
    VendorPin pin(vendorLibraryFile);
    const auto* clientExtensions = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    display = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, nativeDisplay, nullptr);
    if (display == EGL_NO_DISPLAY && extension(clientExtensions, "EGL_EXT_platform_base") &&
        extension(clientExtensions, "EGL_EXT_platform_wayland")) {
        const auto extDisplay = proc<PFNEGLGETPLATFORMDISPLAYEXTPROC>("eglGetPlatformDisplayEXT");
        createWindowExt = proc<PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC>("eglCreatePlatformWindowSurfaceEXT");
        if (extDisplay && createWindowExt) {
            display = extDisplay(EGL_PLATFORM_WAYLAND_EXT, nativeDisplay, nullptr);
        }
    }
    // GLVND reads the vendor list once, at the first EGL call above. Clear the pin before
    // eglInitialize, which starts driver threads that may call getenv concurrently.
    pin.clear();
    if (pinResult) {
        *pinResult = pin.result;
    }
    if (display == EGL_NO_DISPLAY) {
        return eglError("Could not obtain an EGL display for the Wayland connection");
    }
    EGLint major = 0;
    EGLint minor = 0;
    if (!eglInitialize(display, &major, &minor)) {
        return eglError("Could not initialize EGL on the Wayland display");
    }
    initialized = true;
    eglVendor = graphicsString(eglQueryString(display, EGL_VENDOR));
    eglVersion = graphicsString(eglQueryString(display, EGL_VERSION));
    const auto* extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (major == 1 && minor < 5) {
        if (!extension(clientExtensions, "EGL_EXT_platform_wayland") ||
            !extension(clientExtensions, "EGL_EXT_platform_base")) {
            return fail(ErrorCode::GPU_001, "EGL 1.4 requires EXT platform Wayland support");
        }
        createWindowExt = proc<PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC>("eglCreatePlatformWindowSurfaceEXT");
        if (!createWindowExt) {
            return fail(ErrorCode::GPU_001, "EGL EXT platform window entry point is unavailable");
        }
    }
    constexpr EGLint configAttrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_SAMPLE_BUFFERS, 0, EGL_NONE
    };
    EGLint count = 0;
    if (!eglChooseConfig(display, configAttrs, nullptr, 0, &count)) {
        return eglError("Could not enumerate EGL window configurations");
    }
    if (count <= 0) {
        return fail(ErrorCode::GPU_001, "No EGL window configurations support GLES 3 and RGBA8");
    }
    std::vector<EGLConfig> configs(static_cast<std::size_t>(count));
    if (!eglChooseConfig(display, configAttrs, configs.data(), count, &count)) {
        return eglError("Could not enumerate EGL window configurations");
    }
    for (EGLint i = 0; i < count; ++i) {
        const auto candidate = configs[static_cast<std::size_t>(i)];
        EGLint rgba = 0;
        EGLint minimumInterval = 1;
        EGLint samples = 1;
        if (eglGetConfigAttrib(display, candidate, EGL_BUFFER_SIZE, &rgba) && rgba == 32 &&
            eglGetConfigAttrib(display, candidate, EGL_MIN_SWAP_INTERVAL, &minimumInterval) &&
            minimumInterval == 0 &&
            eglGetConfigAttrib(display, candidate, EGL_SAMPLE_BUFFERS, &samples) && samples == 0) {
            config = candidate;
            break;
        }
    }
    if (!config) {
        return fail(ErrorCode::GPU_001, "No RGBA8 EGL window configuration supports swap interval zero");
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        return eglError("Could not bind the EGL OpenGL ES API");
    }
    constexpr EGLint baseline[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    constexpr EGLint robust[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3, EGL_CONTEXT_OPENGL_ROBUST_ACCESS_EXT, EGL_TRUE,
        EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT, EGL_LOSE_CONTEXT_ON_RESET_EXT, EGL_NONE
    };
    context = eglCreateContext(display, config, EGL_NO_CONTEXT,
                               extension(extensions, "EGL_EXT_create_context_robustness") ? robust : baseline);
    if (context == EGL_NO_CONTEXT) {
        const auto error = eglError("Could not create the GLES 3.0 context");
        return error.error().code == ErrorCode::GPU_003 ? error :
            fail(ErrorCode::GPU_002, error.error().message, error.error().systemError);
    }
    surfaceless = extension(extensions, "EGL_KHR_surfaceless_context");
    if (extension(extensions, "EGL_KHR_swap_buffers_with_damage")) {
        swapDamage = proc<PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC>("eglSwapBuffersWithDamageKHR");
    }
    if (!swapDamage && extension(extensions, "EGL_EXT_swap_buffers_with_damage")) {
        swapDamage = proc<PFNEGLSWAPBUFFERSWITHDAMAGEEXTPROC>("eglSwapBuffersWithDamageEXT");
    }
    bufferAge = extension(extensions, "EGL_EXT_buffer_age");
    if (extension(extensions, "EGL_KHR_partial_update")) {
        setDamageRegion = proc<PFNEGLSETDAMAGEREGIONKHRPROC>("eglSetDamageRegionKHR");
    }

    for (auto& [id, target] : targets) {
        if (auto made = makeSurface(*target); !made) {
            return made;
        }
    }
    if (auto current = resourcesCurrent(); !current) {
        return current;
    }
    GLint glMajor = 0;
    GLint glMinor = 0;
    GLint extensionCount = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &glMajor);
    glGetIntegerv(GL_MINOR_VERSION, &glMinor);
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
    if (glMajor < 3) {
        return graphicsError("EGL did not provide the required GLES 3.0 baseline");
    }
    if (glMajor > 3 || glMinor >= 2) {
        resetStatus = proc<PFNGLGETGRAPHICSRESETSTATUSKHRPROC>("glGetGraphicsResetStatus");
    }
    if (!resetStatus && glExtension("GL_KHR_robustness", extensionCount)) {
        resetStatus = proc<PFNGLGETGRAPHICSRESETSTATUSKHRPROC>("glGetGraphicsResetStatusKHR");
    }
    if (!resetStatus && glExtension("GL_EXT_robustness", extensionCount)) {
        resetStatus = proc<PFNGLGETGRAPHICSRESETSTATUSEXTPROC>("glGetGraphicsResetStatusEXT");
    }
    if (glExtension("GL_KHR_parallel_shader_compile", extensionCount)) {
        if (const auto compiler = proc<PFNGLMAXSHADERCOMPILERTHREADSKHRPROC>("glMaxShaderCompilerThreadsKHR")) {
            compiler(2);
        }
    }
    renderer = graphicsString(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    glVendor = graphicsString(reinterpret_cast<const char*>(glGetString(GL_VENDOR)));
    glVersion = graphicsString(reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    std::string lowercase = renderer;
    std::ranges::transform(lowercase, lowercase.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    software = lowercase.contains("llvmpipe") || lowercase.contains("softpipe") ||
        lowercase.contains("swrast") || lowercase.contains("swiftshader") ||
        lowercase.contains("software rasterizer");
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxViewport.data());
    if (auto ready = checkGl("Could not query GLES renderer capabilities"); !ready) {
        return ready;
    }
    return createPipeline();
}

std::unexpected<Error> Renderer::Impl::shaderError(std::string_view message, GLuint object, bool linking) {
    if (auto reset = checkReset(); !reset) {
        return std::unexpected(reset.error());
    }
    auto error = graphicsError(message);
    if (options.shaderDiagnostic) {
        std::array<char, 512> log{};
        GLsizei length = 0;
        if (object) {
            if (linking) {
                glGetProgramInfoLog(object, static_cast<GLsizei>(log.size()), &length, log.data());
            } else {
                glGetShaderInfoLog(object, static_cast<GLsizei>(log.size()), &length, log.data());
            }
        }
        const auto text = std::string_view(log.data(), static_cast<std::size_t>(length));
        std::string excerpt;
        std::size_t pos = 0;
        for (int line = 0; line < 3 && pos < text.size(); ++line) {
            const auto end = text.find('\n', pos);
            const auto lineText = text.substr(pos, end == text.npos ? end : end - pos);
            // Driver logs may contain paths. Keep only printable, path-free lines.
            if (lineText.find_first_of("/\\") == text.npos) {
                for (const char c : lineText) {
                    excerpt += c >= ' ' && c <= '~' ? c : ' ';
                }
                excerpt += '\n';
            }
            if (end == text.npos) {
                break;
            }
            pos = end + 1;
        }
        try {
            options.shaderDiagnostic(error.error(), excerpt);
        } catch (...) {
            // The typed shader error remains available even if the sink fails.
        }
    }
    return error;
}

Result<void> Renderer::Impl::createPipeline() {
    const auto vertex = compile(GL_VERTEX_SHADER, shaders::quadVert);
    const auto fragment = compile(GL_FRAGMENT_SHADER, shaders::quadFrag);
    GLint vertexOk = GL_FALSE;
    GLint fragmentOk = GL_FALSE;
    if (vertex.get()) {
        glGetShaderiv(vertex.get(), GL_COMPILE_STATUS, &vertexOk);
    }
    if (fragment.get()) {
        glGetShaderiv(fragment.get(), GL_COMPILE_STATUS, &fragmentOk);
    }
    if (vertexOk != GL_TRUE) {
        return shaderError("GLES quad vertex shader compilation failed", vertex.get());
    }
    if (fragmentOk != GL_TRUE) {
        return shaderError("GLES quad fragment shader compilation failed", fragment.get());
    }
    program = Program(glCreateProgram());
    GLint linked = GL_FALSE;
    const auto name = program.get();
    if (name) {
        glAttachShader(name, vertex.get());
        glAttachShader(name, fragment.get());
        glLinkProgram(name);
        glGetProgramiv(name, GL_LINK_STATUS, &linked);
        glDetachShader(name, vertex.get());
        glDetachShader(name, fragment.get());
    }
    if (linked != GL_TRUE) {
        return shaderError("GLES quad program link failed", name, true);
    }
    const auto uniform = [&](const char* key) { return glGetUniformLocation(name, key); };
    uniforms = {uniform("viewport"), uniform("mode"), uniform("rectSize"), uniform("radii"),
                uniform("borderWidth"), uniform("borderColor"), uniform("stopCount"), uniform("gradientLine"),
                uniform("stopOffsets"), uniform("stopColors[0]"), uniform("clipCount")};
    const auto clipBlock = glGetUniformBlockIndex(name, "ClipMasks");
    if (clipBlock == GL_INVALID_INDEX) {
        return graphicsError("Could not locate the GLES clip uniform block");
    }
    glUniformBlockBinding(name, clipBlock, clipBinding);
    glUseProgram(name);
    glUniform1i(uniform("atlas"), 0);
    vbo = Buffer::create();
    ibo = Buffer::create();
    clipBuffer = Buffer::create();
    vao = VertexArray::create();
    if (!vbo.get() || !ibo.get() || !clipBuffer.get() || !vao.get()) {
        return graphicsError("Could not allocate GLES quad stream objects");
    }
    glBindBuffer(GL_UNIFORM_BUFFER, clipBuffer.get());
    glBufferData(GL_UNIFORM_BUFFER, clipCapacity, nullptr, GL_DYNAMIC_DRAW);
    glBindVertexArray(vao.get());
    for (GLuint i = 0; i < 4; ++i) {
        glEnableVertexAttribArray(i);
    }
    return checkGl("Could not set up the GLES quad pipeline");
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;

Result<std::unique_ptr<Renderer>> Renderer::create(
    wayland::Surface& first, RendererOptions options, VendorPinResult* pinResult) try {
    if (pinResult) {
        *pinResult = VendorPinResult::NotRequested;
    }
    auto window = wayland::EglWindowBridge::create(first);
    if (!window) {
        return std::unexpected(window.error());
    }
    auto vendorLibraryFile = std::exchange(options.vendorLibraryFile, {});
    auto impl = std::make_unique<Impl>(std::move(options));
    impl->nativeDisplay = (*window)->display();
    impl->targets.emplace(impl->nextTarget++, std::make_unique<Target>(first, std::move(*window)));
    if (auto ready = impl->init(vendorLibraryFile, pinResult); !ready) {
        return std::unexpected(ready.error());
    }
    return std::unique_ptr<Renderer>(new Renderer(std::move(impl)));
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not allocate the GLES renderer");
}

Result<TargetId> Renderer::attach(wayland::Surface& owner) try {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    for (const auto& [id, target] : p.targets) {
        if (target->owner == &owner) {
            return TargetId{id};
        }
    }
    if (p.targets.size() >= maxTargets || p.nextTarget == 0) {
        return fail(ErrorCode::RES_002, "GLES target capacity reached");
    }
    auto bridge = wayland::EglWindowBridge::create(owner);
    if (!bridge) {
        return std::unexpected(bridge.error());
    }
    if ((*bridge)->display() != p.nativeDisplay) {
        return targetError("The target belongs to a different Wayland display");
    }
    auto target = std::make_unique<Target>(owner, std::move(*bridge));
    if (auto made = p.makeSurface(*target); !made) {
        return std::unexpected(made.error());
    }
    const auto id = p.nextTarget++;
    p.targets.emplace(id, std::move(target));
    return TargetId{id};
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not allocate a GLES target");
}

void Renderer::detach(TargetId id) noexcept {
    auto& p = *impl_;
    const auto it = p.targets.find(id.value);
    if (it == p.targets.end()) {
        return;
    }
    if (p.frame && p.frame->plan.target == id) {
        p.frame.reset();
    }
    if (p.bound == it->second.get()) {
        p.unbind();
    }
    p.targets.erase(it);
}

RendererInfo Renderer::info() const noexcept {
    return {impl_->renderer, impl_->software, impl_->eglVendor, impl_->eglVersion,
            impl_->glVendor, impl_->glVersion};
}

Result<TextureId> Renderer::createTexture(TextureFormat format, PhysicalSize size) try {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    if (size.width <= 0 || size.height <= 0 || size.width > p.maxTextureSize ||
        size.height > p.maxTextureSize || (format != TextureFormat::R8 && format != TextureFormat::RGBA8)) {
        return graphicsError("Invalid GLES texture size or format");
    }
    const auto bpp = format == TextureFormat::R8 ? 1U : 4U;
    const auto budget = p.options.textureBudgetBytes - p.counters.textureBytes;
    const auto width = static_cast<std::size_t>(size.width);
    const auto height = static_cast<std::size_t>(size.height);
    if (width > budget / bpp / height || p.textures.size() >= maxTextures || p.nextTexture == 0) {
        return fail(ErrorCode::RES_002, "GLES texture budget exhausted");
    }
    const auto bytes = width * height * bpp;
    if (auto current = p.resourcesCurrent(); !current) {
        return std::unexpected(current.error());
    }
    auto object = Texture::create();
    if (!object.get()) {
        if (auto error = p.checkGl("Could not allocate a GLES texture name"); !error) {
            return std::unexpected(error.error());
        }
        return graphicsError("Could not allocate a GLES texture name");
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, object.get());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexStorage2D(GL_TEXTURE_2D, 1, format == TextureFormat::R8 ? GL_R8 : GL_RGBA8, size.width, size.height);
    if (auto ready = p.checkGl("Could not allocate GLES texture storage"); !ready) {
        return std::unexpected(ready.error());
    }
    const auto id = p.nextTexture++;
    p.textures.emplace(id, TextureRecord{std::move(object), size, format, bytes});
    p.counters.textureBytes += bytes;
    return TextureId{id};
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not retain the GLES texture");
}

Result<void> Renderer::updateTexture(TextureId id, PhysicalRect region,
                                     std::span<const std::byte> bytes, std::size_t stride) {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    const auto it = p.textures.find(id.value);
    if (it == p.textures.end()) {
        return graphicsError("GLES texture ID is stale or unknown");
    }
    const auto& texture = it->second;
    if (region.x < 0 || region.y < 0 || region.width <= 0 || region.height <= 0 ||
        region.width > texture.size.width - region.x || region.height > texture.size.height - region.y) {
        return graphicsError("Upload region lies outside the GLES texture");
    }
    const auto bpp = texture.format == TextureFormat::R8 ? 1U : 4U;
    const auto rowBytes = static_cast<std::size_t>(region.width) * bpp;
    const auto extraRows = static_cast<std::size_t>(region.height - 1);
    if (stride < rowBytes || bytes.size() < rowBytes || extraRows > (bytes.size() - rowBytes) / stride) {
        return graphicsError("GLES texture upload has an invalid stride or too few bytes");
    }
    if (auto current = p.resourcesCurrent(); !current) {
        return current;
    }
    observeUploadBytes(bytes.first(extraRows * stride + rowBytes));
    const GLenum format = texture.format == TextureFormat::R8 ? GL_RED : GL_RGBA;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture.object.get());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (stride % bpp == 0 && stride / bpp <= static_cast<std::size_t>(std::numeric_limits<GLint>::max())) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(stride / bpp));
        glTexSubImage2D(GL_TEXTURE_2D, 0, region.x, region.y, region.width, region.height,
                        format, GL_UNSIGNED_BYTE, bytes.data());
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    } else {
        for (std::int32_t row = 0; row < region.height; ++row) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, region.x, region.y + row, region.width, 1,
                            format, GL_UNSIGNED_BYTE, bytes.data() + static_cast<std::size_t>(row) * stride);
        }
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return p.checkGl("Could not upload the GLES texture region");
}

Result<void> Renderer::destroyTexture(TextureId id) {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    const auto it = p.textures.find(id.value);
    if (it == p.textures.end()) {
        return graphicsError("GLES texture ID is stale or unknown");
    }
    if (auto current = p.resourcesCurrent(); !current) {
        return current;
    }
    p.counters.textureBytes -= it->second.bytes;
    p.textures.erase(it);
    return p.checkGl("Could not delete the GLES texture");
}

Result<FramePlan> Renderer::beginFrame(TargetId id, const FrameInput& input) try {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    if (p.frame || p.nextFrame == 0) {
        return graphicsError("Only one GLES frame may be active at a time");
    }
    const auto found = p.targets.find(id.value);
    if (found == p.targets.end()) {
        return targetError("Unknown GLES target");
    }
    auto& target = *found->second;
    const auto& state = target.owner->current();
    if (!target.owner->canSubmit() || state.configureSerial || state.generation != input.targetGeneration ||
        input.size != PhysicalSize{state.pixels.width, state.pixels.height}) {
        return targetError("GLES target is stale, unconfigured or waiting for a frame callback");
    }
    if (!valid(input.scale) || !valid(input.clearColor) || input.size.width <= 0 ||
        input.size.height <= 0 || input.size.width > p.maxViewport[0] || input.size.height > p.maxViewport[1]) {
        return graphicsError("Invalid GLES frame size, scale or clear color");
    }
    // A KHR damage region lasts until swap. Recreate an abandoned EGL surface
    // before putting a different region (or a full repaint) into its back buffer.
    if (target.damageRegionSet) {
        if (p.bound == &target) {
            p.unbind();
        }
        target.releaseSurface();
    }
    if (target.surface == EGL_NO_SURFACE) {
        if (auto made = p.makeSurface(target); !made) {
            return std::unexpected(made.error());
        }
    }
    if (target.resizeGeneration != state.generation) {
        if (auto resized = target.window->resize(state.generation); !resized) {
            return std::unexpected(resized.error());
        }
        target.resizeGeneration = state.generation;
    }
    if (auto bound = p.makeCurrent(&target); !bound) {
        return std::unexpected(bound.error());
    }
    EGLint age = 0;
    bool ageKnown = false;
    if (p.options.partialRedraw && p.bufferAge) {
        ageKnown = eglQuerySurface(p.display, target.surface, EGL_BUFFER_AGE_EXT, &age) == EGL_TRUE;
        if (!ageKnown) {
            const auto error = p.eglError("Could not query EGL back buffer age");
            if (p.lost) {
                return error;
            }
        }
    }
    return p.startFrame(id, target, input, ageKnown && p.swapDamage ? age : 0,
                        ageKnown && p.swapDamage && p.setDamageRegion);
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not prepare the GLES frame");
}

Result<FramePlan> Renderer::Impl::startFrame(TargetId id, Target& target, const FrameInput& input,
                                            EGLint age, bool canSetDamageRegion) {
    const FrameGeometry frameGeometry{input.size, input.scale, input.clearColor, input.targetGeneration};
    const PhysicalRect full{0, 0, input.size.width, input.size.height};
    const bool comparable = std::exchange(target.lastFrame, std::nullopt) == frameGeometry;
    if (!comparable) {
        target.history.reset();
    }
    const auto damage = options.partialRedraw ? sceneDamage(input.damage, input.size, input.scale) : full;
    auto plan = planRepair(options.partialRedraw, comparable, damage, input.size, age, target.history);
    if (canSetDamageRegion) {
        // KHR_partial_update: everything outside this region is undefined after the call.
        auto rect = eglRect(plan.repair, input.size);
        target.damageRegionSet = setDamageRegion(display, target.surface, rect.data(), 1) == EGL_TRUE;
        if (!target.damageRegionSet) {
            const auto error = eglError("Could not set the EGL back buffer damage region");
            if (lost) {
                return error;
            }
            plan.repair = full;
            plan.partial = false;
        }
    }
    const auto repair = plan.repair;
    const bool partial = plan.partial;
    glViewport(0, 0, input.size.width, input.size.height);
    if (partial) {
        glEnable(GL_SCISSOR_TEST);
        setScissor(repair, input.size);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    const auto& color = input.clearColor;
    glClearColor(color.r, color.g, color.b, color.a);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program.get());
    glUniform2f(uniforms.viewport, static_cast<float>(input.size.width), static_cast<float>(input.size.height));
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao.get());
    glBindBuffer(GL_ARRAY_BUFFER, vbo.get());
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo.get());
    glBindBufferBase(GL_UNIFORM_BUFFER, clipBinding, clipBuffer.get());
    orphanStream();
    if (auto cleared = checkGl("Could not begin the GLES frame"); !cleared) {
        return std::unexpected(cleared.error());
    }
    counters.drawCalls = 0;
    counters.batches = 0;
    const FramePlan framePlan{id, nextFrame++};
    frame.emplace(ActiveFrame{framePlan, frameGeometry, plan.damage, repair, partial});
    return framePlan;
}

Result<void> Renderer::draw(const FramePlan& plan, std::span<const DrawCommand> commands) {
    auto& p = *impl_;
    if (p.lost) {
        return lostError();
    }
    if (!p.active(plan) || p.frame->failed) {
        return graphicsError("GLES frame is inactive, failed or stale");
    }
    auto& f = *p.frame;
    auto& geometry = p.geometry;
    if (auto built = buildGeometry(geometry, commands, f.geometry.size, f.geometry.scale); !built) {
        f.failed = true;
        return built;
    }
    if (geometry.batches.empty()) {
        return {};
    }
    for (const auto& batch : geometry.batches) {
        if (batch.key.texture.value) {
            const auto texture = p.textures.find(batch.key.texture.value);
            const auto format = batch.key.mode == Mode::CoverageGlyph ? TextureFormat::R8 : TextureFormat::RGBA8;
            if (texture == p.textures.end() || texture->second.format != format) {
                f.failed = true;
                return graphicsError("Draw batch uses an unknown texture or incompatible format");
            }
        }
    }
    if (auto current = p.makeCurrent(p.targets.at(plan.target.value).get()); !current) {
        f.failed = true;
        return current;
    }
    const auto vertexBytes = geometry.vertices.size() * sizeof(Vertex);
    const auto indexBytes = geometry.indices.size() * sizeof(std::uint32_t);
    if (f.verticesUsed + vertexBytes > static_cast<std::size_t>(vertexCapacity) ||
        f.indicesUsed + indexBytes > static_cast<std::size_t>(indexCapacity)) {
        orphanStream();
        f.verticesUsed = 0;
        f.indicesUsed = 0;
    }
    glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(f.verticesUsed),
                    static_cast<GLsizeiptr>(vertexBytes), geometry.vertices.data());
    glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>(f.indicesUsed),
                    static_cast<GLsizeiptr>(indexBytes), geometry.indices.data());
    configureVertices(f.verticesUsed);
    glEnable(GL_SCISSOR_TEST);
    std::size_t draws = 0;
    for (const auto& batch : geometry.batches) {
        const auto scissor = f.partial ? intersect(batch.key.scissor, f.repair) : batch.key.scissor;
        if (scissor.width == 0 || scissor.height == 0) {
            continue;
        }
        const auto texture = batch.key.texture.value ? p.textures.at(batch.key.texture.value).object.get() : 0U;
        setScissor(scissor, f.geometry.size);
        setStyle(p.uniforms, batch.key, geometry.masks, texture);
        const auto offset = f.indicesUsed + batch.firstIndex * sizeof(std::uint32_t);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(batch.indexCount), GL_UNSIGNED_INT,
                       reinterpret_cast<const void*>(offset));
        ++draws;
    }
    f.verticesUsed += vertexBytes;
    f.indicesUsed += indexBytes;
    const auto drawn = p.checkGl("GLES drawing failed");
    if (drawn) {
        p.counters.drawCalls += draws;
        p.counters.batches += draws;
    } else {
        f.failed = true;
    }
    return drawn;
}

Result<PresentReceipt> Renderer::present(FramePlan&& plan,
                                        std::optional<std::span<const LogicalRect>> overrideDamage) try {
    auto& p = *impl_;
    if (!p.active(plan)) {
        return p.lost ? lostError() : graphicsError("GLES frame is inactive or stale");
    }
    auto f = std::move(*p.frame);
    p.frame.reset();
    auto& target = *p.targets.at(plan.target.value);
    if (p.lost) {
        return lostError();
    }
    if (f.failed) {
        return graphicsError("GLES frame failed before presentation");
    }
    if (auto current = p.makeCurrent(&target); !current) {
        return std::unexpected(current.error());
    }
    if (auto ready = p.checkGl("GLES frame is invalid before presentation"); !ready) {
        return std::unexpected(ready.error());
    }
    const auto size = f.geometry.size;
    const PhysicalRect full{0, 0, size.width, size.height};
    // Compositor damage is what changed since the previous presented frame. The repair
    // region may be larger (older frames' damage in a stale back buffer) but is not posted.
    auto damage = f.sceneDamage;
    if (overrideDamage && damage != full) {
        damage = sceneDamage(*overrideDamage, size, f.geometry.scale);
        if (f.partial) {
            // Pixels outside the repair region were not redrawn, so they cannot have changed.
            damage = intersect(damage, f.repair);
        }
    }
    const auto rect = eglRect(damage, size);
    if (auto armed = target.owner->armPresentation(f.geometry.generation); !armed) {
        return std::unexpected(armed.error());
    }
    const auto swapped = p.swapDamage ? p.swapDamage(p.display, target.surface, rect.data(), 1)
                                      : eglSwapBuffers(p.display, target.surface);
    target.damageRegionSet = false;
    if (!swapped) {
        return p.eglError("Wayland EGL swap failed. Recreate the surface if its frame callback remains armed");
    }
    target.lastFrame = f.geometry;
    target.history.push(p.swapDamage ? damage : full);
    target.stats.lastSwapDamage = p.swapDamage ? damage : full;
    const auto area = static_cast<double>(size.width) * size.height;
    target.stats.lastRepairedAreaFraction =
        area > 0 ? static_cast<double>(f.repair.width) * f.repair.height / area : 1.0;
    ++(f.partial ? p.counters.partialFrames : p.counters.fullFrames);
    p.counters.lastRepairedAreaFraction = target.stats.lastRepairedAreaFraction;
    return PresentReceipt{plan.target, plan.serial, f.geometry.generation};
} catch (...) {
    return fail(ErrorCode::RES_002, "Could not prepare GLES presentation damage");
}

void Renderer::abandon(FramePlan&& plan) noexcept {
    auto& p = *impl_;
    if (p.active(plan)) {
        // The back buffer may hold a partial frame; the next frame repaints in full.
        p.targets.at(plan.target.value)->lastFrame.reset();
        p.frame.reset();
    }
}

TargetRenderStats Renderer::targetStats(TargetId id) const noexcept {
    const auto found = impl_->targets.find(id.value);
    return found == impl_->targets.end() ? TargetRenderStats{} : found->second->stats;
}

Result<void> Renderer::rebuild() try {
    auto& p = *impl_;
    if (!p.lost) {
        return graphicsError("GLES rebuild requires a detected context loss");
    }
    if (p.recoveryAttempted) {
        return fail(ErrorCode::GPU_003, "The GLES context recovery attempt has already been used");
    }
    p.recoveryAttempted = true;
    p.shutdown();
    p.lost = false;
    if (auto ready = p.init(); !ready) {
        p.shutdown();
        p.lost = true;
        return fail(ErrorCode::GPU_003, "Could not recreate the lost GLES device", ready.error().systemError);
    }
    for (const auto& [id, target] : p.targets) {
        target->owner->requestRedraw();
    }
    return {};
} catch (...) {
    impl_->shutdown();
    impl_->lost = true;
    return fail(ErrorCode::GPU_003, "Could not allocate resources to rebuild the GLES device");
}

RenderStats Renderer::stats() const noexcept {
    return impl_->counters;
}

} // namespace jgt::gles
