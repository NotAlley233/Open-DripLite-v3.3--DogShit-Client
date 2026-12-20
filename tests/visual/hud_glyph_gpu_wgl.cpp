#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../shared/wgl_surface.hpp"
#include "../../src/render/visual/hud_glyph_compute.hpp"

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
constexpr GLenum framebuffer = 0x8d40;
constexpr GLenum color_attachment = 0x8ce0;
constexpr GLsizei width = 32, height = 32;
constexpr GLuint group_size = 64;
static_assert(group_size == opendrip::hud_glyph_group_size);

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
    LOAD_GL(void, Uniform3fv, GLint, GLsizei, const GLfloat*)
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
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
    LOAD_GL(void, GenFramebuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)
    LOAD_GL(GLenum, CheckFramebufferStatus, GLenum)
#undef LOAD_GL
};

using opendrip::HudGlyphInput;
using opendrip::HudGlyphMetric;

struct GlyphOutput {
    std::array<GLfloat, 16> transform;
    std::array<GLfloat, 8> uv;
    std::array<GLfloat, 4> color;
    GLint linear;
    GLfloat thickness, wave, font_height;
};

static_assert(sizeof(HudGlyphMetric) == 32);
static_assert(sizeof(HudGlyphInput) == 64);
static_assert(sizeof(GlyphOutput) == opendrip::hud_glyph_output_size);

struct Font {
    GLfloat padding, line_height, base_size;
    std::array<HudGlyphMetric, 256> metrics;
};

Font font_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    Font font{};
    file.read(reinterpret_cast<char*>(&font.padding), sizeof(font.padding));
    file.read(reinterpret_cast<char*>(&font.line_height), sizeof(font.line_height));
    file.read(reinterpret_cast<char*>(&font.base_size), sizeof(font.base_size));
    file.read(reinterpret_cast<char*>(font.metrics.data()), sizeof(font.metrics));
    if (!file || file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error(std::string("Invalid captured font fixture ") + path);
    }
    return font;
}

std::string source_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(std::string("Cannot open shader source ") + path);
    }
    return {std::istreambuf_iterator<char>{file}, {}};
}

GLuint require_link(const Gl& gl, GLuint program, const char* label) {
    GLint linked = GL_FALSE;
    gl.GetProgramiv(program, 0x8b82, &linked); // GL_LINK_STATUS
    if (linked == GL_FALSE) {
        std::array<char, 4096> log{};
        gl.GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        throw std::runtime_error(std::string(label) + " shader failed to link\n" + log.data());
    }
    return program;
}

GLuint link_compute(const Gl& gl, const char* source, const char* label) {
    return require_link(gl, gl.CreateShaderProgramv(0x91b9, 1, &source), label); // GL_COMPUTE_SHADER
}

void attach_shader(const Gl& gl, GLuint program, GLenum stage, const char* source) {
    const GLuint shader = gl.CreateShader(stage);
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    gl.AttachShader(program, shader);
    gl.DeleteShader(shader);
}

template<std::size_t N>
GLuint link_vertex(const Gl& gl, const char* source, const std::array<const char*, N>& varyings, const char* label) {
    const GLuint program = gl.CreateProgram();
    attach_shader(gl, program, 0x8b31, source); // GL_VERTEX_SHADER
    gl.TransformFeedbackVaryings(program, static_cast<GLsizei>(N), varyings.data(), 0x8c8c); // GL_INTERLEAVED_ATTRIBS
    gl.LinkProgram(program);
    return require_link(gl, program, label);
}

GLuint link_draw(const Gl& gl, const char* vertex, const char* fragment, const char* label) {
    const GLuint program = gl.CreateProgram();
    attach_shader(gl, program, 0x8b31, vertex); // GL_VERTEX_SHADER
    attach_shader(gl, program, 0x8b30, fragment); // GL_FRAGMENT_SHADER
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

struct Case {
    GLuint count;
    GLfloat image_width, image_height;
};

constexpr std::array cases{
    // Use the captured CPU UV divisors and a non-square image to check the independent axes.
    Case{0, 1148, 1148}, Case{1, 1148, 1148}, Case{63, 1148, 1148}, Case{64, 1148, 1148},
    Case{65, 1283, 1193}, Case{9998, 1148, 1148}, Case{9999, 1283, 1193},
};

HudGlyphInput glyph_input(GLuint index) {
    constexpr std::array<GLuint, 12> glyphs{'A', ' ', 0, 'V', 'j', 'g', 183, '?', '!', 255, '.', 'W'};
    const float variation = static_cast<float>(index % 19);
    HudGlyphInput input{};
    input.position = {variation * 2.625f - 13.f, 22.125f - 1.5f * variation};
    input.pen = static_cast<float>(index % 256) * 54.125f - 12.25f;
    input.y_offset = variation * 0.5f - 3.75f;
    input.rgba = {(variation + 1.f) / 20.f, 0.75f, 0.25f, index % 13 == 10 ? 0.f : 0.625f};
    input.size = index % 17 == 12 ? 0.f : 6.75f + variation * 0.375f;
    input.glyph = glyphs[index % glyphs.size()];
    input.style = index % 4;
    input.wave = variation * 0.125f - 0.5f;
    input.linear = static_cast<GLint>(index % 2);
    input.thickness = variation * 0.0125f - 0.1f;
    return input;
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

std::vector<GlyphOutput> dispatch(const Gl& gl, GLuint program, GLuint buffer, const Font& font, const Case& test,
                                  GLuint groups, std::vector<GlyphOutput> outputs, bool captured) {
    const auto location = [&](const char* name) { return uniform(gl, program, name); };
    gl.UseProgram(program);
    gl.Uniform1f(location("fontPadding"), font.padding);
    gl.Uniform1f(location("fontHeight"), font.line_height);
    gl.Uniform1f(location("fontImageSize"), font.base_size);
    gl.Uniform1f(location("imageWidth"), test.image_width);
    gl.Uniform1f(location("imageHeight"), test.image_height);
    if (!captured) {
        gl.Uniform1i(location("glyphCount"), static_cast<GLint>(test.count));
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

void check_compute(const Case& test, const Font& font, const std::vector<HudGlyphInput>& inputs,
                   const std::vector<GlyphOutput>& captured, const std::vector<GlyphOutput>& restored,
                   const GlyphOutput& seed) {
    for (std::size_t i = 0; i < restored.size(); ++i) {
        const auto require = [&](bool equal, const char* field) {
            if (!equal) {
                throw std::runtime_error("HUD compute count " + std::to_string(test.count) + " record " +
                                         std::to_string(i) + " mismatch in " + field);
            }
        };
        const auto& original = captured[i];
        const auto& result = restored[i];
        if (i >= test.count) {
            require(same_bits(result, seed), "restored tail guard");
            if (i < inputs.size()) {
                require(original.color == inputs[i].rgba, "captured dispatch padding");
            } else {
                require(same_bits(original, seed), "captured dispatch extent");
            }
            continue;
        }
        const auto& input = inputs[i];
        require(original.color == input.rgba && result.color == original.color, "color");
        require(close_values(result.transform, original.transform), "transform");
        require(close_values(result.uv, original.uv), "atlas UV");
        require(original.linear == input.linear && result.linear == original.linear, "linear filter flag");
        require(original.thickness == input.thickness && result.thickness == original.thickness, "thickness");
        require(original.wave == input.wave && result.wave == original.wave, "wave");
        require(original.font_height == font.line_height && result.font_height == original.font_height, "font height");
        const auto& metric = font.metrics[input.glyph];
        if (metric.width == 0 && metric.height == 0) {
            require(result.transform[0] == 0.f && result.transform[5] == 0.f, "empty glyph extent");
        }
    }
}

using Vec2 = std::array<GLfloat, 2>;
using Vec3 = std::array<GLfloat, 3>;
using Vec4 = std::array<GLfloat, 4>;
using Matrix = std::array<GLfloat, 16>;

struct CapturedVertex {
    Vec4 clip;
    Vec2 uv;
    Vec4 rgba;
    GLint linear;
    GLfloat thickness, wave, line_height;
};

struct RestoredVertex {
    Vec4 clip;
    Vec2 uv;
    Vec3 tint;
    Vec2 style;
    GLfloat wave, line_height;
};

static_assert(sizeof(CapturedVertex) == 14 * sizeof(GLfloat));
static_assert(sizeof(RestoredVertex) == 13 * sizeof(GLfloat));

constexpr std::array<Vec3, 4> captured_corners{{{1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 0}}};
constexpr std::array<std::uint16_t, 6> captured_indices{3, 1, 0, 3, 2, 1};
constexpr Matrix projection{2.f / 1327, 0, 0, 0, 0, -2.f / 793, 0, 0, 0, 0, -0.25f, 0, -1, 1, 0, 1};
constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

std::array<GLuint, 2> glyph_vertex_arrays(const Gl& gl) {
    std::array<GLuint, 2> vaos{};
    gl.GenVertexArrays(static_cast<GLsizei>(vaos.size()), vaos.data());
    std::array<GLuint, 3> buffers{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());

    gl.BindVertexArray(vaos[0]);
    upload(gl, array_buffer, buffers[0], captured_corners);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vec3), nullptr);
    gl.EnableVertexAttribArray(0);
    upload(gl, element_buffer, buffers[1], captured_indices);
    gl.BindVertexArray(vaos[1]);
    upload(gl, element_buffer, buffers[2], opendrip::hud_glyph_indices);
    return vaos;
}

template<class Vertex>
std::vector<Vertex> trace_vertices(const Gl& gl, GLuint buffer, GLsizei instances, std::size_t index_count) {
    std::vector<Vertex> vertices(static_cast<std::size_t>(instances) * index_count);
    upload(gl, feedback_buffer, buffer, vertices);
    gl.BindBufferBase(feedback_buffer, 0, buffer);
    glEnable(rasterizer_discard);
    gl.BeginTransformFeedback(GL_TRIANGLES);
    gl.DrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(index_count), GL_UNSIGNED_SHORT, nullptr, instances);
    gl.EndTransformFeedback();
    glDisable(rasterizer_discard);
    gl.GetBufferSubData(feedback_buffer, 0, static_cast<std::ptrdiff_t>(vertices.size() * sizeof(Vertex)),
                        vertices.data());
    return vertices;
}

void check_vertices(const Gl& gl, GLuint captured, GLuint restored, GLuint captured_output, GLuint restored_output,
                    const std::array<GLuint, 2>& vaos, const std::vector<GlyphOutput>& outputs, GLsizei instances) {
    std::array<GLuint, 2> buffers{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());

    for (const GLfloat scale : {0.8f, 1.f, 1.75f}) {
        const Matrix model_view{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        gl.UseProgram(captured);
        gl.UniformMatrix4fv(uniform(gl, captured, "projection"), 1, GL_FALSE, projection.data());
        gl.UniformMatrix4fv(uniform(gl, captured, "modelView"), 1, GL_FALSE, model_view.data());
        gl.Uniform1i(uniform(gl, captured, "baseInstance"), 0);
        gl.BindBufferBase(storage, 2, captured_output);
        gl.BindVertexArray(vaos[0]);
        const auto original = trace_vertices<CapturedVertex>(gl, buffers[0], instances, captured_indices.size());

        gl.UseProgram(restored);
        gl.UniformMatrix4fv(uniform(gl, restored, "projection"), 1, GL_FALSE, projection.data());
        gl.Uniform1f(uniform(gl, restored, "scale"), scale);
        gl.Uniform1i(uniform(gl, restored, "baseInstance"), 0);
        gl.BindBufferBase(storage, 2, restored_output);
        gl.BindVertexArray(vaos[1]);
        const auto actual = trace_vertices<RestoredVertex>(gl, buffers[1], instances, opendrip::hud_glyph_indices.size());

        for (std::size_t i = 0; i < original.size(); ++i) {
            const auto require = [&](bool equal, const char* field) {
                if (!equal) {
                    throw std::runtime_error("HUD vertex " + std::to_string(i) + " at scale " + std::to_string(scale) +
                                             " mismatch in " + field);
                }
            };
            const auto& source = original[i];
            const auto& target = actual[i];
            require(close_values(target.clip, source.clip), "clip position");
            if (outputs[i / captured_indices.size()].color[3] == 0.f) {
                require(source.clip == Vec4{2, 2, 2, 1}, "offscreen position");
                continue;
            }
            require(close_values(target.uv, source.uv), "atlas UV");
            require(std::equal(target.tint.begin(), target.tint.end(), source.rgba.begin()), "RGB tint");
            require(target.style == Vec2{static_cast<float>(source.linear), source.thickness}, "filter and thickness");
            require(target.wave == source.wave && target.line_height == source.line_height, "wave and line height");
        }
    }
}

struct FragmentCase {
    GLsizei atlas_width, atlas_height;
    GLfloat thickness, wave, line_height;
    Vec4 tint, wave_base;
    bool multichannel = false;
};

constexpr std::array fragment_cases{
    FragmentCase{32, 16, -0.09f, 0.f, 155.f, {0.8f, 0.48f, 0.17f, 1.f}, {1.f, 1.f, 1.f, 1.f}},
    FragmentCase{64, 32, 0.02f, -1.5f, 31.f, {0.9f, 0.9f, 0.8f, 0.625f}, {0.1f, 0.1f, 0.1f, 1.f}},
    FragmentCase{32, 16, 0.03f, 0.75f, 27.f, {0.5f, 0.3f, 0.2f, 0.04f}, {1.f, 1.f, 1.f, 0.f}, true},
    FragmentCase{64, 32, -0.025f, 2.125f, 155.f, {0.9f, 0.8f, 0.85f, 0.625f}, {0.1f, 0.1f, 0.1f, 1.f}, true},
};
constexpr std::array fragment_labels{"Plain", "Wave", "Shadow", "Shadow wave"};
constexpr Vec4 clear_pixel{0.125f, 0.75f, 0.875f, 0.25f};
using Pixels = std::array<Vec4, width * height>;

void upload_fragment_atlas(const FragmentCase& test) {
    // Replicate the single-channel fallback for the native shader, and vary all
    // channels in the MSDF cases so using red or alpha alone changes the output.
    std::vector<std::array<GLubyte, 4>> texels;
    texels.reserve(static_cast<std::size_t>(test.atlas_width) * test.atlas_height);
    for (int y = 0; y < test.atlas_height; ++y) {
        for (int x = 0; x < test.atlas_width; ++x) {
            const auto distance = static_cast<GLubyte>((9 * x + 13 * y) % 256);
            const auto green = test.multichannel ? static_cast<GLubyte>((7 * x + 17 * y + 59) % 256) : distance;
            const auto blue = test.multichannel ? static_cast<GLubyte>((13 * x + 5 * y + 113) % 256) : distance;
            texels.push_back({distance, green, blue, static_cast<GLubyte>((19 * x + 23 * y) % 256)});
        }
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, test.atlas_width, test.atlas_height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 texels.data());
}

Pixels draw_fragments(const Gl& gl, GLuint vao) {
    gl.BindVertexArray(vao);
    glClear(GL_COLOR_BUFFER_BIT);
    gl.DrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr, 1);
    Pixels pixels{};
    glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, pixels.data());
    if (const auto error = glGetError(); error != GL_NO_ERROR) {
        throw std::runtime_error("OpenGL error " + std::to_string(error) + " reading HUD fragments");
    }
    return pixels;
}

void compare_pixels(const Pixels& expected, const Pixels& actual, const std::string& label, GLfloat cutoff) {
    for (std::size_t pixel = 0; pixel < expected.size(); ++pixel) {
        const auto& reference = expected[pixel][3] <= cutoff ? clear_pixel : expected[pixel];
        for (std::size_t channel = 0; channel < reference.size(); ++channel) {
            if (!(std::abs(actual[pixel][channel] - reference[channel]) <= 2e-5f)) {
                throw std::runtime_error(label + " cutoff " + std::to_string(cutoff) + " pixel (" +
                                         std::to_string(pixel % width) + ", " + std::to_string(pixel / width) +
                                         ") channel " + std::to_string(channel) + " was " +
                                         std::to_string(actual[pixel][channel]) + ", expected " +
                                         std::to_string(reference[channel]));
            }
        }
    }
}

void check_fragments(const Gl& gl, const char* vertex, char* const* fragments,
                     const std::array<GLuint, 2>& vaos, GLuint output_buffer) {
    std::array<GLuint, fragment_labels.size()> captured{};
    for (std::size_t i = 0; i < captured.size(); ++i) {
        captured[i] = link_draw(gl, vertex, source_file(fragments[i]).c_str(), fragment_labels[i]);
    }
    const GLuint restored = link_draw(gl, opendrip::hud_glyph_vertex, opendrip::hud_font_fragment, "Restored HUD font");

    GLuint target = 0;
    std::array<GLuint, 2> textures{};
    glGenTextures(static_cast<GLsizei>(textures.size()), textures.data());
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, 0x8814, width, height, 0, GL_RGBA, GL_FLOAT, nullptr); // GL_RGBA32F
    gl.GenFramebuffers(1, &target);
    gl.BindFramebuffer(framebuffer, target);
    gl.FramebufferTexture2D(framebuffer, color_attachment, GL_TEXTURE_2D, textures[0], 0);
    glDrawBuffer(color_attachment);
    glReadBuffer(color_attachment);
    if (gl.CheckFramebufferStatus(framebuffer) != 0x8cd5) { // GL_FRAMEBUFFER_COMPLETE
        throw std::runtime_error("HUD font framebuffer is incomplete");
    }
    glViewport(0, 0, width, height);
    glDisable(GL_DITHER);
    glClearColor(clear_pixel[0], clear_pixel[1], clear_pixel[2], clear_pixel[3]);
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812f); // GL_CLAMP_TO_EDGE
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812f);

    // A transparent first record exposes draws that ignore the group's base instance.
    std::array<GlyphOutput, 2> glyphs{};
    auto& glyph = glyphs[1];
    glyph.transform = {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, -1, -1, 0, 1};
    glyph.uv = {0.9375f, 0.0625f, 0.9375f, 0.9375f, 0.0625f, 0.9375f, 0.0625f, 0.0625f};
    gl.BindBufferBase(storage, 2, output_buffer);
    constexpr GLfloat legacy_cutoff = 0.1f;
    std::array<bool, fragment_labels.size()> has_discard{}, has_kept{};
    for (std::size_t index = 0; index < fragment_cases.size(); ++index) {
        const auto& test = fragment_cases[index];
        upload_fragment_atlas(test);
        glyph.color = test.tint;
        glyph.thickness = test.thickness;
        glyph.font_height = test.line_height;
        for (const GLint linear : {0, 1}) {
            glyph.linear = linear;
            Pixels still_pixels{};
            for (std::size_t mode = 0; mode < captured.size(); ++mode) {
                const bool wave = (mode & 1) != 0;
                const bool shadow = (mode & 2) != 0;
                glyph.wave = wave ? test.wave : 0.f;
                upload(gl, storage, output_buffer, glyphs);

                const GLuint native = captured[mode];
                gl.UseProgram(native);
                gl.UniformMatrix4fv(uniform(gl, native, "projection"), 1, GL_FALSE, identity.data());
                gl.UniformMatrix4fv(uniform(gl, native, "modelView"), 1, GL_FALSE, identity.data());
                gl.Uniform1i(uniform(gl, native, "baseInstance"), 1);
                gl.Uniform1i(uniform(gl, native, "text"), 0);
                if (wave) {
                    gl.Uniform4fv(uniform(gl, native, "waveBaseColor"), 1, test.wave_base.data());
                }
                const auto expected = draw_fragments(gl, vaos[0]);

                const auto label = std::string(fragment_labels[mode]) + " HUD case " + std::to_string(index) +
                                   " linear " + std::to_string(linear);
                if (!wave) {
                    still_pixels = expected;
                } else if (test.wave > 0.f && expected == still_pixels) {
                    throw std::runtime_error(label + " must exercise the wave modulation");
                }

                gl.UseProgram(restored);
                gl.UniformMatrix4fv(uniform(gl, restored, "projection"), 1, GL_FALSE, identity.data());
                gl.Uniform1f(uniform(gl, restored, "scale"), 1.f);
                gl.Uniform1i(uniform(gl, restored, "baseInstance"), 1);
                gl.Uniform1i(uniform(gl, restored, "atlas"), 0);
                gl.Uniform1i(uniform(gl, restored, "multichannel_atlas"), test.multichannel);
                gl.Uniform1i(uniform(gl, restored, "shadow"), shadow);
                gl.Uniform3fv(uniform(gl, restored, "wave_base_color"), 1, test.wave_base.data());
                for (const GLfloat cutoff : {-1.f, legacy_cutoff}) {
                    gl.Uniform1f(uniform(gl, restored, "minimum_alpha"), cutoff);
                    compare_pixels(expected, draw_fragments(gl, vaos[1]), label, cutoff);
                }
                for (const auto& pixel : expected) {
                    has_discard[mode] |= pixel[3] <= legacy_cutoff;
                    has_kept[mode] |= pixel[3] > legacy_cutoff;
                }
            }
        }
    }
    if (has_discard != std::array{true, true, true, true} || has_kept != std::array{true, true, true, true}) {
        throw std::runtime_error("HUD fragment cases must exercise both sides of the legacy alpha cutoff in every mode");
    }
}

void check_immediate_fragments(const Gl& gl, char* const* sources) {
    const auto vertex = source_file(sources[0]);
    const std::array captured{
        link_draw(gl, vertex.c_str(), source_file(sources[1]).c_str(), "Immediate plain"),
        link_draw(gl, vertex.c_str(), source_file(sources[2]).c_str(), "Immediate shadow"),
    };
    const GLuint restored = link_draw(gl, opendrip::hud_font_immediate_vertex, opendrip::hud_font_fragment,
                                      "Restored immediate HUD font");

    struct Vertex {
        Vec2 position, uv;
        Vec4 tint;
        Vec2 style;
        GLfloat wave;
    };
    std::array<GLuint, 2> vaos{}, buffers{};
    gl.GenVertexArrays(static_cast<GLsizei>(vaos.size()), vaos.data());
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    const auto attribute = [&](GLuint index, GLint count, std::size_t offset) {
        gl.VertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<const void*>(offset));
        gl.EnableVertexAttribArray(index);
    };
    for (const auto vao : vaos) {
        gl.BindVertexArray(vao);
        upload(gl, element_buffer, buffers[1], captured_indices);
        gl.BindBuffer(array_buffer, buffers[0]);
        attribute(0, 2, offsetof(Vertex, position));
    }
    gl.BindVertexArray(vaos[0]);
    attribute(1, 4, offsetof(Vertex, tint));
    attribute(2, 2, offsetof(Vertex, uv));
    gl.BindVertexArray(vaos[1]);
    attribute(1, 2, offsetof(Vertex, uv));
    attribute(2, 3, offsetof(Vertex, tint));
    attribute(3, 2, offsetof(Vertex, style));
    attribute(4, 1, offsetof(Vertex, wave));

    for (const auto& test : fragment_cases) {
        upload_fragment_atlas(test);
        for (const GLint linear : {0, 1}) {
            const Vec2 style{static_cast<GLfloat>(linear), test.thickness};
            const std::array vertices{
                Vertex{{1, -1}, {0.9375f, 0.0625f}, test.tint, style, 0},
                Vertex{{1, 1}, {0.9375f, 0.9375f}, test.tint, style, 0},
                Vertex{{-1, 1}, {0.0625f, 0.9375f}, test.tint, style, 0},
                Vertex{{-1, -1}, {0.0625f, 0.0625f}, test.tint, style, 0},
            };
            upload(gl, array_buffer, buffers[0], vertices);
            for (std::size_t mode = 0; mode < captured.size(); ++mode) {
                const GLuint native = captured[mode];
                gl.UseProgram(native);
                gl.UniformMatrix4fv(uniform(gl, native, "projection"), 1, GL_FALSE, identity.data());
                gl.UniformMatrix4fv(uniform(gl, native, "modelView"), 1, GL_FALSE, identity.data());
                gl.Uniform1i(uniform(gl, native, "text"), 0);
                gl.Uniform1i(uniform(gl, native, "linearFilter"), linear);
                gl.Uniform1f(uniform(gl, native, "thickness"), test.thickness);
                const auto expected = draw_fragments(gl, vaos[0]);

                gl.UseProgram(restored);
                gl.UniformMatrix4fv(uniform(gl, restored, "projection"), 1, GL_FALSE, identity.data());
                gl.Uniform1f(uniform(gl, restored, "scale"), 1.f);
                gl.Uniform2f(uniform(gl, restored, "translation"), 0.f, 0.f);
                gl.Uniform1f(uniform(gl, restored, "glyph_scale"), 1.f);
                gl.Uniform1i(uniform(gl, restored, "atlas"), 0);
                gl.Uniform1i(uniform(gl, restored, "multichannel_atlas"), test.multichannel);
                gl.Uniform1i(uniform(gl, restored, "shadow"), mode != 0);
                gl.Uniform1f(uniform(gl, restored, "minimum_alpha"), -1.f);
                const auto label = std::string(mode == 0 ? "Immediate plain" : "Immediate shadow") +
                                   " atlas width " + std::to_string(test.atlas_width) + " linear " +
                                   std::to_string(linear);
                compare_pixels(expected, draw_fragments(gl, vaos[1]), label, -1.f);
            }
        }
    }
}

void run(const Gl& gl, char** argv) {
    const GLuint original = link_compute(gl, source_file(argv[1]).c_str(), "Captured compute");
    const GLuint restored = link_compute(gl, opendrip::hud_glyph_compute, "Restored compute");
    constexpr std::array original_varyings{"gl_Position", "texCoord", "fragColor", "linearFiltering", "fragThickness",
                                           "fragWaveOffset", "lineHeight"};
    constexpr std::array restored_varyings{"gl_Position", "uv", "tint", "style", "wave", "line_height"};
    const auto vertex = source_file(argv[2]);
    const GLuint original_vertex = link_vertex(gl, vertex.c_str(), original_varyings, "Captured vertex");
    const GLuint restored_vertex = link_vertex(gl, opendrip::hud_glyph_vertex, restored_varyings, "Restored vertex");
    const auto font = font_file(argv[3]);
    const auto vaos = glyph_vertex_arrays(gl);
    std::array<GLuint, 4> buffers{};
    gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    upload(gl, storage, buffers[0], font.metrics);
    gl.BindBufferBase(storage, 0, buffers[0]);
    const auto seed = seed_output();
    for (const auto& test : cases) {
        const auto groups = std::max(1u, (test.count + group_size - 1) / group_size);
        // The captured shader runs every padded lane, even when the restored count is zero.
        std::vector<HudGlyphInput> input(groups * group_size);
        for (GLuint i = 0; i < groups * group_size; ++i) {
            input[i] = glyph_input(i);
        }
        upload(gl, storage, buffers[1], input);
        gl.BindBufferBase(storage, 1, buffers[1]);
        const std::vector<GlyphOutput> seeded(input.size() + 1, seed);
        const auto captured_output = dispatch(gl, original, buffers[2], font, test, groups, seeded, true);
        const auto restored_output = dispatch(gl, restored, buffers[3], font, test, groups, seeded, false);
        check_compute(test, font, input, captured_output, restored_output, seed);
        if (test.count == 65) {
            check_vertices(gl, original_vertex, restored_vertex, buffers[2], buffers[3], vaos, captured_output,
                           static_cast<GLsizei>(test.count));
        }
    }
    check_fragments(gl, vertex.c_str(), argv + 4, vaos, buffers[3]);
    check_immediate_fragments(gl, argv + 4 + fragment_labels.size());
    if (const auto error = glGetError(); error != GL_NO_ERROR) {
        throw std::runtime_error("OpenGL error " + std::to_string(error));
    }
}

}

int main(int argc, char** argv) {
    if (argc != 7 + static_cast<int>(fragment_labels.size())) {
        std::cerr << "Expected captured HUD compute, vertex and fragment sources, font metrics, and immediate sources\n";
        return 1;
    }
    WglSurface surface;
    GLint major = 0, minor = 0, vertex_blocks = 0;
    if (surface.open(width, height)) {
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
        glGetIntegerv(0x90d6, &vertex_blocks); // GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS
    }
    if (major < 4 || (major == 4 && minor < 3) || vertex_blocks == 0) {
        return 77;
    }
    try {
        run(Gl{}, argv);
        std::cout << cases.size() << " HUD glyph compute cases match, including guarded partial groups and 9999 glyphs.\n"
                     "HUD glyph indexed vertices match at three scales, including transparent glyphs.\n";
        std::cout << fragment_cases.size() * fragment_labels.size() * 2
                  << " HUD font pixel cases match across plain, wave, shadow, and shadow wave programs, "
                     "including legacy alpha cutoff.\n";
        std::cout << fragment_cases.size() * 4
                  << " immediate HUD font pixel cases match across plain and shadow programs.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
    return 0;
}
