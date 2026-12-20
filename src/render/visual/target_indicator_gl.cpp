#include "target_indicator_gl.hpp"
#include "../world_depth_gl.hpp"

#include "../../modules/visual/fireballs_warning.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace opendrip {
namespace {

constexpr GLenum vertex_shader = 0x8b31;
constexpr GLenum fragment_shader = 0x8b30;
constexpr GLenum compile_status = 0x8b81;
constexpr GLenum link_status = 0x8b82;
constexpr GLenum current_program = 0x8b8d;
constexpr GLenum vertex_array_binding = 0x85b5;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum array_buffer_binding = 0x8894;
constexpr GLenum element_array_buffer = 0x8893;
constexpr GLenum static_draw = 0x88e4;
constexpr GLenum blend_source_rgb = 0x80c9;
constexpr GLenum blend_destination_rgb = 0x80c8;
constexpr GLenum blend_source_alpha = 0x80cb;
constexpr GLenum blend_destination_alpha = 0x80ca;

constexpr char pulse_vertex_source[] = R"glsl(#version 330 core
layout(location = 0) in vec3 vertex;
uniform mat4 projection, modelView;
out vec3 fragPos;
void main() {
    gl_Position = projection * modelView * vec4(vertex, 1);
    fragPos = vertex;
}
)glsl";

constexpr char pulse_fragment_source[] = R"glsl(#version 330 core
uniform vec3 tint;
uniform int direction;
in vec3 fragPos;
layout(location = 0) out vec4 color;
void main() {
    color = mix(vec4(tint, 0), vec4(tint, 1), fragPos.y * direction);
}
)glsl";

constexpr char box_vertex_source[] = R"glsl(#version 330 core
layout(location = 0) in vec2 vertex;
layout(location = 1) in vec2 uv;
uniform mat4 projection, modelView;
out vec2 vUV;
void main() {
    gl_Position = projection * modelView * vec4(vertex, 0, 1);
    vUV = uv;
}
)glsl";

constexpr char box_fragment_source[] = R"glsl(#version 330 core
uniform vec3 tint;
in vec2 vUV;
layout(location = 0) out vec4 color;
void main() {
    const float halfSize = 1.25;
    const float radius = 1.25;
    const float sharpness = 0.1;
    const float outline = -0.25;
    vec2 d = abs((vUV * 2.0 - 1.0) * 2.5) - halfSize + radius;
    float distance = min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - radius;
    float coverage = 1.0 - smoothstep(-sharpness, sharpness, distance);
    float inner = 1.0 - smoothstep(outline, outline + 2.0 * sharpness, distance);
    color = mix(vec4(0.15, 0.15, 0.15, 1.0) * coverage, vec4(tint, 1.0), inner);
}
)glsl";

template<class Function>
Function gl_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    const auto number = reinterpret_cast<intptr_t>(address);
    if (number >= -1 && number <= 3) {
        return nullptr;
    }
    Function proc;
    static_assert(sizeof(address) == sizeof(proc));
    std::memcpy(&proc, &address, sizeof(proc));
    return proc;
}

struct Gl {
#define LOAD_GL(ret, name, ...) \
    using name##Function = ret (APIENTRY*)(__VA_ARGS__); \
    name##Function name = gl_proc<name##Function>("gl" #name);
    LOAD_GL(GLuint, CreateShader, GLenum)
    LOAD_GL(void, ShaderSource, GLuint, GLsizei, const char* const*, const GLint*)
    LOAD_GL(void, CompileShader, GLuint)
    LOAD_GL(void, GetShaderiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, DeleteShader, GLuint)
    LOAD_GL(GLuint, CreateProgram, void)
    LOAD_GL(void, AttachShader, GLuint, GLuint)
    LOAD_GL(void, LinkProgram, GLuint)
    LOAD_GL(void, GetProgramiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, DeleteProgram, GLuint)
    LOAD_GL(GLint, GetUniformLocation, GLuint, const char*)
    LOAD_GL(void, UseProgram, GLuint)
    LOAD_GL(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)
    LOAD_GL(void, Uniform3fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, DeleteVertexArrays, GLsizei, const GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteBuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum)
    LOAD_GL(void, BlendFuncSeparatei, GLuint, GLenum, GLenum, GLenum, GLenum)
    LOAD_GL(const GLubyte*, GetStringi, GLenum, GLuint)
    LOAD_GL(void, Enablei, GLenum, GLuint)
    LOAD_GL(void, Disablei, GLenum, GLuint)
    LOAD_GL(GLboolean, IsEnabledi, GLenum, GLuint)
#undef LOAD_GL

    bool available() {
        if (!CreateShader || !ShaderSource || !CompileShader || !GetShaderiv || !DeleteShader ||
            !CreateProgram || !AttachShader || !LinkProgram || !GetProgramiv || !DeleteProgram ||
            !GetUniformLocation || !UseProgram || !UniformMatrix4fv || !Uniform3fv || !Uniform1i ||
            !GenVertexArrays || !DeleteVertexArrays || !BindVertexArray || !GenBuffers || !DeleteBuffers ||
            !BindBuffer || !BufferData || !EnableVertexAttribArray || !VertexAttribPointer ||
            !BlendFuncSeparate || !GetStringi || !Enablei || !Disablei || !IsEnabledi) {
            return false;
        }
        GLint major = 0;
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        if (major >= 4) {
            return BlendFuncSeparatei;
        }
        BlendFuncSeparatei = nullptr;
        GLint count = 0;
        glGetIntegerv(0x821d, &count); // GL_NUM_EXTENSIONS
        for (GLint index = 0; index < count; ++index) {
            const auto* name = reinterpret_cast<const char*>(GetStringi(GL_EXTENSIONS, index));
            if (name && std::strcmp(name, "GL_ARB_draw_buffers_blend") == 0) {
                BlendFuncSeparatei = gl_proc<BlendFuncSeparateiFunction>("glBlendFuncSeparateiARB");
                return BlendFuncSeparatei;
            }
        }
        return true;
    }

    void blend(GLenum src_rgb, GLenum dst_rgb, GLenum src_alpha, GLenum dst_alpha) const {
        if (BlendFuncSeparatei) {
            BlendFuncSeparatei(0, src_rgb, dst_rgb, src_alpha, dst_alpha);
        } else {
            BlendFuncSeparate(src_rgb, dst_rgb, src_alpha, dst_alpha);
        }
    }

};

struct VertexBinding {
    explicit VertexBinding(const Gl& api) : gl(api) {
        glGetIntegerv(vertex_array_binding, &vertex_array);
        glGetIntegerv(array_buffer_binding, &buffer);
    }

    ~VertexBinding() {
        gl.BindVertexArray(static_cast<GLuint>(vertex_array));
        gl.BindBuffer(array_buffer, static_cast<GLuint>(buffer));
    }

    const Gl& gl;
    GLint vertex_array = 0;
    GLint buffer = 0;
};

struct DrawState {
    explicit DrawState(const Gl& api) : gl(api) {
        glGetIntegerv(current_program, &program);
        glGetIntegerv(vertex_array_binding, &vertex_array);
        glGetIntegerv(array_buffer_binding, &buffer);
        if (restore_blend) {
            glGetIntegerv(blend_source_rgb, &src_rgb);
            glGetIntegerv(blend_destination_rgb, &dst_rgb);
            glGetIntegerv(blend_source_alpha, &src_alpha);
            glGetIntegerv(blend_destination_alpha, &dst_alpha);
        }
    }

    ~DrawState() {
        gl.UseProgram(static_cast<GLuint>(program));
        gl.BindVertexArray(static_cast<GLuint>(vertex_array));
        gl.BindBuffer(array_buffer, static_cast<GLuint>(buffer));
        if (restore_blend) {
            gl.blend(src_rgb, dst_rgb, src_alpha, dst_alpha);
            blend_enabled ? gl.Enablei(GL_BLEND, 0) : gl.Disablei(GL_BLEND, 0);
        }
        if (restore_raster) {
            depth_enabled ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            cull_enabled ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        }
    }

    const Gl& gl;
    const bool restore_raster = WorldRasterScope::current() == nullptr;
    const bool restore_blend = !world_blend_tracked();
    const bool blend_enabled = restore_blend && gl.IsEnabledi(GL_BLEND, 0) == GL_TRUE;
    const bool depth_enabled = restore_raster && glIsEnabled(GL_DEPTH_TEST) != GL_FALSE;
    const bool cull_enabled = restore_raster && glIsEnabled(GL_CULL_FACE) != GL_FALSE;
    GLint program = 0;
    GLint vertex_array = 0;
    GLint buffer = 0;
    GLint src_rgb = GL_ONE;
    GLint dst_rgb = GL_ZERO;
    GLint src_alpha = GL_ONE;
    GLint dst_alpha = GL_ZERO;
};

GLuint make_shader(const Gl& gl, GLenum type, const char* source) {
    const GLuint shader = gl.CreateShader(type);
    if (!shader) {
        return 0;
    }
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    GLint compiled = GL_FALSE;
    gl.GetShaderiv(shader, compile_status, &compiled);
    if (!compiled) {
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

struct Shape {
    GLuint program = 0;
    GLuint vertex_array = 0;
    std::array<GLuint, 2> buffers{};
    GLint projection = -1;
    GLint model_view = -1;
    GLint tint = -1;
    GLint direction = -1;
    GLsizei count = 0;

    void destroy(const Gl& gl) const {
        if (buffers[0] || buffers[1]) {
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
        if (vertex_array) {
            gl.DeleteVertexArrays(1, &vertex_array);
        }
        if (program) {
            gl.DeleteProgram(program);
        }
    }

    bool initialize(const Gl& gl, const char* vertex_source, const char* fragment_source, bool pulse) {
        const auto vertex = make_shader(gl, vertex_shader, vertex_source);
        const auto fragment = make_shader(gl, fragment_shader, fragment_source);
        if (vertex && fragment) {
            program = gl.CreateProgram();
            if (program) {
                gl.AttachShader(program, vertex);
                gl.AttachShader(program, fragment);
                gl.LinkProgram(program);
            }
        }
        if (vertex) {
            gl.DeleteShader(vertex);
        }
        if (fragment) {
            gl.DeleteShader(fragment);
        }
        GLint linked = GL_FALSE;
        if (program) {
            gl.GetProgramiv(program, link_status, &linked);
        }
        if (!linked) {
            return false;
        }
        projection = gl.GetUniformLocation(program, "projection");
        model_view = gl.GetUniformLocation(program, "modelView");
        tint = gl.GetUniformLocation(program, "tint");
        if (pulse) {
            direction = gl.GetUniformLocation(program, "direction");
        }
        gl.GenVertexArrays(1, &vertex_array);
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        return projection >= 0 && model_view >= 0 && tint >= 0 && (!pulse || direction >= 0) &&
               vertex_array && buffers[0] && buffers[1];
    }

    template<class Vertex, size_t VertexCount, size_t IndexCount>
    void upload(const Gl& gl, const std::array<Vertex, VertexCount>& vertices,
                const std::array<GLushort, IndexCount>& indices, bool has_uv) {
        gl.BindVertexArray(vertex_array);
        gl.BindBuffer(array_buffer, buffers[0]);
        gl.BufferData(array_buffer, sizeof(vertices), vertices.data(), static_draw);
        gl.BindBuffer(element_array_buffer, buffers[1]);
        gl.BufferData(element_array_buffer, sizeof(indices), indices.data(), static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, has_uv ? 2 : 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        if (has_uv) {
            gl.EnableVertexAttribArray(1);
            gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                                   reinterpret_cast<const void*>(2 * sizeof(GLfloat)));
        }
        count = static_cast<GLsizei>(indices.size());
    }
};

using Matrix = std::array<double, 16>;

std::array<float, 16> compose_model_view(const Matrix& view, const Matrix& model, double local_scale) {
    std::array<float, 16> result{};
    for (size_t col = 0; col < 4; ++col) {
        for (size_t row = 0; row < 4; ++row) {
            double value = 0.0;
            for (size_t axis = 0; axis < 4; ++axis) {
                value += view[axis * 4 + row] * model[col * 4 + axis];
            }
            if (col < 2) {
                value *= local_scale;
            }
            result[col * 4 + row] = static_cast<float>(value);
        }
    }
    return result;
}

Matrix pulse_model(const AssociatedMarkerPulse& pulse) {
    constexpr auto radius = static_cast<double>(0.65f);
    return {radius, 0.0, 0.0, 0.0,
            0.0, pulse.height, 0.0, 0.0,
            0.0, 0.0, radius, 0.0,
            pulse.center[0], pulse.center[1], pulse.center[2], 1.0};
}

template<class T, size_t N>
bool finite(const std::array<T, N>& data) {
    return std::all_of(data.begin(), data.end(), [](T value) { return std::isfinite(value); });
}

}

struct AssociatedMarkerGl::Resources {
    explicit Resources(HGLRC current) : context(current) {}

    ~Resources() {
        if (context == wglGetCurrentContext()) {
            pulse.destroy(gl);
            box.destroy(gl);
        }
    }

    bool initialize() {
        if (!gl.available()) {
            return false;
        }
        if (!pulse.initialize(gl, pulse_vertex_source, pulse_fragment_source, true) ||
            !box.initialize(gl, box_vertex_source, box_fragment_source, false)) {
            return false;
        }

        constexpr size_t segments = 48;
        constexpr double tau = 6.283185307179586;
        std::array<std::array<GLfloat, 3>, (segments + 1) * 2> vertices{};
        std::array<GLushort, vertices.size() + 2> indices{};
        for (size_t index = 0; index <= segments; ++index) {
            const auto angle = static_cast<float>(static_cast<double>(index) * tau / segments);
            const auto x = std::cos(angle);
            const auto z = std::sin(angle);
            vertices[index * 2] = {x, 0.5f, z};
            vertices[index * 2 + 1] = {x, -0.5f, z};
            indices[index * 2] = static_cast<GLushort>(index * 2);
            indices[index * 2 + 1] = static_cast<GLushort>(index * 2 + 1);
        }
        indices[vertices.size()] = 1;
        indices[vertices.size() + 1] = 0;
        const VertexBinding saved(gl);
        pulse.upload(gl, vertices, indices, false);

        constexpr std::array<std::array<GLfloat, 4>, 4> box_vertices{{
            {-1, 1, 0, 1}, {1, 1, 1, 1}, {1, -1, 1, 0}, {-1, -1, 0, 0}
        }};
        constexpr std::array<GLushort, 4> box_indices{0, 1, 3, 2};
        box.upload(gl, box_vertices, box_indices, true);
        return true;
    }

    HGLRC context;
    Gl gl;
    Shape pulse;
    Shape box;
};

AssociatedMarkerGl::AssociatedMarkerGl() = default;
AssociatedMarkerGl::~AssociatedMarkerGl() = default;

bool AssociatedMarkerGl::stop() {
    if (resources_ && resources_->context != wglGetCurrentContext()) {
        return false;
    }
    resources_.reset();
    return true;
}

bool AssociatedMarkerGl::draw(const AssociatedMarker& marker, const FireballWarningCamera& camera) {
    if (!camera.has_projection) {
        return true;
    }
    const auto* pulse = std::get_if<AssociatedMarkerPulse>(&marker);
    const auto* box = std::get_if<AssociatedMarkerBox>(&marker);
    const auto model = pulse ? pulse_model(*pulse) : box->model;
    const auto rgb = pulse ? pulse->rgb : box->rgb;
    const auto model_view = compose_model_view(camera.model_view, model, box ? 2.5 : 1.0);
    std::array<GLfloat, 16> projection;
    std::copy(camera.projection.begin(), camera.projection.end(), projection.begin());
    if (!finite(rgb) || !finite(model_view) || !finite(projection)) {
        return true;
    }

    const auto context = wglGetCurrentContext();
    if (!context || (resources_ && resources_->context != context)) {
        return false;
    }
    if (!resources_) {
        auto resources = std::make_unique<Resources>(context);
        if (!resources->initialize()) {
            return false;
        }
        resources_ = std::move(resources);
    }

    const auto& gl = resources_->gl;
    const auto& shape = pulse ? resources_->pulse : resources_->box;
    const DrawState saved(gl);
    set_world_cull_test(false);
    disable_world_depth_test();
    if (!saved.restore_blend) {
        set_world_blend_enabled(true);
        set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    if (!pulse) {
        enable_world_cull_test();
    }
    if (saved.restore_blend) {
        const GLenum source = pulse ? GL_SRC_ALPHA : GL_ONE;
        gl.Enablei(GL_BLEND, 0);
        gl.blend(source, GL_ONE_MINUS_SRC_ALPHA, source, GL_ONE_MINUS_SRC_ALPHA);
    } else if (!pulse) {
        set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    gl.UseProgram(shape.program);
    gl.BindVertexArray(shape.vertex_array);
    gl.UniformMatrix4fv(shape.projection, 1, GL_FALSE, projection.data());
    gl.UniformMatrix4fv(shape.model_view, 1, GL_FALSE, model_view.data());
    gl.Uniform3fv(shape.tint, 1, rgb.data());
    if (pulse) {
        gl.Uniform1i(shape.direction, pulse->direction);
    }
    glDrawElements(GL_TRIANGLE_STRIP, shape.count, GL_UNSIGNED_SHORT, nullptr);
    return true;
}

}
