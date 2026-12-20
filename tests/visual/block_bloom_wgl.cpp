// Called only by item_esp_shaders_sample.py. Draw the captured shaders on
// independent targets, then compare the same scene with the client renderer.
#include "gl_blur_work_dispatch.hpp"
#undef wglGetProcAddress
#undef glClear
#undef glDrawElements
#undef glBindTexture
#undef glTexImage2D

#include "../shared/wgl_surface.hpp"
#include "../../src/modules/visual/block_esp_mesh.hpp"
#include "../../src/modules/visual/fireballs_warning.hpp"
#include "../../src/render/gl_blur_work.hpp"
#include "../../src/render/world_box_gl.hpp"
#include "../../src/render/world_depth_gl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Size = std::array<int, 2>;
using Matrix = std::array<float, 16>;
using Pixels = std::vector<GLubyte>;
constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr GLenum texture0 = 0x84c0, framebuffer = 0x8d40, color_attachment = 0x8ce0;
constexpr GLenum vertices = 0x8892, indices = 0x8893, static_draw = 0x88e4;
constexpr GLint clamp_to_edge = 0x812f, rgba16f = 0x881a;
enum Target { screen = -1, source, sharp, halo, ping, pong, target_count };

template<class Function>
Function get_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    const auto value = reinterpret_cast<std::intptr_t>(address);
    if (value >= -1 && value <= 3) throw std::runtime_error(std::string("Missing GL function ") + name);
    Function result;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}

struct Gl {
#define LOAD_GL(ret, name, ...) \
    using name##Fn = ret (APIENTRY*)(__VA_ARGS__); \
    name##Fn name = get_proc<name##Fn>("gl" #name);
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
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)
    LOAD_GL(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)
    LOAD_GL(void, ActiveTexture, GLenum)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, VertexAttrib3fv, GLuint, const GLfloat*)
    LOAD_GL(void, VertexAttrib4fv, GLuint, const GLfloat*)
    LOAD_GL(void, GenFramebuffers, GLsizei, GLuint*)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)
    LOAD_GL(GLenum, CheckFramebufferStatus, GLenum)
#undef LOAD_GL
};

std::string read_file(const std::string& name) {
    std::ifstream file(name, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read " + name);
    return {std::istreambuf_iterator<char>(file), {}};
}

GLuint link(const Gl& gl, const std::string& name) {
    const GLuint program = gl.CreateProgram();
    for (const bool vertex : {true, false}) {
        const auto code = read_file(name + (vertex ? ".vert" : ".frag"));
        const char* text = code.c_str();
        const GLuint shader = gl.CreateShader(vertex ? 0x8b31 : 0x8b30);
        gl.ShaderSource(shader, 1, &text, nullptr);
        gl.CompileShader(shader);
        gl.AttachShader(program, shader);
        gl.DeleteShader(shader);
    }
    gl.LinkProgram(program);
    GLint linked = GL_FALSE;
    gl.GetProgramiv(program, 0x8b82, &linked);
    if (!linked) {
        char log[4096]{};
        gl.GetProgramInfoLog(program, sizeof(log), nullptr, log);
        throw std::runtime_error(name + " shader failed to link\n" + log);
    }
    return program;
}

// All objects belong to the test's private WGL context, destroyed after each profile.
class Reference {
    Gl gl;
    const GLuint block = link(gl, "block"), outline = link(gl, "outline");
    const GLuint blur = link(gl, "blur"), post = link(gl, "post");
    GLuint cube{}, quad{}, texture[target_count]{}, fbo[target_count]{}, program{};
    Size full{}, reduced{};

    void use(GLuint id) {
        program = id;
        gl.UseProgram(id);
    }

    GLint uniform(const char* name) const {
        const auto location = gl.GetUniformLocation(program, name);
        if (location < 0) throw std::runtime_error(std::string("Missing uniform ") + name);
        return location;
    }

    void matrix(const char* name, const Matrix& value) const {
        gl.UniformMatrix4fv(uniform(name), 1, GL_FALSE, value.data());
    }

    void bind(Target input, int unit = 0) const {
        gl.ActiveTexture(texture0 + unit);
        glBindTexture(GL_TEXTURE_2D, texture[input]);
        gl.Uniform1i(uniform(unit ? "post" : "scene"), unit);
    }

public:
    Reference() {
        const auto data = read_file("cube.bin");
        constexpr std::size_t vertex_bytes = 24 * 16, index_bytes = 36 * 2;
        if (data.size() != vertex_bytes + index_bytes) throw std::runtime_error("Invalid cube data");
        GLuint buffers[3]{};
        gl.GenBuffers(3, buffers);
        gl.GenVertexArrays(1, &cube);
        gl.BindVertexArray(cube);
        gl.BindBuffer(vertices, buffers[0]);
        gl.BufferData(vertices, vertex_bytes, data.data(), static_draw);
        gl.BindBuffer(indices, buffers[1]);
        gl.BufferData(indices, index_bytes, data.data() + vertex_bytes, static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 16, nullptr);

        constexpr float strip[]{-1, 1, 0, 0, 1, 1, 1, 0, -1, -1, 0, 1, 1, -1, 1, 1};
        gl.GenVertexArrays(1, &quad);
        gl.BindVertexArray(quad);
        gl.BindBuffer(vertices, buffers[2]);
        gl.BufferData(vertices, sizeof(strip), strip, static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, nullptr);
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, reinterpret_cast<const void*>(8));
        gl.BindVertexArray(0);
        gl.BindBuffer(vertices, 0);
        gl.GenFramebuffers(target_count, fbo);
        glGenTextures(target_count, texture);
    }

    void resize(Size size) {
        full = size;
        reduced = {size[0] * 3 / 4, size[1] * 3 / 4};
        gl.ActiveTexture(texture0);
        for (int n = 0; n < target_count; ++n) {
            const auto [w, h] = n < ping ? full : reduced;
            glBindTexture(GL_TEXTURE_2D, texture[n]);
            for (const auto key : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) {
                glTexParameteri(GL_TEXTURE_2D, key, n < ping ? GL_NEAREST : GL_LINEAR);
            }
            for (const auto key : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) {
                glTexParameteri(GL_TEXTURE_2D, key, clamp_to_edge);
            }
            glTexImage2D(GL_TEXTURE_2D, 0, n == source ? GL_RGBA8 : rgba16f, w, h, 0, GL_RGBA,
                         n == source ? GL_UNSIGNED_BYTE : GL_FLOAT, nullptr);
            gl.BindFramebuffer(framebuffer, fbo[n]);
            gl.FramebufferTexture2D(framebuffer, color_attachment, GL_TEXTURE_2D, texture[n], 0);
            if (gl.CheckFramebufferStatus(framebuffer) != 0x8cd5) throw std::runtime_error("Incomplete target");
        }
        gl.BindFramebuffer(framebuffer, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void clear(Target target) const {
        gl.BindFramebuffer(framebuffer, target == screen ? 0 : fbo[target]);
        const auto [w, h] = target < ping ? full : reduced;
        glViewport(0, 0, w, h);
        if (target == screen) glClearColor(0.04f, 0.06f, 0.10f, 1.f);
        else glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    void draw(const opendrip::BlockHighlightMesh& mesh, const Matrix& projection, const Matrix& model,
              const opendrip::BlockHighlightDrawSettings& settings, float strength,
              const std::array<float, 2>& logical) {
        // These scenes are disjoint, with no occluders or cave exclusions.
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glFrontFace(GL_CCW);
        glCullFace(GL_BACK);
        clear(source);
        use(block);
        matrix("modelView", model);
        matrix("projection", projection);
        gl.Uniform1f(uniform("alpha"), settings.box_mode ? 1.f : 0.5f);
        gl.BindVertexArray(cube);
        for (const auto& instance : mesh.ordinary) {
            gl.VertexAttrib3fv(2, instance.center.data());
            gl.VertexAttrib4fv(3, instance.rgba.data());
            gl.VertexAttrib3fv(4, instance.extent.data());
            glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr);
        }

        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        gl.BindVertexArray(quad);
        use(outline);
        auto flip = identity;
        flip[5] = -1;
        matrix("projection", flip);
        matrix("modelView", identity);
        bind(source);
        gl.Uniform2f(uniform("resolution"), logical[0], logical[1]);
        gl.Uniform1f(uniform("outlineWidth"), settings.outline_width);
        gl.Uniform1f(uniform("alpha"), 0.25f);
        gl.Uniform1f(uniform("alphaScale"), 1.f);
        gl.Uniform1i(uniform("outlineOnly"), settings.box_mode);
        clear(settings.effect_mode ? screen : sharp);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (!settings.effect_mode) {
            clear(halo);
            gl.Uniform1f(uniform("alpha"), 1.f);
            gl.Uniform1f(uniform("alphaScale"), 0.5f);
            gl.Uniform1i(uniform("outlineOnly"), 1);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

            // The two-iteration world filter visits 0,1 on the way down and 1,0 on the way up.
            glDisable(GL_BLEND);
            use(blur);
            gl.Uniform1f(uniform("scale"), 1.f);
            Target input = halo;
            for (int i = 0; i < 4; ++i) {
                const auto output = i % 2 ? pong : ping;
                clear(output);
                bind(input);
                gl.Uniform1i(uniform("horizontal"), i < 2);
                gl.Uniform1f(uniform("iteration"), i == 1 || i == 2 ? 1.f : 0.f);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                input = output;
            }
            clear(screen);
            glEnable(GL_BLEND);
            use(post);
            gl.Uniform4f(uniform("colorBlend"), strength, strength, strength, strength);
            bind(sharp);
            bind(input, 1);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        gl.ActiveTexture(texture0);
        gl.BindVertexArray(0);
        use(0);
        glDisable(GL_BLEND);
    }

    Pixels read() const {
        Pixels pixels(static_cast<std::size_t>(full[0]) * full[1] * 4);
        glReadBuffer(GL_BACK);
        glReadPixels(0, 0, full[0], full[1], GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        if (const auto error = glGetError()) throw std::runtime_error("GL error " + std::to_string(error));
        return pixels;
    }
};

struct Comparison {
    Reference reference;
    opendrip::GlBlurWork work;
    opendrip::WorldBoxGl world{work};
    std::uint64_t frames{}, channels{}, different{};
    int maximum{};

    void compare(Size size, const opendrip::BlockHighlightDrawSettings& settings, float strength) {
        Matrix projection = identity;
        projection[0] = 0.82f * static_cast<float>(size[1]) / static_cast<float>(size[0]);
        projection[5] = 0.82f;
        projection[10] = 0.38f;
        constexpr float a = -0.47f, b = 0.32f;
        const Matrix model{
            std::cos(a), std::sin(b) * std::sin(a), -std::cos(b) * std::sin(a), 0,
            0, std::cos(b), std::sin(b), 0,
            std::sin(a), -std::sin(b) * std::cos(a), std::cos(b) * std::cos(a), 0,
            0, 0, 0, 1,
        };
        opendrip::FireballWarningCamera camera{};
        std::copy(projection.begin(), projection.end(), camera.projection.begin());
        std::copy(model.begin(), model.end(), camera.model_view.begin());
        const std::array<float, 2> logical{static_cast<float>(size[0]) * 0.5f, static_cast<float>(size[1]) * 0.5f};
        const float divisor = settings.effect_mode ? 1.5f : 2.f;
        opendrip::BlockHighlightMesh mesh;
        mesh.ordinary.push_back({{0.f, 0.04f, 0.f}, {0.2f / divisor, 0.9f / divisor, 1.f / divisor, 1.f},
                                 {0.87f, 0.75f, 0.93f}, 0.f});
        if (size[0] == 256) {
            mesh.ordinary[0].center = {-0.8f, 0.16f, 0.f};
            mesh.ordinary.push_back({{0.84f, -0.18f, 0.f}, {1.f / divisor, 0.3f / divisor, 0.42f / divisor, 1.f},
                                     {1.f, 0.5625f, 1.f}, 0.f});
        }

        reference.draw(mesh, projection, model, settings, strength, logical);
        const auto expected = reference.read();
        reference.clear(screen);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        glClearDepth(1);
        glClear(GL_DEPTH_BUFFER_BIT);
        {
            opendrip::WorldRenderScope frame(work, size, 0u);
            opendrip::WorldDepthRestore depth;
            std::optional<opendrip::PolygonOffsetRestore> offset;
            world.begin_frame(size);
            if (!world.draw_block_highlights(mesh, ++frames, camera, settings, size, logical, offset) ||
                world.present(strength, size) != (settings.effect_mode == 0)) {
                throw std::runtime_error("Block highlight pass failed");
            }
        }
        const auto actual = reference.read();
        int worst = 0;
        bool visible = false;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            if (i % 4 != 3 && expected[i] > 32) visible = true;
            const auto delta = std::abs(int(actual[i]) - int(expected[i]));
            worst = std::max(worst, delta);
            different += delta != 0;
        }
        channels += expected.size();
        maximum = std::max(maximum, worst);
        if (!visible || worst > 2) {
            std::cerr << size[0] << 'x' << size[1] << " style=" << settings.box_mode
                      << " mode=" << settings.effect_mode << " width=" << settings.outline_width
                      << " bloom=" << strength << " max=" << worst << '\n';
            throw std::runtime_error(visible ? "Block RGBA mismatch" : "Empty reference frame");
        }
    }
};

} // namespace

int compare_block_bloom(const char* selection, const char* profile) try {
    const int version = std::stoi(selection);
    const bool core = std::strcmp(profile, "core") == 0;
    if ((version != 15 && version != 54) || (!core && std::strcmp(profile, "compat") != 0)) return 2;
    WglSurface surface;
    if (!surface.open(256, 288, 24, core)) return 77;
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821b, &major);
    glGetIntegerv(0x821c, &minor);
    if (major < 3 || (major == 3 && minor < 3)) return 77;
    Comparison test;
    for (auto size : {Size{64, 64}, Size{176, 288}, Size{256, 160}, Size{231, 157}}) {
        test.reference.resize(size);
        for (int style : {0, 1}) {
            for (float width : {0.5f, 0.75f, 1.f, 1.25f, 2.f}) {
                test.compare(size, {version, 0, style, 1, width}, 0.5f);
                for (float strength : {0.f, 0.375f, 0.5f, 1.f}) {
                    test.compare(size, {version, 0, style, 0, width}, strength);
                }
            }
        }
    }
    if (!test.world.stop() || !test.work.stop()) throw std::runtime_error("Block renderer cleanup failed");
    std::cout << "Block bloom " << version << ' ' << profile << " GL " << glGetString(GL_VERSION)
              << " frames=" << test.frames << " channels=" << test.channels
              << " different=" << test.different << " max=" << test.maximum << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
