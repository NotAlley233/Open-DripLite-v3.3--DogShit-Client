#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../shared/wgl_surface.hpp"
#include "../../src/render/visual/world_glyph_compute.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr GLenum storage = 0x90d2;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum element_buffer = 0x8893;
constexpr GLenum feedback_buffer = 0x8c8e;
constexpr GLenum rasterizer_discard = 0x8c89;
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLuint group_size = 64;

template<class Function>
Function get_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    if (const auto value = reinterpret_cast<std::intptr_t>(address); value >= -1 && value <= 3) {
        throw std::runtime_error(std::string("Missing WGL function ") + name);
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
    LOAD_GL(void, GetBufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, void*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, VertexAttribIPointer, GLuint, GLint, GLenum, GLsizei, const void*)
    LOAD_GL(void, BeginTransformFeedback, GLenum)
    LOAD_GL(void, EndTransformFeedback, void)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
#undef LOAD_GL
};

std::string source_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(std::string("Cannot open shader source ") + path);
    }
    return {std::istreambuf_iterator<char>{file}, {}};
}

GLuint require_link(const Gl& gl, GLuint program, const char* label) {
    GLint status = GL_FALSE;
    gl.GetProgramiv(program, 0x8b82, &status); // GL_LINK_STATUS
    if (status == GL_FALSE) {
        std::array<char, 4096> log{};
        gl.GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        throw std::runtime_error(std::string(label) + " shader failed to link\n" + log.data());
    }
    return program;
}

GLuint link_compute(const Gl& gl, const char* source, const char* label) {
    return require_link(gl, gl.CreateShaderProgramv(0x91b9, 1, &source), label); // GL_COMPUTE_SHADER
}

enum class VertexProgram { captured_text, captured_icon, restored };

GLuint link_vertex(const Gl& gl, const char* source, VertexProgram kind) {
    const GLuint shader = gl.CreateShader(0x8b31); // GL_VERTEX_SHADER
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    const GLuint program = gl.CreateProgram();
    gl.AttachShader(program, shader);
    gl.DeleteShader(shader);
    constexpr std::array text{"gl_Position", "texCoord", "fragColor", "gl_SkipComponents2"};
    // Capture the original icon atlas UV; the unit coordinate is checked from
    // the restored output contract separately.
    constexpr std::array icon{"gl_Position", "texCoord", "fragColor", "glint", "gl_SkipComponents1"};
    constexpr std::array restored{"gl_Position", "uv", "rgba", "glint", "shadow_enabled"};
    const char* const* varyings = text.data();
    GLsizei count = static_cast<GLsizei>(text.size());
    const char* label = "Captured text vertex";
    if (kind == VertexProgram::captured_icon) {
        varyings = icon.data();
        count = static_cast<GLsizei>(icon.size());
        label = "Captured icon vertex";
    } else if (kind == VertexProgram::restored) {
        varyings = restored.data();
        count = static_cast<GLsizei>(restored.size());
        label = "Restored vertex";
    }
    gl.TransformFeedbackVaryings(program, count, varyings, 0x8c8c); // GL_INTERLEAVED_ATTRIBS
    gl.LinkProgram(program);
    return require_link(gl, program, label);
}

GLint uniform(const Gl& gl, GLuint program, const char* name) {
    const GLint location = gl.GetUniformLocation(program, name);
    if (location < 0) {
        throw std::runtime_error(std::string("Missing active shader uniform ") + name);
    }
    return location;
}

using Vec2 = std::array<GLfloat, 2>;
using Vec3 = std::array<GLfloat, 3>;
using Vec4 = std::array<GLfloat, 4>;
using Matrix = std::array<GLfloat, 16>;

struct Metric {
    GLint x, y, width, height, x_offset, y_offset, advance, padding;
};

struct GlyphInput {
    Vec4 position, previous_position;
    Vec2 offset;
    GLfloat x_offset, y_offset;
    Vec4 color;
    GLfloat size;
    GLuint glyph, mask;
    GLfloat wave;
    GLint linear;
    GLfloat thickness;
    GLint scoreboard;
    GLfloat height;
    GLint sneaking, fixed_scale;
    GLfloat padding_1, padding_2;
};

struct GlyphOutput {
    Matrix transform;
    std::array<GLfloat, 8> uv;
    Vec4 color;
    GLint linear;
    GLfloat thickness, wave, font_height;
};

static_assert(sizeof(Metric) == 32);
static_assert(sizeof(GlyphInput) == 112);
static_assert(sizeof(GlyphOutput) == 128);

struct Atlas {
    std::array<Metric, 4> metrics;
    GLfloat padding, line_height, base_size, width, height;
};

constexpr Atlas text_atlas{{{{22, 17, 88, 154, -5, 4, 75, 0}, {100, 183, 62, 70, 3, 16, 61, 0},
                            {171, 47, 1, 25, 8, -5, 27, 0}, {0, 0, 0, 0, 0, 0, 34, 0}}},
                          13, 150, 128, 1043, 877};
constexpr Atlas icon_atlas{{{{17, 5, 16, 16, 0, 0, 16, 0}, {101, 7, 16, 16, 0, 0, 16, 0},
                            {162, 20, 24, 24, -2, 1, 24, 0}, {312, 68, 14, 9, 1, 3, 16, 0}}},
                          0, 16, 16, 368, 128};

struct Case {
    GLint count, protocol;
    GLfloat partial;
    bool icons;
};

constexpr std::array cases{
    Case{0, 25, 0, false}, Case{1, 47, 0.5f, false}, Case{63, 25, 0, false},
    Case{64, 26, 0.375f, false}, Case{65, 47, 1, false}, Case{65, 769, 0.625f, true},
    Case{10001, 769, 0.625f, false},
};

GlyphInput glyph_input(GLuint index, const Case& test) {
    // The first nine records include the exact distance and frustum thresholds.
    constexpr std::array positions{1.f, 7.5f, 7.625f, 10.f, 9.875f, -2.f, -2.125f, -1.875f, 30.f, 2.f, 4.f, 6.f};
    const auto slot = index % positions.size();
    const float x = positions[slot];
    const float variation = static_cast<float>(index % 17);
    GlyphInput glyph{};
    glyph.previous_position = {x, slot == 9 ? -1.3f : 0.f, 0, 1};
    glyph.position = glyph.previous_position;
    if (slot >= 10) {
        glyph.previous_position = {x - 1, -0.5f, -0.75f, 1};
        glyph.position = {x + 1.25f, 0.25f * variation, -5.f, 1};
    }
    glyph.offset = {variation * 0.25f - 1.5f, variation * 0.125f - 0.25f};
    glyph.x_offset = variation - 6.f;
    glyph.y_offset = 2.5f - 0.5f * variation;
    glyph.color = {(variation + 1.f) / 18.f, 0.75f, 0.25f, slot == 7 ? 0.f : 0.625f};
    glyph.size = test.icons ? 8.f : 3.5f + variation * 0.25f;
    glyph.glyph = index % 4;
    glyph.mask = index & 3u;
    glyph.wave = index % 3 == 0 ? 0.5f : 0.f;
    glyph.linear = static_cast<GLint>(index % 2);
    glyph.thickness = test.icons ? -0.0075f * variation : 0.2f;
    glyph.scoreboard = slot != 8;
    glyph.height = slot >= 10 ? 1.75f : 0.f;
    glyph.sneaking = slot >= 10 && index % 2;
    glyph.fixed_scale = slot == 8 && index % 5 != 0;
    if (index >= static_cast<GLuint>(test.count)) {
        // The captured shader executes all padded lanes. Give each one a valid, visible input.
        glyph.previous_position = glyph.position = {4, 4, 1, 1};
    }
    return glyph;
}

GlyphOutput seed_output() {
    GlyphOutput seed{};
    seed.transform.fill(-100.f);
    seed.uv.fill(-75.f);
    seed.color.fill(-25.f);
    seed.linear = -8;
    seed.thickness = -9.f;
    seed.wave = -10.f;
    seed.font_height = -11.f;
    return seed;
}

template<class Range>
void upload(const Gl& gl, GLenum target, GLuint buffer, const Range& records) {
    gl.BindBuffer(target, buffer);
    gl.BufferData(target, static_cast<std::ptrdiff_t>(std::size(records) * sizeof(records[0])),
                  std::data(records), dynamic_draw);
}

std::vector<GlyphOutput> dispatch(const Gl& gl, GLuint program, GLuint buffer, const Case& test,
                                  GLuint groups, std::vector<GlyphOutput> outputs, bool captured) {
    const auto location = [&](const char* name) { return uniform(gl, program, name); };
    gl.UseProgram(program);
    gl.Uniform1i(location("protocolVersion"), test.protocol);
    if (!captured) {
        gl.Uniform1i(location("glyphCount"), test.count);
    }
    gl.Uniform2f(location("cameraYaw"), 32.5f, -71.25f);
    gl.Uniform2f(location("cameraPitch"), -17.5f, 28.75f);
    gl.Uniform1f(location("eyeHeight"), 1.8f);
    gl.Uniform1f(location("prevEyeHeight"), 0.875f);
    gl.Uniform1f(location("partialTick"), test.partial);
    const auto& atlas = test.icons ? icon_atlas : text_atlas;
    gl.Uniform1f(location("fontPadding"), atlas.padding);
    gl.Uniform1f(location("fontHeight"), atlas.line_height);
    gl.Uniform1f(location("fontImageSize"), atlas.base_size);
    gl.Uniform1f(location("imageWidth"), atlas.width);
    gl.Uniform1f(location("imageHeight"), atlas.height);
    constexpr std::array<Vec4, 6> frustum{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 10},
                                         {0, 0, -1, 10}, {-1, 0, 0, 40}, {0, -1, 0, 20}}};
    for (std::size_t plane = 0; plane < frustum.size(); ++plane) {
        const auto name = "frustum" + std::to_string(plane + 1);
        gl.Uniform4fv(location(name.c_str()), 1, frustum[plane].data());
    }
    upload(gl, storage, buffer, outputs);
    gl.BindBufferBase(storage, 2, buffer);
    gl.DispatchCompute(groups, 1, 1);
    gl.MemoryBarrier(0x2000 | 0x0200); // GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT
    gl.GetBufferSubData(storage, 0, static_cast<std::ptrdiff_t>(outputs.size() * sizeof(GlyphOutput)), outputs.data());
    return outputs;
}

template<std::size_t N>
bool close_values(const std::array<float, N>& actual, const std::array<float, N>& expected) {
    return std::equal(actual.begin(), actual.end(), expected.begin(), [](float left, float right) {
        return std::abs(left - right) <= 2e-6f * std::max(1.f, std::abs(right));
    });
}

bool same_bits(const GlyphOutput& first, const GlyphOutput& second) {
    return std::memcmp(&first, &second, sizeof(first)) == 0;
}

void check_compute(const Case& test, const std::vector<GlyphInput>& inputs, const std::vector<GlyphOutput>& captured,
                   const std::vector<GlyphOutput>& restored, const GlyphOutput& seed) {
    const auto count = static_cast<std::size_t>(test.count);
    for (std::size_t i = 0; i < restored.size(); ++i) {
        const auto require = [&](bool equal, const char* field) {
            if (!equal) {
                const auto label = test.icons ? "icon" : "text";
                throw std::runtime_error(std::string(label) + " compute count " + std::to_string(count) + " record " +
                                         std::to_string(i) + " mismatch in " + field);
            }
        };
        if (i >= count) {
            require(same_bits(restored[i], seed), "restored tail guard");
            if (i < inputs.size()) {
                require(captured[i].color == inputs[i].color, "captured dispatch padding");
            } else {
                require(same_bits(captured[i], seed), "captured dispatch extent");
            }
            continue;
        }
        const auto& original = captured[i];
        const auto& result = restored[i];
        const auto slot = i % 12;
        const bool culled = slot == 5 || slot == 6 || (slot == 9 && test.protocol > 25);
        if (culled) {
            auto expected = seed;
            expected.color = {};
            require(same_bits(original, expected) && same_bits(result, expected), "culled color and preserved output");
            continue;
        }
        require(original.color == inputs[i].color && result.color == original.color, "color");
        require(close_values(result.transform, original.transform), "transform");
        require(close_values(result.uv, original.uv), "atlas UV");
        const auto& atlas = test.icons ? icon_atlas : text_atlas;
        require(original.linear == inputs[i].linear && result.linear == original.linear, "linear filter flag");
        require(original.thickness == inputs[i].thickness && result.thickness == original.thickness, "thickness");
        require(original.wave == inputs[i].wave && result.wave == original.wave, "wave");
        require(original.font_height == atlas.line_height && result.font_height == original.font_height, "font height");
    }
}

constexpr std::array<Vec3, 4> native_vertices{{{1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 0}}};
constexpr std::array<std::uint16_t, 6> native_indices{3, 1, 0, 3, 2, 1};
constexpr std::array<GLuint, 10> icon_order{3, 0, 2, 4, 1, 7, 5, 6, 2, 8};
constexpr Matrix projection{1.25f, 0, 0, 0, 0, 0.75f, 0, 0, 0, 0, 0.5f, -0.125f, 0, 0, -0.5f, 1};
constexpr Matrix model_view{0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0.25f, -0.5f, 1.25f, 1};

struct IconVertex {
    Vec2 position;
    GLuint glyph;
};

struct FeedbackVertex {
    Vec4 clip;
    Vec2 uv;
    Vec4 color;
    GLfloat glint, shadow;
};
static_assert(sizeof(FeedbackVertex) == 12 * sizeof(GLfloat));

struct VertexTrace {
    GLuint program, output;
    GLint start;
    GLsizei instances;
    bool captured, icons, shadow;
};

std::vector<FeedbackVertex> trace_vertices(const Gl& gl, const VertexTrace& trace) {
    gl.UseProgram(trace.program);
    const auto location = [&](const char* name) { return uniform(gl, trace.program, name); };
    gl.UniformMatrix4fv(location("projection"), 1, GL_FALSE, projection.data());
    gl.UniformMatrix4fv(location(trace.captured ? "modelView" : "model_view"), 1, GL_FALSE, model_view.data());
    if (!trace.captured || !trace.icons) {
        gl.Uniform1i(location("baseInstance"), trace.start);
    }
    if (!trace.captured) {
        gl.Uniform1i(location("draw_icons"), trace.icons);
        gl.Uniform1i(location("draw_shadow"), trace.shadow);
    }
    gl.BindBufferBase(storage, 2, trace.output);

    GLuint vao = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    std::array<GLuint, 3> buffers{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    if (trace.captured) {
        upload(gl, array_buffer, buffers[0], native_vertices);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vec3), nullptr);
        gl.EnableVertexAttribArray(0);
    } else if (trace.icons) {
        std::vector<IconVertex> vertices;
        for (const GLuint glyph : icon_order) {
            for (const auto corner : native_indices) {
                const auto& point = native_vertices[corner];
                vertices.push_back({{point[0], point[1]}, glyph});
            }
        }
        upload(gl, array_buffer, buffers[0], vertices);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(IconVertex), nullptr);
        gl.VertexAttribIPointer(1, 1, GL_UNSIGNED_INT, sizeof(IconVertex),
                                reinterpret_cast<const void*>(offsetof(IconVertex, glyph)));
        gl.EnableVertexAttribArray(0);
        gl.EnableVertexAttribArray(1);
    }
    const auto quad_count = static_cast<std::size_t>(trace.instances);
    std::vector<FeedbackVertex> vertices(quad_count * native_indices.size());
    upload(gl, feedback_buffer, buffers[2], vertices);
    gl.BindBufferBase(feedback_buffer, 0, buffers[2]);

    const bool expanded_icons = !trace.captured && trace.icons;
    if (!expanded_icons) {
        upload(gl, element_buffer, buffers[1], native_indices);
    }
    glEnable(rasterizer_discard);
    gl.BeginTransformFeedback(GL_TRIANGLES);
    if (expanded_icons) {
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
    } else {
        gl.DrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(native_indices.size()), GL_UNSIGNED_SHORT,
                                 nullptr, trace.instances);
    }
    gl.EndTransformFeedback();
    glDisable(rasterizer_discard);
    gl.GetBufferSubData(feedback_buffer, 0, static_cast<std::ptrdiff_t>(vertices.size() * sizeof(FeedbackVertex)),
                        vertices.data());
    return vertices;
}

void check_vertices(const Gl& gl, GLuint captured, GLuint restored, GLuint captured_output, GLuint restored_output,
                    const std::vector<GlyphOutput>& outputs, bool icons) {
    const GLint first = icons ? 0 : 55;
    constexpr auto instances = static_cast<GLsizei>(icon_order.size());
    const auto original = trace_vertices(gl, {captured, captured_output, first, instances, true, icons, false});
    for (const bool shadow : {false, true}) {
        const auto actual = trace_vertices(gl, {restored, restored_output, first, instances, false, icons, shadow});
        for (std::size_t i = 0; i < actual.size(); ++i) {
            const std::size_t instance = i / native_indices.size();
            const auto glyph = icons ? icon_order[instance] : instance;
            const auto& source = original[glyph * native_indices.size() + i % native_indices.size()];
            const auto& target = actual[i];
            const auto check = [&](bool equal, const char* field) {
                if (!equal) {
                    throw std::runtime_error(std::string(icons ? "Icon" : "Text") + " vertex " + std::to_string(i) +
                                             " mismatch in " + field);
                }
            };
            check(close_values(target.clip, source.clip), "clip position");
            const auto index = static_cast<std::size_t>(first) + glyph;
            if (outputs[index].color[3] == 0.f) {
                check(target.clip == Vec4{2, 2, 2, 1}, "offscreen position");
                continue;
            }
            check(close_values(target.uv, source.uv), "atlas UV");
            check(target.color == source.color && source.color == outputs[index].color, "color");
            check(target.glint == (icons ? source.glint : -1.f), "glint");
            check(target.shadow == static_cast<float>(shadow && !icons), "shadow flag");
        }
    }
}

void run(const Gl& gl, char** argv) {
    const GLuint original = link_compute(gl, source_file(argv[1]).c_str(), "Captured compute");
    const GLuint restored = link_compute(gl, opendrip::world_glyph_compute, "Restored compute");
    const GLuint original_text = link_vertex(gl, source_file(argv[2]).c_str(), VertexProgram::captured_text);
    const GLuint original_icon = link_vertex(gl, source_file(argv[3]).c_str(), VertexProgram::captured_icon);
    const GLuint restored_vertex = link_vertex(gl, opendrip::world_glyph_vertex, VertexProgram::restored);
    std::array<GLuint, 4> buffers{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    const auto seed = seed_output();
    for (const auto& test : cases) {
        const auto groups = std::max(1u, (static_cast<GLuint>(test.count) + group_size - 1) / group_size);
        std::vector<GlyphInput> input(groups * group_size);
        for (GLuint i = 0; i < groups * group_size; ++i) {
            input[i] = glyph_input(i, test);
        }
        upload(gl, storage, buffers[0], (test.icons ? icon_atlas : text_atlas).metrics);
        gl.BindBufferBase(storage, 0, buffers[0]);
        upload(gl, storage, buffers[1], input);
        gl.BindBufferBase(storage, 3, buffers[1]);
        const std::vector<GlyphOutput> seeded(input.size() + 1, seed);
        const auto captured_output = dispatch(gl, original, buffers[2], test, groups, seeded, true);
        const auto restored_output = dispatch(gl, restored, buffers[3], test, groups, seeded, false);
        check_compute(test, input, captured_output, restored_output, seed);
        if (test.count == 65) {
            check_vertices(gl, test.icons ? original_icon : original_text, restored_vertex,
                           buffers[2], buffers[3], captured_output, test.icons);
        }
    }
    if (const auto error = glGetError(); error != GL_NO_ERROR) {
        throw std::runtime_error("OpenGL error " + std::to_string(error));
    }
}

}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Expected captured compute, text vertex, and icon vertex shader sources\n";
        return 1;
    }
    WglSurface surface;
    GLint major = 0, minor = 0, vertex_blocks = 0;
    if (surface.open(32, 32)) {
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
        glGetIntegerv(0x90d6, &vertex_blocks); // GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS
    }
    if (major < 4 || (major == 4 && minor < 3) || vertex_blocks == 0) {
        return 77;
    }
    try {
        run(Gl{}, argv);
        std::cout << cases.size() << " world glyph compute cases match, including guarded partial groups and 10001 glyphs.\n"
                     "World text indexed and equipment expanded vertices match the captured vertices.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
    return 0;
}
