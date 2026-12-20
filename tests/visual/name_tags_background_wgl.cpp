#include "../shared/wgl_surface.hpp"
#include "../../src/modules/visual/name_tags_background.hpp"
#include "../../src/render/visual/player_esp_compute.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <string>

namespace {

constexpr GLenum storage = 0x90d2;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum element_buffer = 0x8893;
constexpr GLenum feedback_buffer = 0x8c8e;
constexpr GLenum rasterizer_discard = 0x8c89;
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLuint group_size = 64;
constexpr std::size_t record_words = 44;
using QuadVertices = std::array<std::array<GLfloat, 3>, 4>;
using QuadIndices = std::array<std::uint16_t, 6>;
constexpr QuadVertices captured_vertices{{{-1, -1, 0}, {-1, 1, 0}, {1, 1, 0}, {1, -1, 0}}};
constexpr QuadIndices captured_indices{0, 1, 2, 0, 2, 3};

template<class Function>
Function get_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    Function result = nullptr;
    if (const auto value = reinterpret_cast<std::intptr_t>(address); value < -1 || value > 3) {
        static_assert(sizeof(result) == sizeof(address));
        std::memcpy(&result, &address, sizeof(result));
    }
    return result;
}

struct Gl {
#define LOAD_GL(ret, name, ...) \
    using name##Function = ret (APIENTRY*)(__VA_ARGS__); \
    name##Function name = get_proc<name##Function>("gl" #name);
    LOAD_GL(GLuint, CreateShaderProgramv, GLenum, GLsizei, const char* const*)
    LOAD_GL(GLuint, CreateShader, GLenum)
    LOAD_GL(GLuint, CreateProgram, void)
    LOAD_GL(void, ShaderSource, GLuint, GLsizei, const char* const*, const GLint*)
    LOAD_GL(void, CompileShader, GLuint)
    LOAD_GL(void, AttachShader, GLuint, GLuint)
    LOAD_GL(void, DeleteShader, GLuint)
    LOAD_GL(void, TransformFeedbackVaryings, GLuint, GLsizei, const char* const*, GLenum)
    LOAD_GL(void, LinkProgram, GLuint)
    LOAD_GL(void, GetProgramiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei*, char*)
    LOAD_GL(void, UseProgram, GLuint)
    LOAD_GL(GLint, GetUniformLocation, GLuint, const char*)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform4fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BindBufferBase, GLenum, GLuint, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, BufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, const void*)
    LOAD_GL(void, GetBufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, void*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, BeginTransformFeedback, GLenum)
    LOAD_GL(void, EndTransformFeedback, void)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
#undef LOAD_GL
};

struct DispatchInput {
    GLint protocol, enabled;
    GLfloat range, partial, yaw, pitch, eye, previous_eye, alpha;
    std::array<std::array<GLfloat, 4>, 6> frustum;
    std::array<std::uint32_t, record_words> words;
};

bool read_dispatch_input(DispatchInput& input) {
    std::cin >> input.protocol >> input.enabled >> input.range >> input.partial >> input.yaw >> input.pitch
             >> input.eye >> input.previous_eye >> input.alpha;
    for (auto& plane : input.frustum) {
        for (float& coefficient : plane) {
            std::cin >> coefficient;
        }
    }
    for (auto& word : input.words) {
        std::cin >> word;
    }
    return bool(std::cin);
}

bool linked(const Gl& gl, GLuint program, const char* label) {
    GLint status = GL_FALSE;
    gl.GetProgramiv(program, 0x8b82, &status);
    if (status == GL_FALSE) {
        std::array<char, 4096> log{};
        gl.GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::cerr << label << " shader failed to link\n" << log.data() << '\n';
    }
    return status == GL_TRUE;
}

GLuint link_compute(const Gl& gl, const char* source, const char* label) {
    const GLuint program = gl.CreateShaderProgramv(0x91b9, 1, &source);
    return linked(gl, program, label) ? program : 0;
}

GLuint link_quad_vertex(const Gl& gl, const char* source, bool original) {
    const GLuint shader = gl.CreateShader(0x8b31);
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    const GLuint program = gl.CreateProgram();
    gl.AttachShader(program, shader);
    gl.DeleteShader(shader);
    const std::array varyings{"gl_Position", original ? "vertexColor" : "vertex_color"};
    gl.TransformFeedbackVaryings(program, static_cast<GLsizei>(varyings.size()), varyings.data(), 0x8c8c);
    gl.LinkProgram(program);
    return linked(gl, program, original ? "Captured quad vertex" : "Restored quad vertex") ? program : 0;
}

struct ComputePass {
    GLuint program;
    bool original;
    GLint protocol, enabled, range, partial, yaw, pitch, eye, previous_eye, alpha, player_count;
    std::array<GLint, 6> frustum;

    ComputePass(const Gl& gl, GLuint id, bool captured) : program(id), original(captured) {
        const auto uniform = [&](const char* name) { return gl.GetUniformLocation(program, name); };
        protocol = uniform(original ? "protocolVersion" : "protocol_version");
        enabled = uniform(original ? "tagEnabled" : "tag_enabled");
        range = uniform(original ? "tagRange" : "tag_range_squared");
        partial = uniform(original ? "partialTick" : "partial");
        yaw = uniform(original ? "cameraYaw" : "tag_yaw");
        pitch = uniform(original ? "cameraPitch" : "tag_pitch");
        eye = uniform(original ? "eyeHeight" : "eye_height");
        previous_eye = uniform(original ? "prevEyeHeight" : "previous_eye_height");
        alpha = uniform(original ? "tagAlpha" : "tag_alpha");
        player_count = original ? -1 : uniform("player_count");
        for (std::size_t i = 0; i < frustum.size(); ++i) {
            const std::string name = original ? "frustum" + std::to_string(i + 1)
                                              : "frustum[" + std::to_string(i) + "]";
            frustum[i] = uniform(name.c_str());
        }
    }

    void configure(const Gl& gl, const DispatchInput& input) const {
        gl.UseProgram(program);
        gl.Uniform1i(protocol, input.protocol);
        gl.Uniform1i(enabled, input.enabled);
        gl.Uniform1f(range, input.range);
        gl.Uniform1f(partial, input.partial);
        gl.Uniform1f(alpha, input.alpha);
        gl.Uniform1f(eye, input.eye);
        gl.Uniform1f(previous_eye, input.previous_eye);
        if (original) {
            gl.Uniform2f(yaw, input.yaw, input.yaw);
            gl.Uniform2f(pitch, input.pitch, input.pitch);
        } else {
            gl.Uniform1f(yaw, input.yaw);
            gl.Uniform1f(pitch, input.pitch);
            gl.Uniform1i(player_count, 1);
        }
        for (std::size_t i = 0; i < frustum.size(); ++i) {
            gl.Uniform4fv(frustum[i], 1, input.frustum[i].data());
        }
    }
};

void trace_compute(const Gl& gl, GLuint transform_buffer, GLuint color_buffer) {
    constexpr std::array<GLfloat, 4> transparent{};
    gl.BindBuffer(storage, color_buffer);
    gl.BufferSubData(storage, 0, sizeof(transparent), transparent.data());
    gl.DispatchCompute(1, 1, 1);
    gl.MemoryBarrier(0x2000 | 0x0200); // Shader storage and buffer update before readback.
    std::array<GLfloat, 4> color{};
    gl.GetBufferSubData(storage, 0, sizeof(color), color.data());
    std::cout << (color[3] != 0.f);
    if (color[3] != 0.f) {
        std::array<GLfloat, 16> transform{};
        gl.BindBuffer(storage, transform_buffer);
        gl.GetBufferSubData(storage, 0, sizeof(transform), transform.data());
        for (const float component : transform) {
            std::cout << ' ' << component;
        }
    }
    for (const float component : color) {
        std::cout << ' ' << component;
    }
    std::cout << '\n';
}

using Matrix = std::array<GLfloat, 16>;
using Vector = std::array<GLfloat, 4>;
constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr Matrix projection{2, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 2, 0, 0, 0, 1, 1};
constexpr std::array<Matrix, 3> quad_models{{
    {2, 0, 0.25f, 0, 0, 3, 0.5f, 0, 0, 0, 1, 0, 1, 2, 3, 1},
    {4, 0, 0.5f, 0, 0, 2, -0.25f, 0, 0, 0, 1, 0, -1, -3, 0.5f, 1},
    identity,
}};
constexpr std::array<Vector, 3> quad_colors{{{0.1f, 0.1f, 0.1f, 0.5f}, {0.1f, 0.1f, 0.1f, 1.f}, {}}};

struct QuadVertex {
    Vector clip, color;
};
using QuadTrace = std::array<QuadVertex, quad_models.size() * captured_indices.size()>;

bool check_quad(const Gl& gl, GLuint program, bool original, const std::array<GLuint, 9>& buffers) {
    gl.UseProgram(program);
    const auto uniform = [&](const char* name) { return gl.GetUniformLocation(program, name); };
    gl.UniformMatrix4fv(uniform(original ? "projectionMatrix" : "projection"), 1, GL_FALSE, projection.data());
    gl.UniformMatrix4fv(uniform(original ? "viewMatrix" : "model_view"), 1, GL_FALSE, identity.data());
    gl.Uniform1i(uniform("part"), 0);
    if (original) {
        gl.Uniform1i(uniform("espType"), 3);
    } else {
        gl.Uniform1i(uniform("part_count"), 1);
        gl.Uniform1i(uniform("tag_quad"), 1);
        gl.BindBufferBase(storage, 5, buffers[7]);
        gl.BindBufferBase(storage, 6, buffers[8]);
    }

    GLuint vao = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    std::array<GLuint, 3> geometry_buffers{};
    gl.GenBuffers(static_cast<GLsizei>(geometry_buffers.size()), geometry_buffers.data());
    const auto& vertices = original ? captured_vertices : opendrip::player_tag_background_vertices;
    const auto& indices = original ? captured_indices : opendrip::player_tag_background_indices;
    gl.BindBuffer(array_buffer, geometry_buffers[0]);
    gl.BufferData(array_buffer, sizeof(vertices), vertices.data(), dynamic_draw);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(vertices[0]), nullptr);
    gl.EnableVertexAttribArray(0);
    gl.BindBuffer(element_buffer, geometry_buffers[1]);
    gl.BufferData(element_buffer, sizeof(indices), indices.data(), dynamic_draw);
    gl.BindBuffer(feedback_buffer, geometry_buffers[2]);
    gl.BufferData(feedback_buffer, sizeof(QuadTrace), nullptr, dynamic_draw);
    gl.BindBufferBase(feedback_buffer, 0, geometry_buffers[2]);
    glEnable(rasterizer_discard);
    gl.BeginTransformFeedback(GL_TRIANGLES);
    gl.DrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(indices.size()), GL_UNSIGNED_SHORT, nullptr,
                             static_cast<GLsizei>(quad_models.size()));
    gl.EndTransformFeedback();
    glDisable(rasterizer_discard);

    QuadTrace actual{};
    gl.GetBufferSubData(feedback_buffer, 0, sizeof(actual), actual.data());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const std::size_t instance = i / captured_indices.size();
        const auto& model = quad_models[instance];
        const auto& color = quad_colors[instance];
        const auto& point = captured_vertices[captured_indices[i % captured_indices.size()]];
        const Vector clip = color[3] == 0.f ? Vector{2, 2, 2, 1} : Vector{
            2.f * (point[0] * model[0] + model[12]),
            0.5f * (point[1] * model[5] + model[13]),
            2.f * (point[0] * model[2] + point[1] * model[6] + model[14]) + 1.f + 0.0051f,
            1.f,
        };
        const char* label = original ? "Captured" : "Restored";
        if (actual[i].color != color) {
            std::cerr << label << " indexed quad color mismatch at vertex " << i << '\n';
            return false;
        }
        for (std::size_t component = 0; component < clip.size(); ++component) {
            if (!(std::abs(actual[i].clip[component] - clip[component]) <= 1e-6f)) {
                std::cerr << label << " indexed quad vertex " << i
                          << " component " << component << " was " << actual[i].clip[component]
                          << ", expected " << clip[component] << '\n';
                return false;
            }
        }
    }
    return true;
}

std::string source_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>{file}, {}};
}

}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Expected captured compute, captured vertex, and restored vertex shader sources\n";
        return 1;
    }
    WglSurface surface;
    GLint major = 0, minor = 0;
    if (surface.open(32, 32)) {
        glGetIntegerv(0x821b, &major);
        glGetIntegerv(0x821c, &minor);
    }
    if (major < 4 || (major == 4 && minor < 3)) {
        return 77;
    }
    GLint compute_blocks = 0, vertex_blocks = 0, bindings = 0;
    glGetIntegerv(0x90db, &compute_blocks);
    glGetIntegerv(0x90d6, &vertex_blocks);
    glGetIntegerv(0x90dd, &bindings);
    if (compute_blocks < 9 || vertex_blocks < 8 || bindings < 9) {
        return 77;
    }
    const Gl gl;
    const GLuint original = link_compute(gl, source_file(argv[1]).c_str(), "Captured compute");
    const GLuint restored = link_compute(gl, opendrip::player_compute, "Restored compute");
    const GLuint original_vertex = link_quad_vertex(gl, source_file(argv[2]).c_str(), true);
    const GLuint restored_vertex = link_quad_vertex(gl, source_file(argv[3]).c_str(), false);
    if (!original || !restored || !original_vertex || !restored_vertex) {
        return 2;
    }
    const std::array passes{ComputePass{gl, original, true}, ComputePass{gl, restored, false}};

    std::array<GLuint, 9> buffers{};
    std::array<std::uint32_t, record_words * group_size> records{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    gl.BindBuffer(storage, buffers[0]);
    gl.BufferData(storage, sizeof(records), records.data(), dynamic_draw);
    gl.BindBufferBase(storage, 0, buffers[0]);
    constexpr std::array<GLsizei, 8> components{96, 4, 16, 4, 112, 4, 16, 4};
    for (std::size_t i = 0; i < components.size(); ++i) {
        gl.BindBuffer(storage, buffers[i + 1]);
        gl.BufferData(storage, components[i] * group_size * sizeof(float), nullptr, dynamic_draw);
        gl.BindBufferBase(storage, static_cast<GLuint>(i + 1), buffers[i + 1]);
    }

    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    DispatchInput input{};
    while ((std::cin >> std::ws).peek() != std::char_traits<char>::eof()) {
        if (!read_dispatch_input(input)) {
            return 3;
        }
        gl.BindBuffer(storage, buffers[0]);
        gl.BufferSubData(storage, 0, sizeof(input.words), input.words.data());
        for (const auto& pass : passes) {
            pass.configure(gl, input);
            trace_compute(gl, buffers[7], buffers[8]);
        }
    }

    gl.BindBuffer(storage, buffers[7]);
    gl.BufferSubData(storage, 0, sizeof(quad_models), quad_models.data());
    gl.BindBuffer(storage, buffers[8]);
    gl.BufferSubData(storage, 0, sizeof(quad_colors), quad_colors.data());
    if (!check_quad(gl, original_vertex, true, buffers) || !check_quad(gl, restored_vertex, false, buffers)) {
        return 5;
    }
    return glGetError() == GL_NO_ERROR ? 0 : 4;
}
