#pragma once

#include <utility>
#include <GLES3/gl3.h>

namespace jgt::gles::detail {

template <typename Ops>
class GlObject {
public:
    explicit GlObject(GLuint name = 0) noexcept : name_(name) {}
    ~GlObject() { reset(); }
    GlObject(GlObject&& other) noexcept : name_(other.release()) {}
    GlObject& operator=(GlObject&& other) noexcept {
        if (this != &other) {
            reset();
            name_ = other.release();
        }
        return *this;
    }
    GlObject(const GlObject&) = delete;
    GlObject& operator=(const GlObject&) = delete;

    GLuint get() const noexcept { return name_; }
    GLuint release() noexcept { return std::exchange(name_, 0); }
    void reset() noexcept {
        if (name_) {
            Ops::destroy(release());
        }
    }

    static GlObject create() {
        GLuint name = 0;
        Ops::generate(1, &name);
        return GlObject(name);
    }

private:
    GLuint name_;
};

struct BufferOps {
    static void generate(GLsizei n, GLuint* ids) { glGenBuffers(n, ids); }
    static void destroy(GLuint id) { glDeleteBuffers(1, &id); }
};
struct TextureOps {
    static void generate(GLsizei n, GLuint* ids) { glGenTextures(n, ids); }
    static void destroy(GLuint id) { glDeleteTextures(1, &id); }
};
struct VertexArrayOps {
    static void generate(GLsizei n, GLuint* ids) { glGenVertexArrays(n, ids); }
    static void destroy(GLuint id) { glDeleteVertexArrays(1, &id); }
};
struct ProgramOps {
    static void destroy(GLuint id) { glDeleteProgram(id); }
};
struct ShaderOps {
    static void destroy(GLuint id) { glDeleteShader(id); }
};

using Buffer = GlObject<BufferOps>;
using Texture = GlObject<TextureOps>;
using VertexArray = GlObject<VertexArrayOps>;
using Program = GlObject<ProgramOps>;
using Shader = GlObject<ShaderOps>;

} // namespace jgt::gles::detail
