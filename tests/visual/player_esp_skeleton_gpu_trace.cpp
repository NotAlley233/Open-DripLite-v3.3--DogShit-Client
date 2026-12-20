#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr GLenum storage = 0x90d2;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLenum feedback_buffer = 0x8c8e;
constexpr GLenum rasterizer_discard = 0x8c89;
constexpr GLuint players = 16;
constexpr GLuint group_size = 64;
constexpr GLuint matrix_components = 7 * 16;
constexpr std::array<float, 24> box_corners{
    0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1,
    0, 1, 0, 1, 1, 0, 1, 1, 1, 0, 1, 1,
};
constexpr auto corner_count = static_cast<GLsizei>(box_corners.size() / 3);
constexpr double tolerance = 1e-5;

struct Geometry {
    const char* enabled_uniform;
    const char* restored_enabled_uniform;
    const char* range_uniform;
    const char* restored_range_uniform;
    int esp_type;
    int parts;
    GLuint transform_buffer;
};

constexpr Geometry model_geometry{"modelEnabled", "model_enabled", nullptr, nullptr, 0, 6, 1};
constexpr Geometry box_geometry{"boxEnabled", "box_enabled", "boxRange", "box_range_squared", 1, 1, 3};
constexpr Geometry skeleton_geometry{"skeletonEnabled", "skeleton_enabled", "skeletonRange",
                                     "skeleton_range_squared", 2, 7, 5};

struct Context {
    Context() {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW type{};
        type.style = CS_OWNDC;
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = instance;
        type.lpszClassName = L"OpenDripSkeletonShaderTrace";
        if (!RegisterClassW(&type)) {
            return;
        }
        window = CreateWindowW(type.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, instance, nullptr);
        if (!window) {
            return;
        }
        dc = GetDC(window);
        PIXELFORMATDESCRIPTOR format{};
        format.nSize = sizeof(format);
        format.nVersion = 1;
        format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        format.iPixelType = PFD_TYPE_RGBA;
        format.cColorBits = 32;
        format.cDepthBits = 24;
        if (dc && SetPixelFormat(dc, ChoosePixelFormat(dc, &format), &format)) {
            rc = wglCreateContext(dc);
            active = rc && wglMakeCurrent(dc, rc);
        }
    }

    ~Context() {
        if (active) {
            wglMakeCurrent(nullptr, nullptr);
        }
        if (rc) {
            wglDeleteContext(rc);
        }
        if (dc) {
            ReleaseDC(window, dc);
        }
        if (window) {
            DestroyWindow(window);
        }
    }

    bool supports_compute() const {
        if (!active) {
            return false;
        }
        GLint major = 0, minor = 0;
        glGetIntegerv(0x821b, &major);
        glGetIntegerv(0x821c, &minor);
        return major > 4 || (major == 4 && minor >= 3);
    }

    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    bool active = false;
};

template<class Function>
Function get_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    if (const auto value = reinterpret_cast<std::intptr_t>(address); value >= -1 && value <= 3) {
        return nullptr;
    }
    Function result;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}

struct Gl {
#define LOAD_GL(ret, name, ...) \
    using name##Function = ret (APIENTRY*)(__VA_ARGS__); \
    name##Function name = get_proc<name##Function>("gl" #name);
    LOAD_GL(GLuint, CreateShader, GLenum)
    LOAD_GL(GLuint, CreateProgram, void)
    LOAD_GL(void, ShaderSource, GLuint, GLsizei, const char* const*, const GLint*)
    LOAD_GL(void, CompileShader, GLuint)
    LOAD_GL(void, GetShaderiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei*, char*)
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
    LOAD_GL(void, Uniform4fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BindBufferBase, GLenum, GLuint, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, GetBufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, void*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, BeginTransformFeedback, GLenum)
    LOAD_GL(void, EndTransformFeedback, void)
    LOAD_GL(void, DrawArraysInstanced, GLenum, GLint, GLsizei, GLsizei)
#undef LOAD_GL

    GLuint program(std::initializer_list<std::pair<GLenum, const char*>> sources,
                   const char* feedback_color = nullptr) const {
        const GLuint program = CreateProgram();
        for (const auto& [stage, source] : sources) {
            const GLuint shader = CreateShader(stage);
            ShaderSource(shader, 1, &source, nullptr);
            CompileShader(shader);
            GLint compiled = GL_FALSE;
            GetShaderiv(shader, 0x8b81, &compiled);
            if (compiled == GL_FALSE) {
                std::array<char, 2048> log{};
                GetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
                std::cerr << log.data() << '\n';
                return 0;
            }
            AttachShader(program, shader);
            DeleteShader(shader);
        }
        if (feedback_color) {
            const std::array varyings{"gl_Position", feedback_color};
            TransformFeedbackVaryings(program, static_cast<GLsizei>(varyings.size()), varyings.data(), 0x8c8c);
        }
        LinkProgram(program);
        GLint linked = GL_FALSE;
        GetProgramiv(program, 0x8b82, &linked);
        if (linked == GL_FALSE) {
            std::array<char, 2048> log{};
            GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
            std::cerr << log.data() << '\n';
            return 0;
        }
        return program;
    }
};

struct Player {
    std::array<float, 4> position, previous, angles, gait;
    std::array<std::uint32_t, 4> flags;
    std::array<float, 2> swing;
};

struct Inputs {
    Inputs() {
        // Include out-of-domain phases to compare both programs' NaN handling.
        constexpr std::array<std::array<float, 2>, players> swings{{
            {0.f, 0.f}, {0.f, 0.f}, {0.f, 0.f}, {0.82f, 0.95f},
            {82.f, 24.f}, {-4.f, -7.f}, {-9990.f, -9990.f}, {-10000.f, -10000.f},
            {-9990.f, -9989.75f}, {0.f, 0.f}, {0.75f, 0.125f}, {20.f, 30.f},
            {300.f, 360.f}, {0.02f, 0.98f}, {1.f, 1.f}, {0.5f, 0.5f}
        }};
        for (GLuint index = 0; index < players; ++index) {
            Player player{};
            const auto i = static_cast<float>(index);
            player.position = {i * 2.f - 8.f, 0.5f, 6.f + i * 0.25f, i * 0.3f};
            player.previous = {player.position[0] - 1.f, 0.25f, player.position[2] + 0.5f, i * 16.f};
            player.angles = {20.f, -5.f, 31.f, -65.f};
            player.gait = {i * 15.f, -7.f, 0.42f + static_cast<float>(index % 4) * 0.3f, 0.65f};
            player.swing = swings[index];
            for (std::uint32_t flag = 0; flag < player.flags.size(); ++flag) {
                player.flags[flag] = (index >> flag) & 1u;
            }
            auto& entry = original[index];
            const std::array colors{i / 32.f, 0.4f, 0.6f, 1.f,
                                    0.2f, 0.4f, 0.6f, index % 2 ? 0.5f : 1.f,
                                    0.7f, 0.4f, 0.6f, 1.f};
            std::copy(colors.begin(), colors.end(), entry.begin());
            std::copy_n(player.position.begin(), 3, entry.begin() + 12);
            std::copy_n(player.previous.begin(), 3, entry.begin() + 16);
            std::copy(player.angles.begin(), player.angles.end(), entry.begin() + 20);
            std::copy_n(player.gait.begin(), 2, entry.begin() + 24);
            std::copy_n(player.gait.begin() + 2, 2, entry.begin() + 28);
            std::copy(player.swing.begin(), player.swing.end(), entry.begin() + 30);
            entry[32] = player.previous[3];
            entry[33] = player.position[3];
            std::memcpy(entry.data() + 37, player.flags.data(), sizeof(player.flags));
        }
    }

    std::array<std::array<float, 44>, group_size> original{};
};

struct Output {
    std::array<std::array<float, 4>, players> colors{};
    std::array<float, players * matrix_components> matrices{};
};

using Buffers = std::array<GLuint, 9>;

Output compute(const Gl& gl, GLuint program, bool original, const Geometry& geometry,
               const Buffers& buffers, const Inputs& inputs, int version, float partial, float range) {
    gl.UseProgram(program);
    const auto location = [&](const char* name) { return gl.GetUniformLocation(program, name); };
    gl.BindBuffer(storage, buffers[0]);
    gl.BufferData(storage, sizeof(inputs.original), inputs.original.data(), dynamic_draw);
    if (original) {
        gl.Uniform1i(location("protocolVersion"), version);
        gl.Uniform1f(location("partialTick"), partial);
        gl.Uniform1f(location("prevEyeHeight"), 1.25f);
        gl.Uniform1f(location("eyeHeight"), 1.625f);
    } else {
        gl.Uniform1i(location("player_count"), players);
        gl.Uniform1i(location("protocol_version"), version);
        gl.Uniform1f(location("partial"), partial);
        gl.Uniform1f(location("eye_height"), 1.625f);
        gl.Uniform1f(location("previous_eye_height"), 1.25f);
    }
    const bool all_enabled = partial >= 0.625f;
    for (const auto& output : {model_geometry, box_geometry, skeleton_geometry}) {
        const bool selected = output.esp_type == geometry.esp_type;
        gl.Uniform1i(location(original ? output.enabled_uniform : output.restored_enabled_uniform),
                     all_enabled || selected);
        if (output.range_uniform) {
            gl.Uniform1f(location(original ? output.range_uniform : output.restored_range_uniform),
                         selected ? range : range + 3.f * static_cast<float>(output.esp_type));
        }
    }
    constexpr std::array<float, 24> planes{1,0,0,1, -1,0,0,16, 0,1,0,1, 0,-1,0,4, 0,0,1,1, 0,0,-1,12};
    if (original) {
        for (std::size_t index = 0; index < 6; ++index) {
            const auto name = "frustum" + std::to_string(index + 1);
            gl.Uniform4fv(location(name.c_str()), 1, planes.data() + index * 4);
        }
    } else {
        gl.Uniform4fv(location("frustum[0]"), 6, planes.data());
    }
    for (GLuint index = 0; index < buffers.size(); ++index) {
        gl.BindBufferBase(storage, index, buffers[index]);
    }
    gl.DispatchCompute(1, 1, 1);
    gl.MemoryBarrier(0x2000 | 0x0200); // Shader storage and buffer-update barriers for readback.
    Output result;
    const auto transform_buffer = geometry.transform_buffer;
    gl.BindBuffer(storage, buffers[transform_buffer + 1]);
    gl.GetBufferSubData(storage, 0, sizeof(result.colors), result.colors.data());
    gl.BindBuffer(storage, buffers[transform_buffer]);
    gl.GetBufferSubData(storage, 0, sizeof(result.matrices), result.matrices.data());
    return result;
}

using VertexTrace = std::array<float, players * corner_count * 8>;

VertexTrace trace_vertices(const Gl& gl, GLuint program, GLuint vertices, GLuint feedback, bool original,
                           const Geometry& geometry, int part, const Buffers& buffers) {
    constexpr std::array<float, 16> projection{
        1.25f, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 0.75f, 0, 0, 0, 0.5f, 1
    };
    constexpr std::array<float, 16> view{
        0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 2, 3, 4, 1
    };
    gl.UseProgram(program);
    const auto location = [&](const char* name) { return gl.GetUniformLocation(program, name); };
    gl.UniformMatrix4fv(location(original ? "projectionMatrix" : "projection"), 1, GL_FALSE, projection.data());
    gl.UniformMatrix4fv(location(original ? "viewMatrix" : "model_view"), 1, GL_FALSE, view.data());
    gl.Uniform1i(location(original ? "espType" : "part_count"), original ? geometry.esp_type : geometry.parts);
    gl.Uniform1i(location("part"), part);
    const auto storage_index = original ? geometry.transform_buffer : 5u;
    gl.BindBufferBase(storage, storage_index, buffers[geometry.transform_buffer]);
    gl.BindBufferBase(storage, storage_index + 1, buffers[geometry.transform_buffer + 1]);
    gl.BindBuffer(array_buffer, vertices);
    const auto offset = original ? 0 : sizeof(box_corners);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float),
                           reinterpret_cast<const void*>(offset));
    gl.EnableVertexAttribArray(0);
    gl.BindBufferBase(feedback_buffer, 0, feedback);
    glEnable(rasterizer_discard);
    gl.BeginTransformFeedback(GL_POINTS);
    gl.DrawArraysInstanced(GL_POINTS, 0, corner_count, players);
    gl.EndTransformFeedback();
    glDisable(rasterizer_discard);

    VertexTrace result{};
    gl.BindBuffer(feedback_buffer, feedback);
    gl.GetBufferSubData(feedback_buffer, 0, sizeof(result), result.data());
    return result;
}

std::string source_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

double component_error(float original, float restored, bool model) {
    // A negative phase above the original gate can propagate NaNs from sqrt through the model.
    if (model && std::isnan(original) && std::isnan(restored)) {
        return 0.0;
    }
    return std::abs(static_cast<double>(original) - restored);
}

}

int main(int argc, char** argv) {
    const bool model = argc == 8 && std::string_view(argv[7]) == "model";
    if (argc != 5 && argc != 7 && !model) {
        std::cerr << "Expected four shader sources, two original draw stages for boxes or model, and model mode\n";
        return 1;
    }
    const bool trace_draw = argc >= 7;
    const auto& geometry = model ? model_geometry : (trace_draw ? box_geometry : skeleton_geometry);
    const Context context;
    if (!context.supports_compute()) {
        return 77;
    }
    const Gl gl;
    const auto original = source_file(argv[1]);
    const auto restored = source_file(argv[2]);
    const auto vertex = source_file(argv[3]);
    const auto fragment = source_file(argv[4]);
    const auto reference_program = gl.program({{0x91b9, original.c_str()}});
    const auto restored_program = gl.program({{0x91b9, restored.c_str()}});
    const auto restored_draw = gl.program({{0x8b31, vertex.c_str()}, {0x8b30, fragment.c_str()}},
                                          trace_draw ? "vertex_color" : nullptr);
    if (!reference_program || !restored_program || !restored_draw) {
        return 2;
    }

    GLuint reference_draw = 0, vertices = 0, feedback = 0;
    if (trace_draw) {
        const auto reference_vertex = source_file(argv[5]);
        const auto reference_fragment = source_file(argv[6]);
        reference_draw = gl.program({{0x8b31, reference_vertex.c_str()}, {0x8b30, reference_fragment.c_str()}},
                                    "vertexColor");
        if (!reference_draw) {
            return 2;
        }
        GLuint vao = 0;
        gl.GenVertexArrays(1, &vao);
        gl.BindVertexArray(vao);
        gl.GenBuffers(1, &vertices);
        gl.BindBuffer(array_buffer, vertices);
        std::array<float, box_corners.size() * 2> positions;
        std::copy(box_corners.begin(), box_corners.end(), positions.begin());
        std::transform(box_corners.begin(), box_corners.end(), positions.begin() + box_corners.size(),
                       [](float value) { return value - 0.5f; });
        gl.BufferData(array_buffer, sizeof(positions), positions.data(), dynamic_draw);
        gl.GenBuffers(1, &feedback);
        gl.BindBuffer(feedback_buffer, feedback);
        gl.BufferData(feedback_buffer, sizeof(VertexTrace), nullptr, dynamic_draw);
    }

    const Inputs inputs;
    Buffers reference_buffers{}, restored_buffers{};
    for (auto* buffers : {&reference_buffers, &restored_buffers}) {
        gl.GenBuffers(static_cast<GLsizei>(buffers->size()), buffers->data());
        for (GLuint index = 1; index < buffers->size(); ++index) {
            gl.BindBuffer(storage, (*buffers)[index]);
            gl.BufferData(storage, group_size * matrix_components * sizeof(float), nullptr, dynamic_draw);
        }
    }
    double maximum_error = 0.0;
    double vertex_error = 0.0;
    unsigned visible = 0, culled = 0;
    const GLuint components = geometry.parts * 16;
    for (int version : {15, 25, 26, 36, 37, 54}) {
        if (!model && version != 15 && version != 54) {
            continue;
        }
        for (float partial : {0.f, 0.25f, 0.625f, 1.f}) {
            for (float range : {0.f, 6.f, 30.f}) {
                const auto first = compute(gl, reference_program, true, geometry, reference_buffers, inputs, version, partial, range);
                const auto second = compute(gl, restored_program, false, geometry, restored_buffers, inputs, version, partial, range);
                if (first.colors != second.colors) {
                    std::cerr << "Color mismatch at " << version << ' ' << partial << ' ' << range << '\n';
                    return 3;
                }
                for (GLuint player = 0; player < players; ++player) {
                    if (first.colors[player][3] == 0.f) {
                        ++culled;
                        continue;
                    }
                    ++visible;
                    for (GLuint c = 0; c < components; ++c) {
                        const auto slot = player * components + c;
                        const auto error = component_error(first.matrices[slot], second.matrices[slot], model);
                        if (!std::isfinite(error) || error > tolerance) {
                            std::cerr << "Matrix mismatch at " << version << ' ' << partial << ' ' << range << ' '
                                      << player << ' ' << c << ": " << first.matrices[slot] << " vs "
                                      << second.matrices[slot] << '\n';
                            return 4;
                        }
                        maximum_error = std::max(maximum_error, error);
                    }
                }
                for (int part = 0; trace_draw && part < geometry.parts; ++part) {
                    const auto first_vertices = trace_vertices(gl, reference_draw, vertices, feedback, true, geometry, part,
                                                               reference_buffers);
                    const auto second_vertices = trace_vertices(gl, restored_draw, vertices, feedback, false, geometry, part,
                                                                restored_buffers);
                    for (std::size_t index = 0; index < first_vertices.size(); ++index) {
                        const auto error = component_error(first_vertices[index], second_vertices[index], model);
                        if (!std::isfinite(error) || error > tolerance) {
                            std::cerr << "Vertex mismatch at " << version << ' ' << partial << ' ' << range <<
                                ' ' << part << ' ' << index << ": " << first_vertices[index] << " vs "
                                << second_vertices[index] << '\n';
                            return 7;
                        }
                        vertex_error = std::max(vertex_error, error);
                    }
                }
            }
        }
    }
    if (const auto error = glGetError(); error != GL_NO_ERROR) {
        std::cerr << "OpenGL error " << error << '\n';
        return 5;
    }
    std::cout << visible << " visible and " << culled << " culled instances matched; maximum matrix error "
              << maximum_error << " (tolerance " << tolerance << ")\n";
    if (trace_draw) {
        std::cout << (visible + culled) * corner_count * geometry.parts
                  << (model ? " model" : " box") << " vertex positions and colors matched; maximum component error "
                  << vertex_error << " (tolerance " << tolerance << ")\n";
    }
    return visible > 0 && culled > 0 ? 0 : 6;
}
