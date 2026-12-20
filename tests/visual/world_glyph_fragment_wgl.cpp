#include "../shared/wgl_surface.hpp"
#include "../../src/render/visual/world_glyph_fragment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr GLsizei width = 32, height = 32;
constexpr GLenum framebuffer = 0x8d40;
constexpr GLenum color_attachment = 0x8ce0;
constexpr GLenum texture0 = 0x84c0;
using Vec2 = std::array<GLfloat, 2>;
using Rgba = std::array<GLfloat, 4>;
using Pixels = std::array<Rgba, width * height>;
constexpr Rgba clear_color{0.125f, 0.75f, 0.875f, 0.25f};

// Feed the same affine UVs to both fragments. The captured fragment takes atlas parameters
// as varyings that its original vertex shader computed from the texture dimensions.
constexpr char fixture_vertex[] = R"glsl(#version 330 core
uniform sampler2D fixture_atlas;
uniform vec2 origin, u_gradient, v_gradient;
uniform vec4 fixture_color;
uniform float fixture_thickness, fixture_shadow, fixture_glint;
uniform int fixture_linear;
out vec2 texCoord;
out vec4 fragColor;
out vec2 unitRange, shadowOffset;
out float pxRange, fragThickness;
flat out int linearFiltering;
out vec2 uv;
out vec2 vertexCoord;
out vec4 rgba;
flat out float shadow_enabled, thickness;
flat out int linear_filtering;
#ifdef CAPTURED_EQUIPMENT
out float glint;
#else
flat out float glint;
#endif
void main() {
    const vec2 triangle[3] = vec2[3](vec2(0.0, 0.0), vec2(2.0, 0.0), vec2(0.0, 2.0));
    vec2 point = triangle[gl_VertexID];
    gl_Position = vec4(point * 2.0 - 1.0, 0.0, 1.0);
    uv = texCoord = origin + vec2(dot(u_gradient, point), dot(v_gradient, point));
    // Unit icon coordinate, independent of the atlas rectangle.
    vertexCoord = point;
    rgba = fragColor = fixture_color;
    thickness = fragThickness = fixture_thickness;
    linear_filtering = linearFiltering = fixture_linear;
    glint = fixture_glint;
    shadow_enabled = fixture_shadow;
    vec2 atlas_size = vec2(textureSize(fixture_atlas, 0));
    unitRange = vec2(26.0) / atlas_size;
    shadowOffset = vec2(-7.5) / atlas_size;
    pxRange = 64.0 / atlas_size.x;
}
)glsl";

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
    LOAD_GL(GLuint, CreateShader, GLenum)
    LOAD_GL(GLuint, CreateProgram, void)
    LOAD_GL(void, ShaderSource, GLuint, GLsizei, const char* const*, const GLint*)
    LOAD_GL(void, CompileShader, GLuint)
    LOAD_GL(void, AttachShader, GLuint, GLuint)
    LOAD_GL(void, DeleteShader, GLuint)
    LOAD_GL(void, LinkProgram, GLuint)
    LOAD_GL(void, GetProgramiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei*, char*)
    LOAD_GL(void, UseProgram, GLuint)
    LOAD_GL(GLint, GetUniformLocation, GLuint, const char*)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform2fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, Uniform4fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, ActiveTexture, GLenum)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, GenFramebuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)
    LOAD_GL(GLenum, CheckFramebufferStatus, GLenum)
#undef LOAD_GL
};

std::string source_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(std::string("Cannot open shader source ") + path);
    }
    return {std::istreambuf_iterator<char>{file}, {}};
}

GLuint link(const Gl& gl, const char* source, const char* label, bool captured_equipment = false) {
    const GLuint program = gl.CreateProgram();
    const auto attach = [&](GLenum stage, const char* code) {
        const GLuint shader = gl.CreateShader(stage);
        gl.ShaderSource(shader, 1, &code, nullptr);
        gl.CompileShader(shader);
        gl.AttachShader(program, shader);
        gl.DeleteShader(shader);
    };
    std::string vertex(fixture_vertex);
    if (captured_equipment) {
        vertex.insert(vertex.find('\n') + 1, "#define CAPTURED_EQUIPMENT\n");
    }
    attach(0x8b31, vertex.c_str()); // GL_VERTEX_SHADER
    attach(0x8b30, source); // GL_FRAGMENT_SHADER
    gl.LinkProgram(program);
    GLint linked = GL_FALSE;
    gl.GetProgramiv(program, 0x8b82, &linked); // GL_LINK_STATUS
    if (linked == GL_FALSE) {
        std::array<char, 4096> log{};
        gl.GetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        throw std::runtime_error(std::string(label) + " shader failed to link\n" + log.data());
    }
    return program;
}

struct Quad {
    Vec2 origin, u_gradient, v_gradient;
    Rgba color;
};

struct Case {
    GLsizei atlas_width, atlas_height;
    Quad quad;
    GLfloat thickness;
};

// Binary-exact UVs for these atlas sizes avoid rounding ties in the driver's texture filter.
constexpr std::array cases{
    Case{32, 16, {{0.125f, 0.0625f}, {0.8125f, 0.f}, {0.f, 0.875f}, {0.9f, 0.2f, 0.4f, 1.f}}, 0.f},
    Case{64, 128, {{0.3125f, 0.125f}, {0.3125f, -0.125f}, {0.25f, 0.375f}, {0.1f, 0.8f, 0.3f, 0.04f}}, -0.11f},
    Case{64, 32, {{0.125f, 0.9375f}, {0.5f, 0.25f}, {0.f, -0.8125f}, {0.25f, 0.3f, 0.94f, 0.625f}}, 0.13f},
    Case{1024, 512, {{0.125f, 0.0625f}, {0.75f, 0.0625f}, {-0.0625f, 0.875f}, {1.f, 0.75f, 0.15f, 0.25f}}, 0.03f},
};

struct EquipmentCase {
    const char* label;
    GLfloat glint, time1, time2, alpha;
    bool atlas_available = true;
};

constexpr std::array equipment_cases{
    EquipmentCase{"Unenchanted", 0.f, 0.015625f, 0.28125f, 0.625f},
    EquipmentCase{"Enchanted", 1.f, 0.015625f, 0.28125f, 0.625f},
    EquipmentCase{"Other phases", 0.375f, 0.09375f, 0.71875f, 0.625f},
    EquipmentCase{"Clamped glint", 1.f, 0.9375f, -0.046875f, 0.625f},
    EquipmentCase{"At cutoff", 1.f, 0.015625f, 0.28125f, 0.1f},
    EquipmentCase{"Below cutoff", 0.f, 0.015625f, 0.28125f, 0.05f},
    EquipmentCase{"Above cutoff", 1.f, 0.015625f, 0.28125f, 0.1001f},
    EquipmentCase{"Unavailable glint atlas", 1.f, 0.015625f, 0.28125f, 0.625f, false},
};

void upload_atlas(const Case& test) {
    std::vector<std::array<GLubyte, 4>> texels;
    texels.reserve(static_cast<std::size_t>(test.atlas_width) * test.atlas_height);
    for (int y = 0; y < test.atlas_height; ++y) {
        for (int x = 0; x < test.atlas_width; ++x) {
            const int distance = (9 * x + 13 * y) % 256;
            std::array channels{std::clamp(distance - 69, 0, 255), distance, std::clamp(distance + 83, 0, 255)};
            std::rotate(channels.begin(), channels.begin() + (x / 4 + y / 7) % 3, channels.end());
            texels.push_back({static_cast<GLubyte>(channels[0]), static_cast<GLubyte>(channels[1]),
                              static_cast<GLubyte>(channels[2]), static_cast<GLubyte>((19 * x + 23 * y) % 256)});
        }
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, test.atlas_width, test.atlas_height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 texels.data());
}

void upload_glint_atlas() {
    constexpr GLsizei size = 32;
    std::array<std::array<GLubyte, 4>, size * size> texels{};
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            texels[y * size + x] = {static_cast<GLubyte>(37 + (11 * x + 19 * y) % 219),
                                    static_cast<GLubyte>(59 + (21 * x + 5 * y) % 197),
                                    static_cast<GLubyte>(81 + (7 * x + 23 * y) % 175),
                                    static_cast<GLubyte>((19 * x + 3 * y) % 256)};
        }
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
}

GLint uniform(const Gl& gl, GLuint program, const char* name) {
    const GLint result = gl.GetUniformLocation(program, name);
    if (result < 0) {
        throw std::runtime_error(std::string("Missing active shader uniform ") + name);
    }
    return result;
}

void submit_quad(const Gl& gl, GLuint program, const Quad& quad) {
    gl.Uniform2fv(uniform(gl, program, "origin"), 1, quad.origin.data());
    gl.Uniform2fv(uniform(gl, program, "u_gradient"), 1, quad.u_gradient.data());
    gl.Uniform2fv(uniform(gl, program, "v_gradient"), 1, quad.v_gradient.data());
    gl.Uniform4fv(uniform(gl, program, "fixture_color"), 1, quad.color.data());
}

Pixels render() {
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    Pixels pixels{};
    glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, pixels.data());
    if (const auto error = glGetError(); error != GL_NO_ERROR) {
        throw std::runtime_error("OpenGL error " + std::to_string(error));
    }
    return pixels;
}

Pixels draw_text(const Gl& gl, GLuint program, const Case& test, GLint linear, bool shadow, bool restored,
                 GLfloat alpha_minimum = -1.f) {
    gl.UseProgram(program);
    submit_quad(gl, program, test.quad);
    gl.Uniform1i(uniform(gl, program, restored ? "atlas" : "text"), 0);
    gl.Uniform1f(uniform(gl, program, "fixture_thickness"), test.thickness);
    gl.Uniform1i(uniform(gl, program, "fixture_linear"), linear);
    if (restored) {
        gl.Uniform1i(uniform(gl, program, "textured"), 1);
        gl.Uniform1f(uniform(gl, program, "fixture_shadow"), shadow ? 1.f : 0.f);
        gl.Uniform1f(uniform(gl, program, "fixture_glint"), -1.f);
        gl.Uniform1f(uniform(gl, program, "alpha_minimum"), alpha_minimum);
    } else {
        gl.Uniform1i(uniform(gl, program, "fixture_atlas"), 0);
    }
    return render();
}

Pixels draw_equipment(const Gl& gl, GLuint program, const EquipmentCase& test, const Quad& quad, bool restored) {
    gl.UseProgram(program);
    submit_quad(gl, program, quad);
    gl.Uniform1i(uniform(gl, program, restored ? "atlas" : "text"), 0);
    gl.Uniform1i(uniform(gl, program, restored ? "glint_atlas" : "glintTexture"), 1);
    gl.Uniform1f(uniform(gl, program, restored ? "glint_time1" : "time1"), test.time1);
    gl.Uniform1f(uniform(gl, program, restored ? "glint_time2" : "time2"), test.time2);
    gl.Uniform1f(uniform(gl, program, "fixture_glint"), restored || test.atlas_available ? test.glint : 0.f);
    if (restored) {
        gl.Uniform1i(uniform(gl, program, "textured"), 1);
        gl.Uniform1i(uniform(gl, program, "use_glint_atlas"), test.atlas_available ? 1 : 0);
        gl.Uniform1f(uniform(gl, program, "alpha_minimum"), -1.f);
    }
    return render();
}

void compare(const Pixels& expected, const Pixels& actual, const std::string& label, GLfloat alpha_minimum = -1.f) {
    for (std::size_t pixel = 0; pixel < expected.size(); ++pixel) {
        const auto& reference = expected[pixel][3] <= alpha_minimum ? clear_color : expected[pixel];
        for (std::size_t channel = 0; channel < reference.size(); ++channel) {
            constexpr float tolerance = 2e-5f;
            if (!(std::abs(actual[pixel][channel] - reference[channel]) <= tolerance)) {
                std::cerr << label << " cutoff " << alpha_minimum << " pixel (" << pixel % width << ", " << pixel / width
                          << ") channel " << channel << " was " << actual[pixel][channel]
                          << ", expected " << reference[channel] << '\n';
                throw std::runtime_error("World glyph fragment pixel mismatch");
            }
        }
    }
}

void bind_linear_atlas(GLuint texture) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812f); // GL_CLAMP_TO_EDGE
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812f);
}

void run(const Gl& gl, char** argv) {
    const std::array captured{
        link(gl, source_file(argv[1]).c_str(), "Captured plain"),
        link(gl, source_file(argv[2]).c_str(), "Captured shadow"),
    };
    const GLuint captured_equipment = link(gl, source_file(argv[3]).c_str(), "Captured equipment", true);
    const std::array captured_immediate{
        link(gl, source_file(argv[4]).c_str(), "Captured immediate plain"),
        link(gl, source_file(argv[5]).c_str(), "Captured immediate shadow"),
    };
    const GLuint restored = link(gl, opendrip::world_glyph_fragment, "Restored world glyph");
    GLuint vao = 0, target = 0;
    std::array<GLuint, 3> textures{};
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    glGenTextures(static_cast<GLsizei>(textures.size()), textures.data());
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, 0x8814, width, height, 0, GL_RGBA, GL_FLOAT, nullptr); // GL_RGBA32F
    gl.GenFramebuffers(1, &target);
    gl.BindFramebuffer(framebuffer, target);
    gl.FramebufferTexture2D(framebuffer, color_attachment, GL_TEXTURE_2D, textures[0], 0);
    glDrawBuffer(color_attachment);
    glReadBuffer(color_attachment);
    if (gl.CheckFramebufferStatus(framebuffer) != 0x8cd5) { // GL_FRAMEBUFFER_COMPLETE
        throw std::runtime_error("World text framebuffer is incomplete");
    }
    glViewport(0, 0, width, height);
    glDisable(GL_DITHER);
    glClearColor(clear_color[0], clear_color[1], clear_color[2], clear_color[3]);
    bind_linear_atlas(textures[1]);

    constexpr GLfloat legacy_cutoff = 0.1f;
    std::array<bool, 2> has_discard{}, has_kept{};
    std::array<bool, 2> immediate_has_faint_pixels{};
    for (std::size_t index = 0; index < cases.size(); ++index) {
        const auto& test = cases[index];
        upload_atlas(test);
        auto immediate = test;
        immediate.thickness = 0.15f;
        for (std::size_t style = 0; style < captured.size(); ++style) {
            const bool shadow = style == 1;
            for (const GLint linear : {0, 1}) {
                const auto label = std::string(shadow ? "Shadow" : "Plain") + " case " + std::to_string(index) +
                                   " linear " + std::to_string(linear);
                const auto expected = draw_text(gl, captured[style], test, linear, shadow, false);
                compare(expected, draw_text(gl, restored, test, linear, shadow, true), label);
                compare(expected, draw_text(gl, restored, test, linear, shadow, true, legacy_cutoff), label, legacy_cutoff);
                for (const auto& pixel : expected) {
                    has_discard[style] |= pixel[3] <= legacy_cutoff;
                    has_kept[style] |= pixel[3] > legacy_cutoff;
                }
            }
            const auto expected = draw_text(gl, captured_immediate[style], immediate, 1, shadow, false);
            compare(expected, draw_text(gl, restored, immediate, 1, shadow, true),
                    "Immediate case " + std::to_string(index) + " style " + std::to_string(style));
            immediate_has_faint_pixels[style] |= std::any_of(expected.begin(), expected.end(), [](const auto& pixel) {
                return pixel[3] > 0.f && pixel[3] <= legacy_cutoff;
            });
        }
    }
    if (has_discard != std::array{true, true} || has_kept != std::array{true, true}) {
        throw std::runtime_error("World text cases must exercise both sides of the alpha cutoff for each style");
    }
    if (immediate_has_faint_pixels != std::array{true, true}) {
        throw std::runtime_error("Immediate text cases must retain faint pixels for both styles");
    }

    // The restored icon supplies its base color directly. White texels leave the captured color unchanged.
    constexpr std::array<GLubyte, 4> white{255, 255, 255, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white.data());
    gl.ActiveTexture(texture0 + 1);
    bind_linear_atlas(textures[2]);
    upload_glint_atlas();
    gl.ActiveTexture(texture0);
    constexpr std::array equipment_quads{
        Quad{{0.03125f, 0.0625f}, {0.75f, 0.0625f}, {0.125f, 0.75f}, {0.25f, 0.3125f, 0.5f, 1.f}},
        // Move and resize the atlas rectangle; the icon's unit coordinate and
        // glint must stay fixed because only the base sample uses this quad.
        Quad{{0.21875f, 0.125f}, {0.5f, 0.25f}, {0.25f, 0.5f}, {0.7f, 0.4f, 0.2f, 1.f}},
    };
    for (const auto& test : equipment_cases) {
        for (const auto& quad : equipment_quads) {
            const auto expected = draw_equipment(gl, captured_equipment, test, quad, false);
            compare(expected, draw_equipment(gl, restored, test, quad, true), test.label);
        }
    }
}

}

int main(int argc, char** argv) {
    if (argc != 6) {
        std::cerr << "Expected captured world and immediate text plus equipment fragment shader sources\n";
        return 1;
    }
    WglSurface surface;
    GLint major = 0, minor = 0;
    if (surface.open(width, height)) {
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
    }
    if (major < 3 || (major == 3 && minor < 3)) {
        return 77;
    }
    try {
        run(Gl{}, argv);
        std::cout << cases.size() * 4 << " plain and shadow world text fragment cases match, including legacy alpha cutoff.\n";
        std::cout << cases.size() * 2 << " immediate text fragment cases match, including faint edge pixels.\n";
        std::cout << equipment_cases.size() << " equipment fragment cases match, including animated glint and alpha cutoff.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
    return 0;
}
