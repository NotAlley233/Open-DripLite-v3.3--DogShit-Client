#include "world_box_gl.hpp"

#include "gl_blur_work.hpp"
#include "gl_dual_filter.hpp"
#include "gl_screen_strip.hpp"
#include "visual/player_esp_skeleton_gpu.hpp"
#include "../modules/visual/name_tags_background.hpp"
#include "world_depth_gl.hpp"
#include "world_frustum.hpp"
#include "../modules/visual/block_esp_mesh.hpp"
#include "../modules/visual/fireballs_warning.hpp"
#include "../modules/visual/tracers.hpp"
#include "../modules/visual/outlines.hpp"
#include "../modules/visual/player_esp_skeleton.hpp"
#include "../modules/visual/player_esp_boxes.hpp"
#include "../modules/movement/fake_lag.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>
#include <utility>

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
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLenum draw_framebuffer = 0x8ca9;
constexpr GLenum draw_framebuffer_binding = 0x8ca6;
constexpr GLenum read_framebuffer = 0x8ca8;
constexpr GLenum read_framebuffer_binding = 0x8caa;
constexpr GLenum depth_buffer = 0x1801;
constexpr GLenum depth_component24 = 0x81A6;
constexpr GLenum polygon_offset_fill = 0x8037;
constexpr GLenum polygon_offset_factor = 0x8038;
constexpr GLenum polygon_offset_units = 0x2a00;
constexpr GLfloat box_offset_units = 1100000.0f;
constexpr GLenum active_texture = 0x84e0;
constexpr GLenum texture0 = 0x84c0;
constexpr GLenum sampler_binding = 0x8919;
constexpr GLenum blend_source_rgb = 0x80c9;
constexpr GLenum blend_destination_rgb = 0x80c8;
constexpr GLenum blend_source_alpha = 0x80cb;
constexpr GLenum blend_destination_alpha = 0x80ca;
constexpr GLenum context_profile_mask = 0x9126;
constexpr GLint compatibility_profile_bit = 0x00000002;
constexpr GLuint source_unit = 4;
constexpr GLuint blur_unit = 5;

constexpr char cube_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec3 position;
uniform mat4 projection, model_view;
uniform float cube_offset;
void main() {
    vec4 eye = model_view * vec4(position + vec3(cube_offset), 1.0);
    gl_Position = projection * eye;
}
)glsl";

constexpr char cube_fragment[] = R"glsl(#version 330 core
uniform vec4 tint;
out vec4 color;
void main() {
    color = tint;
}
)glsl";

constexpr char tracer_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec3 position;
uniform mat4 projection, model_view;
void main() {
    vec4 eye = model_view * vec4(position, 1.0);
    gl_Position = projection * eye;
}
)glsl";

constexpr char block_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec3 vertex;
layout(location = 2) in vec3 center;
layout(location = 3) in vec4 tint;
layout(location = 4) in vec3 extent;
uniform mat4 projection, model_view;
uniform vec4 frustum[6];
uniform vec3 camera_position;
uniform bool hide_nearby;
uniform float alpha;
out vec4 box_color;
void main() {
    vec4 anchor = vec4(center, 1.0);
    bool rejected = hide_nearby && length(center - camera_position) < 10.0;
    for (int plane = 0; plane < 6; ++plane) {
        rejected = rejected || dot(frustum[plane], anchor) <= -2.0;
    }
    if (rejected) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    // Keep the local offsets out of the world-space center's float rounding.
    mat4 clip_from_world = projection * model_view;
    mat4 clip_from_block = mat4(clip_from_world[0] * extent.x, clip_from_world[1] * extent.y,
                                clip_from_world[2] * extent.z, clip_from_world * anchor);
    gl_Position = clip_from_block * vec4(vertex, 1.0);
    box_color = vec4(tint.rgb, alpha);
}
)glsl";

constexpr char block_fragment[] = R"glsl(#version 330 core
in vec4 box_color;
out vec4 color;
void main() { color = box_color; }
)glsl";

constexpr char copy_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D scene;
out vec4 color;
void main() { color = texture(scene, mask_uv); }
)glsl";

constexpr char outline_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D scene;
uniform vec2 resolution;
uniform float alpha, alpha_scale, outline_width;
uniform bool outline_only;
out vec4 color;
void main() {
    vec4 center = texture(scene, mask_uv);
    center.a *= alpha;
    vec4 edge_color = center * 2.0;
    float step_size = (1.0 / min(resolution.x, resolution.y)) * outline_width;
    float difference = 0.0;
    if (step_size > 0.0) {
        for (int x = -1; x <= 1; ++x) {
            for (int y = -1; y <= 1; ++y) {
                vec3 neighbor = texture(scene, mask_uv + vec2(x, y) * step_size).rgb;
                vec3 delta = 2.0 * neighbor - edge_color.rgb;
                difference = max(difference, dot(delta, delta));
            }
        }
    }
    if (outline_only && difference < 0.1) {
        color = center * (smoothstep(0.0, 1.0, difference) * alpha_scale);
    } else {
        color = mix(center, edge_color, smoothstep(0.1, 0.3, difference) * alpha_scale);
    }
}
)glsl";

constexpr char post_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D scene, blurred;
uniform float strength;
out vec4 color;
void main() {
    vec4 sharp = texture(scene, mask_uv);
    vec4 soft = texture(blurred, mask_uv);
    vec3 combined = sharp.rgb + soft.rgb * strength;
    float light = dot(combined, vec3(0.2126, 0.7152, 0.0722));
    vec3 saturated = mix(vec3(light), combined, 1.33);
    color = vec4(pow(max(saturated, vec3(0.0)), vec3(1.0 / 2.2)), max(sharp.a, soft.a));
}
)glsl";

constexpr char world_outline_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D scene;
uniform vec2 resolution;
uniform float outline_width;
out vec4 color;
void main() {
    vec4 center = texture(scene, mask_uv);
    float radius = outline_width / min(resolution.x, resolution.y);
    float difference = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec4 delta = center - texture(scene, mask_uv + vec2(x, y) * radius);
            difference = max(difference, dot(delta, delta));
        }
    }
    if (difference < radius) {
        color = center * smoothstep(0.0, 1.0, difference);
        return;
    }
    const float weights[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec2 texel_step = 2.0 / vec2(textureSize(scene, 0));
    vec4 blur = vec4(0.0);
    for (int axis = 0; axis < 2; ++axis) {
        vec2 step_axis = axis == 0 ? vec2(texel_step.x, 0.0) : vec2(0.0, texel_step.y);
        vec4 filtered = center * weights[0];
        for (int tap = 1; tap < 5; ++tap) {
            vec2 offset = float(tap) * step_axis;
            filtered += texture(scene, mask_uv + offset) * weights[tap]
                      + texture(scene, mask_uv - offset) * weights[tap];
        }
        blur += filtered;
    }
    vec3 rgb = blur.rgb * 0.5;
    color = mix(vec4(0.0), vec4(rgb, dot(rgb, rgb)), difference);
}
)glsl";

// The two captures upload these positions and indices to the cube VAO.
constexpr std::array<GLfloat, 24> cube_positions{
    -0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f,
    -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f,
};
constexpr std::array<GLushort, 36> cube_indices{
    1, 0, 3, 1, 3, 2, 4, 5, 6, 4, 6, 7, 4, 7, 3, 4, 3, 0,
    1, 2, 6, 1, 6, 5, 3, 7, 6, 6, 2, 3, 4, 0, 1, 4, 1, 5,
};

// The static line mesh initialized at 0xd9f25 in both captures.
constexpr std::array<GLfloat, 6> tracer_positions{0, 0, 0, 1, 1, 1};
constexpr std::array<GLushort, 2> tracer_indices{0, 1};

template<class Function>
Function gl_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    const auto value = reinterpret_cast<intptr_t>(address);
    if (value >= -1 && value <= 3) {
        return nullptr;
    }
    Function function;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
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
    LOAD_GL(void, Uniform4fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat)
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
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
    LOAD_GL(void, VertexAttribDivisor, GLuint, GLuint)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
    LOAD_GL(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum)
    LOAD_GL(void, Enablei, GLenum, GLuint)
    LOAD_GL(void, Disablei, GLenum, GLuint)
    LOAD_GL(GLboolean, IsEnabledi, GLenum, GLuint)
    LOAD_GL(const GLubyte*, GetStringi, GLenum, GLuint)
    LOAD_GL(void, ActiveTexture, GLenum)
    LOAD_GL(void, GetIntegeri_v, GLenum, GLuint, GLint*)
    LOAD_GL(void, BindSampler, GLuint, GLuint)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, ClearBufferfv, GLenum, GLint, const GLfloat*)
#undef LOAD_GL

    using IndexedBlend = void (APIENTRY*)(GLuint, GLenum, GLenum, GLenum, GLenum);
    using IndexedViewport = void (APIENTRY*)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
    IndexedBlend indexed_blend = nullptr;
    IndexedViewport indexed_viewport = nullptr;

    bool available() {
        if (!CreateShader || !ShaderSource || !CompileShader || !GetShaderiv || !DeleteShader ||
            !CreateProgram || !AttachShader || !LinkProgram || !GetProgramiv || !DeleteProgram ||
            !GetUniformLocation || !UseProgram || !UniformMatrix4fv || !Uniform4fv ||
            !Uniform2f || !Uniform1f || !Uniform1i || !GenVertexArrays || !DeleteVertexArrays ||
            !BindVertexArray || !GenBuffers || !DeleteBuffers || !BindBuffer || !BufferData ||
            !EnableVertexAttribArray || !VertexAttribPointer || !BlendFuncSeparate ||
            !Enablei || !Disablei || !IsEnabledi || !GetStringi ||
            !ActiveTexture || !BindSampler || !BindFramebuffer || !ClearBufferfv || !Uniform3f ||
            !VertexAttribDivisor || !DrawElementsInstanced) {
            return false;
        }
        GLint major = 0, minor = 0, count = 0;
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
        glGetIntegerv(0x821d, &count); // GL_NUM_EXTENSIONS
        bool viewport_array = major > 4 || (major == 4 && minor >= 1);
        bool draw_buffers_blend = false;
        for (GLint index = 0; index < count; ++index) {
            const auto* name = reinterpret_cast<const char*>(GetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
            if (name) {
                viewport_array |= std::strcmp(name, "GL_ARB_viewport_array") == 0;
                draw_buffers_blend |= std::strcmp(name, "GL_ARB_draw_buffers_blend") == 0;
            }
        }
        if (viewport_array) {
            indexed_viewport = gl_proc<IndexedViewport>("glViewportIndexedf");
            if (!indexed_viewport) {
                return false;
            }
        }
        if (major >= 4) {
            indexed_blend = gl_proc<IndexedBlend>("glBlendFuncSeparatei");
        } else if (draw_buffers_blend) {
            indexed_blend = gl_proc<IndexedBlend>("glBlendFuncSeparateiARB");
        } else {
            return true;
        }
        return indexed_blend;
    }

    void blend(GLenum source_rgb, GLenum destination_rgb, GLenum source_alpha, GLenum destination_alpha) const {
        if (indexed_blend) {
            indexed_blend(0, source_rgb, destination_rgb, source_alpha, destination_alpha);
        } else {
            BlendFuncSeparate(source_rgb, destination_rgb, source_alpha, destination_alpha);
        }
    }

    void enable_blend(GLenum source, bool tracked) const {
        if (tracked) {
            set_world_blend_enabled(true);
            set_world_blend_function(source, GL_ONE_MINUS_SRC_ALPHA);
        } else {
            Enablei(GL_BLEND, 0);
            blend(source, GL_ONE_MINUS_SRC_ALPHA, source, GL_ONE_MINUS_SRC_ALPHA);
        }
    }

    void viewport(GLfloat x, GLfloat y, GLfloat width, GLfloat height) const {
        if (indexed_viewport) {
            indexed_viewport(0, x, y, width, height);
        } else {
            glViewport(static_cast<GLint>(x), static_cast<GLint>(y),
                       static_cast<GLsizei>(width), static_cast<GLsizei>(height));
        }
    }
};

enum class DrawSetup { isolate, inherit };

struct Bindings {
    explicit Bindings(const Gl& api) : gl(api) {
        glGetIntegerv(current_program, &program);
        glGetIntegerv(vertex_array_binding, &vao);
        glGetIntegerv(array_buffer_binding, &buffer);
    }

    ~Bindings() {
        gl.UseProgram(program);
        gl.BindVertexArray(vao);
        gl.BindBuffer(array_buffer, buffer);
    }

    const Gl& gl;
    GLint program = 0, vao = 0, buffer = 0;
};

struct DrawState {
    explicit DrawState(const Gl& api, DrawSetup setup = DrawSetup::isolate, bool restore_depth_test = true,
                       bool restore_blend_state = true)
        : gl(api), bindings(gl), restore_blend(restore_blend_state) {
        if (restore_depth_test) {
            saved_depth_test = glIsEnabled(GL_DEPTH_TEST);
        }
        if (restore_blend) {
            glGetIntegerv(blend_source_rgb, &source_rgb);
            glGetIntegerv(blend_destination_rgb, &destination_rgb);
            glGetIntegerv(blend_source_alpha, &source_alpha);
            glGetIntegerv(blend_destination_alpha, &destination_alpha);
        }
        glGetIntegerv(GL_CULL_FACE_MODE, &cull_face);
        if (setup == DrawSetup::inherit) {
            return;
        }
        if (saved_depth_test) {
            glDisable(GL_DEPTH_TEST);
        }
        glDisable(GL_CULL_FACE);
    }

    ~DrawState() {
        if (restore_blend) {
            gl.blend(source_rgb, destination_rgb, source_alpha, destination_alpha);
            blend_enabled ? gl.Enablei(GL_BLEND, 0) : gl.Disablei(GL_BLEND, 0);
        }
        glCullFace(cull_face);
        if (saved_depth_test) {
            *saved_depth_test ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
        }
    }

    void keep_depth_test() noexcept { saved_depth_test.reset(); }
    void keep_cull_test() noexcept { cull_test.keep_current_state(); }

    const Gl& gl;
    const Bindings bindings;
    const bool restore_blend;
    const bool blend_enabled = restore_blend && gl.IsEnabledi(GL_BLEND, 0) == GL_TRUE;
    WorldCullRestore cull_test;
    GLint source_rgb = GL_ONE, destination_rgb = GL_ZERO;
    GLint source_alpha = GL_ONE, destination_alpha = GL_ZERO;
    GLint cull_face = GL_BACK;
    std::optional<GLboolean> saved_depth_test;
};

struct DrawRegion {
    explicit DrawRegion(const Gl& api, WorldRenderScope* world, bool save_read = false)
        : gl(api), world_framebuffer(world && world->tracks_framebuffer() ? world : nullptr) {
        if (!world_framebuffer) {
            glGetIntegerv(draw_framebuffer_binding, &framebuffer);
            if (save_read) {
                glGetIntegerv(read_framebuffer_binding, &read.emplace());
            }
        }
        if (!world) {
            glGetFloatv(GL_VIEWPORT, viewport.emplace().data());
        }
    }
    ~DrawRegion() { restore(); }
    void restore_framebuffers() const {
        if (world_framebuffer) {
            world_framebuffer->restore_main_framebuffer();
            return;
        }
        gl.BindFramebuffer(draw_framebuffer, framebuffer);
        if (read) {
            gl.BindFramebuffer(read_framebuffer, static_cast<GLuint>(*read));
        }
    }
    void restore() const {
        restore_framebuffers();
        if (viewport) {
            gl.viewport((*viewport)[0], (*viewport)[1], (*viewport)[2], (*viewport)[3]);
        }
    }
    const Gl& gl;
    WorldRenderScope* world_framebuffer;
    GLint framebuffer = 0;
    std::optional<GLint> read;
    std::optional<std::array<GLfloat, 4>> viewport;
};

struct PlayerBoxOffsetRestore {
    explicit PlayerBoxOffsetRestore(PlayerBoxPass box_pass) {
        if (box_pass != PlayerBoxPass::none) {
            offset.emplace();
            glDisable(polygon_offset_fill);
            glPolygonOffset(1.0f, box_offset_units);
        }
    }
    std::optional<PolygonOffsetRestore> offset;
};

struct ReachHistoryDepthState {
    explicit ReachHistoryDepthState(bool track_blend) {
        enable_world_depth_test();
        set_world_depth_write(true);
        set_world_depth_function(GL_ALWAYS);
        if (track_blend) {
            set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            set_world_blend_enabled(true);
        }
        if (scoped) {
            set_world_line_smooth(true);
        } else {
            glEnable(GL_LINE_SMOOTH);
        }
    }
    ~ReachHistoryDepthState() {
        if (!scoped && !smooth) {
            glDisable(GL_LINE_SMOOTH);
        }
    }
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool smooth = !scoped && glIsEnabled(GL_LINE_SMOOTH) != GL_FALSE;
};

struct TracerDrawState {
    TracerDrawState(int32_t version_selection, bool world_scoped, TracerCameraRestore camera_restore)
        : scoped(world_scoped), restore_camera(camera_restore) {
        if (!scoped) {
            glGetBooleanv(GL_DEPTH_WRITEMASK, &write_depth);
            glDepthMask(GL_FALSE);
        }
        if (version_selection <= 36) {
            const bool track_lighting = world_lighting_tracked();
            if (track_lighting) {
                set_world_lighting(false);
            }
            const auto* world_texture = world_texture_scope();
            if (world_texture) {
                set_world_texture_enabled(false);
            }
            GLint profile = 0;
            glGetIntegerv(context_profile_mask, &profile);
            if (profile & compatibility_profile_bit) {
                if (!track_lighting) {
                    lighting = glIsEnabled(GL_LIGHTING);
                    glDisable(GL_LIGHTING);
                }
                if (!world_texture) {
                    texture = glIsEnabled(GL_TEXTURE_2D);
                    glDisable(GL_TEXTURE_2D);
                }
            }
        }
        if (scoped) {
            disable_world_depth_test();
            set_world_depth_write(false);
        }
    }
    ~TracerDrawState() {
        if (restore_camera.restore) {
            restore_camera.restore(restore_camera.context);
        }
        if (!scoped) {
            glDepthMask(write_depth);
        }
        if (lighting) {
            glEnable(GL_LIGHTING);
        }
        if (texture) {
            glEnable(GL_TEXTURE_2D);
        }
        if (scoped) {
            enable_world_depth_test();
            enable_world_depth_write();
        }
    }
    const bool scoped;
    const TracerCameraRestore restore_camera;
    GLboolean write_depth = GL_TRUE;
    GLboolean lighting = GL_FALSE;
    GLboolean texture = GL_FALSE;
};

struct TextureState {
    TextureState(const Gl& api, GLuint selected_unit)
        : gl(api), unit(selected_unit), world(world_texture_scope()) {
        if (world && gl.GetIntegeri_v) {
            gl.GetIntegeri_v(sampler_binding, unit, &sampler);
        } else {
            glGetIntegerv(active_texture, &active);
            gl.ActiveTexture(texture0 + unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            glGetIntegerv(sampler_binding, &sampler);
            if (world) {
                gl.ActiveTexture(active);
            }
        }
        gl.BindSampler(unit, 0);
    }
    ~TextureState() {
        if (!world) {
            select();
            glBindTexture(GL_TEXTURE_2D, texture);
            gl.ActiveTexture(active);
        }
        gl.BindSampler(unit, sampler);
    }
    void select() const {
        if (world) {
            world->select_texture_unit(unit);
        } else {
            gl.ActiveTexture(texture0 + unit);
        }
    }
    const Gl& gl;
    const GLuint unit;
    WorldRasterScope* const world;
    GLint active = texture0, texture = 0, sampler = 0;
};

GLuint compile(const Gl& gl, GLenum kind, const char* source) {
    const GLuint shader = gl.CreateShader(kind);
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

GLuint make_program(const Gl& gl, const char* vertex, const char* fragment) {
    const GLuint vs = compile(gl, vertex_shader, vertex);
    const GLuint fs = compile(gl, fragment_shader, fragment);
    const GLuint program = vs && fs ? gl.CreateProgram() : 0;
    GLint linked = GL_FALSE;
    if (program) {
        gl.AttachShader(program, vs);
        gl.AttachShader(program, fs);
        gl.LinkProgram(program);
        gl.GetProgramiv(program, link_status, &linked);
    }
    if (vs) {
        gl.DeleteShader(vs);
    }
    if (fs) {
        gl.DeleteShader(fs);
    }
    if (program && !linked) {
        gl.DeleteProgram(program);
        return 0;
    }
    return program;
}

std::array<float, 16> model_view(const FireballWarningMatrix& view, const std::array<double, 16>& model) {
    std::array<float, 16> result{};
    for (std::size_t col = 0; col < 4; ++col) {
        for (std::size_t row = 0; row < 4; ++row) {
            double product = 0.0;
            for (std::size_t axis = 0; axis < 4; ++axis) {
                product += view[axis * 4 + row] * model[col * 4 + axis];
            }
            result[col * 4 + row] = static_cast<float>(product);
        }
    }
    return result;
}

bool visible(const WorldFrustum& planes, const DroppedItemFrustumBox& box) {
    for (const auto& plane : planes) {
        std::array<double, 3> corner{};
        for (std::size_t axis = 0; axis < corner.size(); ++axis) {
            corner[axis] = plane[axis] > 0.0f ? box.maximum[axis] : box.minimum[axis];
        }
        const double distance = plane[0] * corner[0] + plane[1] * corner[1] + plane[2] * corner[2] + plane[3];
        if (distance <= 0.0) {
            return false;
        }
    }
    return true;
}

template<class T, std::size_t Size>
bool finite(const std::array<T, Size>& values) {
    return std::all_of(values.begin(), values.end(), [](T value) { return std::isfinite(value); });
}

}

struct WorldBoxGl::Resources {
    Resources(HGLRC current, GlBlurWork& shared_work) : context(current), work(shared_work) {}

    ~Resources() {
        if (wglGetCurrentContext() != context) {
            return;
        }
        if (vao) {
            gl.DeleteVertexArrays(1, &vao);
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
        if (screen_vao) {
            gl.DeleteVertexArrays(1, &screen_vao);
            gl.DeleteBuffers(static_cast<GLsizei>(screen_buffers.size()), screen_buffers.data());
        }
        if (tag_vao) {
            gl.DeleteVertexArrays(1, &tag_vao);
            gl.DeleteBuffers(static_cast<GLsizei>(tag_buffers.size()), tag_buffers.data());
        }
        if (block) {
            gl.DeleteVertexArrays(static_cast<GLsizei>(block_arrays.size()), block_arrays.data());
            gl.DeleteBuffers(static_cast<GLsizei>(block_buffers.size()), block_buffers.data());
        }
        release_tracers();
        for (GLuint program : {cube, block, outline, blur, post, world_outline, copy}) {
            if (program) {
                gl.DeleteProgram(program);
            }
        }
    }

    bool initialize() {
        if (!gl.available()) {
            return false;
        }
        cube = make_program(gl, cube_vertex, cube_fragment);
        outline = make_program(gl, screen_strip::vertex_shader, outline_fragment);
        blur = make_program(gl, screen_strip::vertex_shader, dual_filter_fragment);
        post = make_program(gl, screen_strip::vertex_shader, post_fragment);
        if (!cube || !outline || !blur || !post) {
            return false;
        }

        const Bindings saved(gl);
        gl.GenVertexArrays(1, &vao);
        if (!vao) {
            return false;
        }
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        if (!buffers[0] || !buffers[1]) {
            return false;
        }
        gl.BindVertexArray(vao);
        gl.BindBuffer(array_buffer, buffers[0]);
        gl.BufferData(array_buffer, sizeof(cube_positions), cube_positions.data(), static_draw);
        gl.BindBuffer(element_array_buffer, buffers[1]);
        gl.BufferData(element_array_buffer, sizeof(cube_indices), cube_indices.data(), static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

        gl.GenVertexArrays(1, &screen_vao);
        if (!screen_vao) {
            return false;
        }
        gl.GenBuffers(static_cast<GLsizei>(screen_buffers.size()), screen_buffers.data());
        if (!screen_buffers[0] || !screen_buffers[1]) {
            return false;
        }
        gl.BindVertexArray(screen_vao);
        gl.BindBuffer(array_buffer, screen_buffers[0]);
        const auto& vertices = screen_strip::vertices;
        gl.BufferData(array_buffer, sizeof(vertices), vertices.data(), static_draw);
        gl.BindBuffer(element_array_buffer, screen_buffers[1]);
        const auto& indices = screen_strip::indices;
        gl.BufferData(element_array_buffer, sizeof(indices), indices.data(), static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
                               reinterpret_cast<const void*>(2 * sizeof(GLfloat)));

        configure_screen_program(outline, true);
        configure_screen_program(blur, false);
        configure_screen_program(post, false);
        gl.Uniform1i(gl.GetUniformLocation(post, "blurred"), blur_unit);
        cube_projection = gl.GetUniformLocation(cube, "projection");
        cube_model = gl.GetUniformLocation(cube, "model_view");
        cube_tint = gl.GetUniformLocation(cube, "tint");
        cube_offset = gl.GetUniformLocation(cube, "cube_offset");
        outline_resolution = gl.GetUniformLocation(outline, "resolution");
        outline_alpha = gl.GetUniformLocation(outline, "alpha");
        outline_alpha_scale = gl.GetUniformLocation(outline, "alpha_scale");
        outline_width = gl.GetUniformLocation(outline, "outline_width");
        outline_only = gl.GetUniformLocation(outline, "outline_only");
        blur_scale = gl.GetUniformLocation(blur, "scale");
        blur_level = gl.GetUniformLocation(blur, "level");
        blur_kernel = gl.GetUniformLocation(blur, "expanded_kernel");
        post_strength = gl.GetUniformLocation(post, "strength");
        return true;
    }

    void configure_screen_program(GLuint program, bool reverse_y) const {
        gl.UseProgram(program);
        gl.Uniform1i(gl.GetUniformLocation(program, "scene"), source_unit);
        gl.Uniform1i(gl.GetUniformLocation(program, "reverse_strip_y"), reverse_y);
    }

    void release_tracers() {
        if (!tracer) {
            return;
        }
        gl.DeleteVertexArrays(1, &tracer_vao);
        gl.DeleteBuffers(static_cast<GLsizei>(tracer_buffers.size()), tracer_buffers.data());
        gl.DeleteProgram(std::exchange(tracer, 0));
        tracer_vao = 0;
        tracer_buffers.fill(0);
    }

    bool initialize_tracers() {
        if (tracer) {
            return true;
        }
        tracer = make_program(gl, tracer_vertex, cube_fragment);
        if (!tracer) {
            return false;
        }
        gl.GenVertexArrays(1, &tracer_vao);
        gl.GenBuffers(static_cast<GLsizei>(tracer_buffers.size()), tracer_buffers.data());
        if (!tracer_vao || !tracer_buffers[0] || !tracer_buffers[1]) {
            release_tracers();
            return false;
        }
        gl.BindVertexArray(tracer_vao);
        gl.BindBuffer(array_buffer, tracer_buffers[0]);
        gl.BufferData(array_buffer, sizeof(tracer_positions), tracer_positions.data(), static_draw);
        gl.BindBuffer(element_array_buffer, tracer_buffers[1]);
        gl.BufferData(element_array_buffer, sizeof(tracer_indices), tracer_indices.data(), static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
        tracer_projection = gl.GetUniformLocation(tracer, "projection");
        tracer_view = gl.GetUniformLocation(tracer, "model_view");
        tracer_tint = gl.GetUniformLocation(tracer, "tint");
        return true;
    }

    bool initialize_tag_quad() {
        if (tag_vao) {
            return true;
        }
        gl.GenVertexArrays(1, &tag_vao);
        gl.GenBuffers(static_cast<GLsizei>(tag_buffers.size()), tag_buffers.data());
        if (!tag_vao || !tag_buffers[0] || !tag_buffers[1]) {
            gl.DeleteVertexArrays(1, &tag_vao);
            gl.DeleteBuffers(static_cast<GLsizei>(tag_buffers.size()), tag_buffers.data());
            tag_vao = 0;
            tag_buffers.fill(0);
            return false;
        }
        gl.BindVertexArray(tag_vao);
        gl.BindBuffer(array_buffer, tag_buffers[0]);
        gl.BufferData(array_buffer, sizeof(player_tag_background_vertices), player_tag_background_vertices.data(),
                      static_draw);
        gl.BindBuffer(element_array_buffer, tag_buffers[1]);
        gl.BufferData(element_array_buffer, sizeof(player_tag_background_indices), player_tag_background_indices.data(),
                      static_draw);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
        return true;
    }

    bool initialize_blocks() {
        if (block) {
            return true;
        }
        block = make_program(gl, block_vertex, block_fragment);
        if (!block) {
            return false;
        }
        gl.GenVertexArrays(static_cast<GLsizei>(block_arrays.size()), block_arrays.data());
        gl.GenBuffers(static_cast<GLsizei>(block_buffers.size()), block_buffers.data());
        if (std::find(block_arrays.begin(), block_arrays.end(), 0u) != block_arrays.end() ||
            std::find(block_buffers.begin(), block_buffers.end(), 0u) != block_buffers.end()) {
            gl.DeleteVertexArrays(static_cast<GLsizei>(block_arrays.size()), block_arrays.data());
            gl.DeleteBuffers(static_cast<GLsizei>(block_buffers.size()), block_buffers.data());
            gl.DeleteProgram(std::exchange(block, 0));
            block_arrays.fill(0);
            block_buffers.fill(0);
            return false;
        }
        gl.BindVertexArray(block_arrays[0]);
        gl.BindBuffer(array_buffer, block_buffers[0]);
        gl.BufferData(array_buffer, sizeof(block_highlight_vertices), block_highlight_vertices.data(), static_draw);
        gl.BindBuffer(element_array_buffer, block_buffers[1]);
        gl.BufferData(element_array_buffer, sizeof(block_highlight_indices), block_highlight_indices.data(), static_draw);
        for (std::size_t layer = 0; layer < block_arrays.size(); ++layer) {
            gl.BindVertexArray(block_arrays[layer]);
            gl.BindBuffer(array_buffer, block_buffers[0]);
            gl.BindBuffer(element_array_buffer, block_buffers[1]);
            attribute(0, 3, sizeof(BlockHighlightVertex), 0, 0);
            attribute(1, 1, sizeof(BlockHighlightVertex), offsetof(BlockHighlightVertex, face), 0);
            gl.BindBuffer(array_buffer, block_buffers[layer + 2]);
            attribute(2, 3, sizeof(BlockHighlightInstance), 0, 1);
            attribute(3, 4, sizeof(BlockHighlightInstance), offsetof(BlockHighlightInstance, rgba), 1);
            attribute(4, 3, sizeof(BlockHighlightInstance), offsetof(BlockHighlightInstance, extent), 1);
            attribute(5, 1, sizeof(BlockHighlightInstance), offsetof(BlockHighlightInstance, face_exclusions), 1);
        }
        block_projection = gl.GetUniformLocation(block, "projection");
        block_model = gl.GetUniformLocation(block, "model_view");
        block_frustum = gl.GetUniformLocation(block, "frustum[0]");
        block_alpha = gl.GetUniformLocation(block, "alpha");
        block_hide_nearby = gl.GetUniformLocation(block, "hide_nearby");
        block_camera = gl.GetUniformLocation(block, "camera_position");
        return true;
    }

    bool initialize_world_outline() {
        if (world_outline) {
            return true;
        }
        world_outline = make_program(gl, screen_strip::vertex_shader, world_outline_fragment);
        if (!world_outline) {
            return false;
        }
        configure_screen_program(world_outline, true);
        world_outline_resolution = gl.GetUniformLocation(world_outline, "resolution");
        world_outline_width = gl.GetUniformLocation(world_outline, "outline_width");
        return true;
    }

    bool initialize_copy() {
        if (!copy) {
            copy = make_program(gl, screen_strip::vertex_shader, copy_fragment);
            if (!copy) {
                return false;
            }
            configure_screen_program(copy, true);
        }
        return true;
    }

    void use_cube(const FireballWarningCamera& camera, float vertex_offset) const {
        std::array<float, 16> projection{};
        std::copy(camera.projection.begin(), camera.projection.end(), projection.begin());
        gl.UseProgram(cube);
        gl.BindVertexArray(vao);
        gl.Uniform1f(cube_offset, vertex_offset);
        gl.UniformMatrix4fv(cube_projection, 1, GL_FALSE, projection.data());
    }

    void draw_cube(const FireballWarningMatrix& view, const std::array<double, 16>& model) const {
        draw_cube(model_view(view, model));
    }

    void draw_cube(const std::array<float, 16>& transformed) const {
        if (finite(transformed)) {
            gl.UniformMatrix4fv(cube_model, 1, GL_FALSE, transformed.data());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(cube_indices.size()), GL_UNSIGNED_SHORT, nullptr);
        }
    }

    void attribute(GLuint slot, GLint count, GLsizei stride, std::size_t offset, GLuint divisor) const {
        gl.EnableVertexAttribArray(slot);
        gl.VertexAttribPointer(slot, count, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset));
        gl.VertexAttribDivisor(slot, divisor);
    }

    void upload_blocks(const BlockHighlightMesh& mesh, std::uint64_t revision) {
        if (mesh_revision != revision) {
            const std::array layers{&mesh.ordinary, &mesh.separate};
            for (std::size_t layer = 0; layer < layers.size(); ++layer) {
                const auto& instances = *layers[layer];
                gl.BindBuffer(array_buffer, block_buffers[layer + 2]);
                const auto bytes = static_cast<std::ptrdiff_t>(instances.size() * sizeof(BlockHighlightInstance));
                gl.BufferData(array_buffer, bytes, instances.data(), dynamic_draw);
            }
            mesh_revision = revision;
        }
    }

    static void draw_screen_strip() {
        glDrawElements(GL_TRIANGLE_STRIP, static_cast<GLsizei>(screen_strip::indices.size()),
                       GL_UNSIGNED_SHORT, nullptr);
    }

    void draw_composite_quad(GLuint texture) const {
        gl.BindVertexArray(screen_vao);
        disable_world_depth_test();
        set_world_depth_write(false);
        set_world_lighting(false);
        set_world_alpha_test(false);
        if (auto* world = world_texture_scope()) {
            world->select_texture_unit(source_unit);
            world->set_texture_enabled(true);
            world->bind_source_texture(static_cast<int>(texture));
            draw_screen_strip();
            world->restore_source_texture();
        } else {
            glBindTexture(GL_TEXTURE_2D, texture);
            draw_screen_strip();
        }
        set_world_depth_write(true);
    }

    void composite(const DroppedItemBoxPass& pass, const std::array<float, 2>& logical_size) const {
        const auto& source = target(SharedTarget::world_source);
        set_viewport(source.width, source.height);
        gl.UseProgram(outline);
        gl.Uniform2f(outline_resolution, logical_size[0], logical_size[1]);
        gl.Uniform1f(outline_alpha, pass.alpha);
        gl.Uniform1f(outline_alpha_scale, pass.alpha_scale);
        gl.Uniform1f(outline_width, pass.outline_width);
        gl.Uniform1i(outline_only, pass.outline_only);
        draw_composite_quad(source.texture);
    }

    bool access_targets(const std::array<int, 2>& physical_size) {
        const auto [width, height] = physical_size;
        if (width < 5 || height < 5) {
            return false;
        }
        return work.access_shared_targets(physical_size) != SharedTargetAccess::failed;
    }

    const GlRenderTarget& target(SharedTarget slot) const { return work.shared_target(slot); }

    void bind_target(const GlRenderTarget& target) const {
        if (auto* world = work.world_render(); world && world->tracks_framebuffer()) {
            world->set_framebuffer(target.framebuffer);
        } else {
            gl.BindFramebuffer(draw_framebuffer, target.framebuffer);
        }
    }

    void set_viewport(float width, float height) const {
        if (auto* viewport = work.world_render()) {
            viewport->set_viewport({0.f, 0.f, width, height});
        } else {
            gl.viewport(0.f, 0.f, width, height);
        }
    }

    void clear_target(const GlRenderTarget& target, GLenum auxiliary = 0) const {
        bind_target(target);
        if (auto* world = work.world_render()) {
            world->clear_target(auxiliary);
            return;
        }
        constexpr GLfloat transparent[4]{};
        gl.ClearBufferfv(GL_COLOR, 0, transparent);
        if (auxiliary == depth_component24) {
            constexpr GLfloat far_depth = 1.0f;
            gl.ClearBufferfv(depth_buffer, 0, &far_depth);
        }
    }

    void begin_frame(const std::array<int, 2>& physical_size) {
        deferred_pending = false;
        if (deferred_dirty && access_targets(physical_size)) {
            const DrawRegion region(gl, work.world_render());
            clear_target(target(SharedTarget::deferred_soft), depth_component24);
            clear_target(target(SharedTarget::deferred_sharp), depth_component24);
            deferred_dirty = false;
        }
    }

    void composite_source(const DrawRegion& region, const std::array<DroppedItemBoxPass, 2>& passes,
                          std::size_t count, const std::array<float, 2>& logical_size,
                          GLenum deferred_source, bool track_blend) {
        if (!WorldRasterScope::current()) {
            glDisable(GL_CULL_FACE);
        }
        if (count != 2) {
            region.restore_framebuffers();
        }
        const GLenum source = count == 2 ? deferred_source : GL_ONE;
        gl.enable_blend(source, track_blend);
        if (count == 2) {
            bind_target(target(SharedTarget::deferred_sharp));
            composite(passes[0], logical_size);
            bind_target(target(SharedTarget::deferred_soft));
            composite(passes[1], logical_size);
            deferred_pending = true;
            deferred_dirty = true;
        } else {
            composite(passes[0], logical_size);
        }
    }

    void composite_world_outline(const GlRenderTarget& source, float width, float resolution_width,
                                 float resolution_height, bool track_blend = false) const {
        if (track_blend) {
            gl.enable_blend(GL_ONE, true);
        }
        set_viewport(source.width, source.height);
        if (!work.world_render()) {
            glDisable(GL_CULL_FACE);
        }
        if (!track_blend) {
            gl.enable_blend(GL_ONE, false);
        }
        gl.UseProgram(world_outline);
        gl.Uniform2f(world_outline_resolution, resolution_width, resolution_height);
        gl.Uniform1f(world_outline_width, width);
        draw_composite_quad(source.texture);
    }

    void copy_color(const GlRenderTarget& source) const {
        set_viewport(source.width, source.height);
        gl.UseProgram(copy);
        draw_composite_quad(source.texture);
    }

    bool postprocess(const DrawRegion& region, const GlRenderTarget& sharp, const GlRenderTarget& soft,
                     int iterations, float scale, float strength,
                     const std::array<int, 2>& physical_size, bool track_blend) {
        const TextureState blurred(gl, blur_unit);
        auto* texture = world_texture_scope();
        if (texture) {
            texture->select_texture_unit(source_unit);
        } else {
            gl.ActiveTexture(texture0 + source_unit);
        }
        const auto [width, height] = physical_size;
        if (!work.prepare_filter(width, height, BlurFramebuffer::frame)) {
            return false;
        }

        // The shared filter increases the expanded-kernel level, then reverses it with the compact kernel.
        gl.UseProgram(blur);
        gl.BindVertexArray(screen_vao);
        gl.Uniform1f(blur_scale, scale);
        GLuint input = soft.texture;
        work.bind(BlurFramebuffer::frame);
        const auto [filter_width, filter_height] = work.filter_size();
        const auto* viewport = work.world_render();
        const auto output_width = viewport ? viewport->cached_viewport()[2] : static_cast<float>(sharp.width);
        const auto output_height = viewport ? viewport->cached_viewport()[3] : static_cast<float>(sharp.height);
        for (int pass = 0; pass < iterations * 2; ++pass) {
            const auto output = work.attach(static_cast<std::size_t>(pass % 2));
            if (pass == 0) {
                if (!work.complete()) {
                    return false;
                }
                if (track_blend) {
                    set_world_blend_enabled(false);
                } else {
                    gl.Disablei(GL_BLEND, 0);
                }
                set_world_cull_test(false);
                set_viewport(filter_width, filter_height);
                disable_world_depth_test();
                set_world_depth_write(false);
                set_world_lighting(false);
                set_world_alpha_test(false);
                set_world_texture_enabled(true);
            }
            glBindTexture(GL_TEXTURE_2D, input);
            const bool expanded = pass < iterations;
            gl.Uniform1i(blur_kernel, expanded);
            gl.Uniform1f(blur_level, static_cast<float>(expanded ? pass : iterations * 2 - pass - 1));
            draw_screen_strip();
            input = output;
        }

        region.restore_framebuffers();
        set_viewport(output_width, output_height);
        gl.enable_blend(GL_ONE, track_blend);
        gl.UseProgram(post);
        gl.Uniform1f(post_strength, strength);
        if (texture) {
            texture->bind_source_texture(static_cast<int>(sharp.texture));
            blurred.select();
            texture->bind_source_texture(static_cast<int>(input));
            draw_screen_strip();
            texture->bind_source_texture(texture->textures()->names[blur_unit]);
            texture->select_texture_unit(source_unit);
            texture->bind_source_texture(texture->textures()->names[source_unit]);
        } else {
            glBindTexture(GL_TEXTURE_2D, sharp.texture);
            blurred.select();
            glBindTexture(GL_TEXTURE_2D, input);
            draw_screen_strip();
        }
        set_world_depth_write(true);
        return true;
    }

    HGLRC context;
    GlBlurWork& work;
    Gl gl;
    std::array<GLuint, 2> buffers{};
    std::array<GLuint, 2> screen_buffers{};
    std::array<GLuint, 2> tag_buffers{};
    std::array<GLuint, 2> tracer_buffers{};
    std::array<GLuint, 4> block_buffers{};
    std::array<GLuint, 2> block_arrays{};
    std::optional<std::uint64_t> mesh_revision;
    PlayerSkeletonGpu skeleton_gpu;
    bool player_mesh_ready = false;
    bool deferred_pending = false;
    bool deferred_dirty = false;
    GLuint vao = 0, cube = 0, block = 0, outline = 0, blur = 0, post = 0;
    GLuint screen_vao = 0;
    GLuint tag_vao = 0;
    GLuint world_outline = 0, copy = 0;
    GLuint tracer = 0, tracer_vao = 0;
    GLint cube_projection = -1, cube_model = -1, cube_tint = -1, cube_offset = -1;
    GLint tracer_projection = -1, tracer_view = -1, tracer_tint = -1;
    GLint block_projection = -1, block_model = -1, block_alpha = -1, block_frustum = -1;
    GLint block_hide_nearby = -1, block_camera = -1;
    GLint outline_resolution = -1, outline_alpha = -1, outline_alpha_scale = -1, outline_width = -1, outline_only = -1;
    GLint blur_scale = -1, blur_level = -1, blur_kernel = -1, post_strength = -1;
    GLint world_outline_resolution = -1, world_outline_width = -1;
};

PolygonOffsetRestore::PolygonOffsetRestore() noexcept : enabled_(glIsEnabled(polygon_offset_fill) != GL_FALSE) {
    glGetFloatv(polygon_offset_factor, &factor_);
    glGetFloatv(polygon_offset_units, &units_);
}

PolygonOffsetRestore::~PolygonOffsetRestore() {
    glPolygonOffset(factor_, units_);
    enabled_ ? glEnable(polygon_offset_fill) : glDisable(polygon_offset_fill);
}

WorldBoxGl::WorldBoxGl(GlBlurWork& work) : work_(work) {}
WorldBoxGl::~WorldBoxGl() = default;

void WorldBoxGl::begin_frame(const std::array<int, 2>& physical_size) noexcept {
    const auto [width, height] = physical_size;
    if (width < 5 || height < 5 || (resources_ && resources_->context != wglGetCurrentContext())) {
        return;
    }
    player_blend_ = PlayerBlend::disabled;
    player_boxes_drawn_ = false;
    if (resources_) {
        resources_->begin_frame(physical_size);
    }
}

bool WorldBoxGl::stop() {
    if (resources_ && resources_->context != wglGetCurrentContext()) {
        return false;
    }
    player_blend_ = PlayerBlend::disabled;
    player_boxes_drawn_ = false;
    resources_.reset();
    return true;
}

bool WorldBoxGl::ready() {
    const auto context = wglGetCurrentContext();
    if (!context || (resources_ && context != resources_->context)) {
        return false;
    }
    if (!resources_) {
        auto resources = std::make_unique<Resources>(context, work_);
        if (!resources->initialize()) {
            return false;
        }
        resources_ = std::move(resources);
    }
    return true;
}

bool WorldBoxGl::draw_dropped_items(const std::vector<DroppedItemRecord>& records, const FireballWarningCamera& camera,
                                    const DroppedItemBoxView& view, const DroppedItemBoxStyle& style,
                                    const std::array<int, 2>& physical_size,
                                    const std::array<float, 2>& logical_size) {
    if (records.empty() || !camera.has_projection || !finite(camera.projection) || !finite(camera.model_view)) {
        return true;
    }
    if (!ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    const bool offscreen = style.composite_count != 0;
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, !scoped, !track_blend);
    const DrawRegion region(gl, work_.world_render());
    {
        std::optional<WorldDepthRestore> depth;
        if (scoped) {
            depth.emplace();
            enable_world_cull_test();
            disable_world_depth_test();
        }
        set_world_lighting(false);
        set_world_texture_enabled(false);
        if (track_blend) {
            set_world_blend_enabled(!offscreen);
            set_world_blend_function(offscreen ? GL_ONE : GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        if (!resources.access_targets(physical_size)) {
            return false;
        }
        if (depth) {
            depth->keep_current_state();
        }
    }
    const TextureState texture(gl, source_unit);
    if (offscreen) {
        resources.clear_target(resources.target(SharedTarget::world_source), depth_component24);
        if (!track_blend) {
            gl.Disablei(GL_BLEND, 0);
        }
    } else if (!track_blend) {
        gl.Enablei(GL_BLEND, 0);
        gl.blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    if (!scoped) {
        glEnable(GL_CULL_FACE);
    }
    resources.use_cube(camera, 0.0f);
    const auto planes = world_frustum(camera.model_view, camera.projection);
    for (const auto& record : records) {
        const auto box = layout_dropped_item_box(record, view, camera.model_view, style);
        if (!visible(planes, box.cull[0]) && !visible(planes, box.cull[1])) {
            continue;
        }
        if (!finite(box.color)) {
            continue;
        }
        gl.Uniform4fv(resources.cube_tint, 1, box.color.data());
        resources.draw_cube(box.model_view);
    }

    if (offscreen) {
        enable_world_depth_test();
        resources.composite_source(region, style.composite, style.composite_count, logical_size, GL_ONE, track_blend);
    }
    state.keep_depth_test();
    if (scoped) {
        state.keep_cull_test();
    }
    return true;
}

bool WorldBoxGl::draw_block_highlights(const BlockHighlightMesh& mesh, std::uint64_t revision,
                                       const FireballWarningCamera& camera,
                                       const BlockHighlightDrawSettings& settings,
                                       const std::array<int, 2>& physical_size,
                                       const std::array<float, 2>& logical_size,
                                       std::optional<PolygonOffsetRestore>& polygon_offset) {
    if (!camera.has_projection || !finite(camera.projection) || !finite(camera.model_view) ||
        !finite(camera.position) || !ready()) {
        return false;
    }
    auto& resources = *resources_;
    const auto& gl = resources.gl;
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, false, !track_blend);
    const DrawRegion region(gl, work_.world_render());
    const TextureState texture(gl, source_unit);
    const bool deferred = settings.effect_mode == 0;
    if (!resources.initialize_blocks() || !resources.access_targets(physical_size)) {
        return false;
    }

    auto translated = camera.model_view;
    for (std::size_t row = 0; row < 4; ++row) {
        translated[12 + row] -= camera.model_view[row] * camera.position[0] +
                                camera.model_view[4 + row] * camera.position[1] +
                                camera.model_view[8 + row] * camera.position[2];
    }
    const auto planes = world_frustum(translated, camera.projection);
    std::array<float, 16> projection{}, model_view{};
    std::copy(camera.projection.begin(), camera.projection.end(), projection.begin());
    std::copy(translated.begin(), translated.end(), model_view.begin());
    std::array<float, 24> frustum{};
    for (std::size_t plane = 0; plane < planes.size(); ++plane) {
        std::copy(planes[plane].begin(), planes[plane].end(), frustum.begin() + plane * 4);
    }
    resources.clear_target(resources.target(SharedTarget::world_source), depth_component24);
    enable_world_depth_test();
    enable_world_cull_test();
    if (track_blend) {
        set_world_blend_enabled(false);
        set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        gl.Disablei(GL_BLEND, 0);
    }
    set_world_lighting(false);
    set_world_texture_enabled(false);
    if (scoped) {
        state.keep_cull_test();
    }
    gl.UseProgram(resources.block);
    resources.upload_blocks(mesh, revision);
    gl.UniformMatrix4fv(resources.block_projection, 1, GL_FALSE, projection.data());
    gl.UniformMatrix4fv(resources.block_model, 1, GL_FALSE, model_view.data());
    gl.Uniform4fv(resources.block_frustum, static_cast<GLsizei>(planes.size()), frustum.data());
    gl.Uniform1f(resources.block_alpha, settings.box_mode == 1 ? 1.0f : 0.5f);
    gl.Uniform1i(resources.block_hide_nearby, settings.mode == 1 && settings.version_selection < 36);
    gl.Uniform3f(resources.block_camera, static_cast<float>(std::ceil(camera.position[0])),
                 static_cast<float>(std::ceil(camera.position[1])), static_cast<float>(std::ceil(camera.position[2])));
    constexpr auto index_count = static_cast<GLsizei>(block_highlight_indices.size());
    if (!mesh.ordinary.empty()) {
        gl.BindVertexArray(resources.block_arrays[0]);
        gl.DrawElementsInstanced(GL_TRIANGLES, index_count, GL_UNSIGNED_SHORT, nullptr,
                                static_cast<GLsizei>(mesh.ordinary.size()));
    }
    const bool mixed = !mesh.ordinary.empty() && !mesh.separate.empty();
    if (mixed) {
        polygon_offset.emplace();
        glEnable(polygon_offset_fill);
        glPolygonOffset(1.0f, -box_offset_units);
    }
    if (!mesh.separate.empty()) {
        gl.BindVertexArray(resources.block_arrays[1]);
        gl.DrawElementsInstanced(GL_TRIANGLES, index_count, GL_UNSIGNED_SHORT, nullptr,
                                static_cast<GLsizei>(mesh.separate.size()));
    }
    if (mixed) {
        glPolygonOffset(1.0f, box_offset_units);
        glDisable(polygon_offset_fill);
    }
    DroppedItemBoxStyle style{};
    style.composite[0] = {0.25f, 1.0f, settings.outline_width, settings.box_mode == 1};
    style.composite_count = 1;
    if (deferred) {
        style.composite[1] = {1.0f, 0.5f, settings.outline_width, true};
        style.composite_count = 2;
    }
    resources.composite_source(region, style.composite, style.composite_count, logical_size, GL_ONE, track_blend);
    return true;
}

void WorldBoxGl::prepare_player_mesh() {
    if (ready()) {
        resources_->player_mesh_ready = true;
    }
}

void WorldBoxGl::initialize_player_gpu_input() {
    if (resources_ && resources_->player_mesh_ready && resources_->context == wglGetCurrentContext()) {
        resources_->skeleton_gpu.initialize_input();
    }
}

void WorldBoxGl::publish_players(const std::vector<PlayerSkeletonRecord>& records,
                                const PlayerSkeletonSettings& skeleton, const PlayerBoxSettings& boxes,
                                const PlayerModelSettings& model, float eye_height, float previous_eye_height,
                                const PlayerTagGpuPublication* tags) {
    if (resources_ && resources_->player_mesh_ready && resources_->context == wglGetCurrentContext()) {
        resources_->skeleton_gpu.publish(records, skeleton, boxes, model, eye_height, previous_eye_height, tags);
    }
}

void WorldBoxGl::prepare_players(const FireballWarningCamera& camera, int32_t version_selection,
                                 const PlayerBoxSettings* boxes, const PlayerSkeletonSettings* skeleton, bool model,
                                 const PlayerTagGpuDraw* tags) {
    if (resources_ && resources_->context == wglGetCurrentContext() && camera.has_projection &&
        finite(camera.projection) && finite(camera.model_view)) {
        resources_->skeleton_gpu.prepare_frame(camera, version_selection, boxes, skeleton, model, tags);
    }
}

std::size_t WorldBoxGl::published_player_count() const noexcept {
    return resources_ ? resources_->skeleton_gpu.published_count() : 0;
}

bool WorldBoxGl::draw_gpu_player_tag_backgrounds(const FireballWarningCamera& camera, bool translucent) {
    if (!resources_ || !resources_->skeleton_gpu.tag_frame_ready() || !camera.has_projection ||
        !finite(camera.projection) || !finite(camera.model_view)) {
        return false;
    }
    auto& resources = *resources_;
    if (!resources.skeleton_gpu.published_count()) {
        return true;
    }
    const auto& gl = resources.gl;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, DrawSetup::inherit, false, !track_blend);
    if (!resources.initialize_tag_quad()) {
        return false;
    }
    if (WorldRasterScope::current()) {
        set_world_cull_test(false);
        state.keep_cull_test();
    } else {
        glDisable(GL_CULL_FACE);
    }
    if (translucent) {
        gl.enable_blend(GL_SRC_ALPHA, track_blend);
    } else if (!track_blend) {
        if (player_blend_ == PlayerBlend::disabled) {
            gl.Disablei(GL_BLEND, 0);
        } else {
            gl.enable_blend(player_blend_ == PlayerBlend::premultiplied ? GL_ONE : GL_SRC_ALPHA, false);
        }
    }
    return resources.skeleton_gpu.draw(PlayerSkeletonGpu::Geometry::tag, camera, resources.tag_vao);
}

std::vector<PlayerTagBackground> WorldBoxGl::player_tag_backgrounds(const PlayerTagView& view,
                                                                    const PlayerTagSettings& settings,
                                                                    bool translucent) const {
    return resources_ ? resources_->skeleton_gpu.tag_backgrounds(view, settings, translucent)
                      : std::vector<PlayerTagBackground>{};
}

bool WorldBoxGl::draw_player_boxes(const std::vector<PlayerSkeletonRecord>& records,
                                  const FireballWarningCamera& camera, const PlayerBoxSettings& settings,
                                  const PlayerBoxStyle& style, const std::array<int, 2>& physical_size,
                                  const std::array<float, 2>& logical_size) {
    if (records.empty()) {
        return true;
    }
    if (!camera.has_projection || !finite(camera.projection) || !finite(camera.model_view) || !ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool track_blend = world_blend_tracked();
    const DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, false, !track_blend);
    const DrawRegion region(gl, work_.world_render());
    const TextureState texture(gl, source_unit);
    if (!resources.access_targets(physical_size)) {
        return false;
    }
    {
        const PolygonOffsetRestore offset;
        if (style.composite_count) {
            if (track_blend) {
                set_world_blend_enabled(false);
            }
            resources.clear_target(resources.target(SharedTarget::world_source), depth_component24);
            if (!track_blend) {
                gl.Disablei(GL_BLEND, 0);
            }
        } else if (track_blend) {
            set_world_blend_enabled(true);
        } else {
            gl.Enablei(GL_BLEND, 0);
            gl.blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        if (!scoped) {
            glEnable(GL_CULL_FACE);
        }
        glCullFace(GL_FRONT);
        glEnable(polygon_offset_fill);
        glPolygonOffset(1.0f, -box_offset_units);
        if (!resources.skeleton_gpu.draw(PlayerSkeletonGpu::Geometry::box, camera, resources.vao)) {
            resources.use_cube(camera, 0.5f);
            const auto frustum = world_frustum(camera.model_view, camera.projection);
            for (const auto& record : records) {
                const auto box = layout_player_box(record, frustum, settings);
                if (box && finite(box->color)) {
                    gl.Uniform4fv(resources.cube_tint, 1, box->color.data());
                    resources.draw_cube(camera.model_view, box->model);
                }
            }
        }
    }
    if (scoped) {
        glCullFace(GL_BACK);
    }
    if (style.composite_count) {
        enable_world_depth_test();
        resources.composite_source(region, style.composite, style.composite_count, logical_size, GL_SRC_ALPHA,
                                   track_blend);
    } else if (track_blend) {
        set_world_blend_enabled(false);
    }
    player_blend_ = style.composite_count == 2 ? PlayerBlend::source_alpha :
                    style.composite_count == 1 ? PlayerBlend::premultiplied : PlayerBlend::disabled;
    player_boxes_drawn_ = true;
    return true;
}

bool WorldBoxGl::draw_player_skeletons(const std::vector<PlayerSkeletonRecord>& records,
                                       const FireballWarningCamera& camera, const PlayerSkeletonSettings& settings,
                                       bool outlined, const std::array<int, 2>& physical_size,
                                       const std::array<float, 2>& logical_size, PlayerBoxPass box_pass) {
    if (records.empty()) {
        return true;
    }
    if (!camera.has_projection || !finite(camera.position) ||
        !finite(camera.projection) || !finite(camera.model_view) || !ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    auto* world = work_.world_render();
    const bool track_blend = world_blend_tracked();
    const DrawState state(gl, world ? DrawSetup::inherit : DrawSetup::isolate, false, !track_blend);
    const DrawRegion region(gl, world);
    const TextureState texture(gl, source_unit);
    if (world && box_pass != PlayerBoxPass::none) {
        glCullFace(GL_BACK);
    }
    if (outlined && !resources.initialize_world_outline()) {
        return false;
    }
    if (track_blend) {
        gl.enable_blend(GL_SRC_ALPHA, true);
    }
    if (!resources.access_targets(physical_size)) {
        return false;
    }
    const auto& source = resources.target(SharedTarget::world_source);
    {
        const PlayerBoxOffsetRestore offset(box_pass);
        if (outlined) {
            resources.clear_target(source, depth_component24);
        }
        if (!world) {
            glEnable(GL_CULL_FACE);
            if (box_pass != PlayerBoxPass::none) {
                glCullFace(GL_BACK);
            }
        }
        if (!track_blend) {
            gl.enable_blend(GL_SRC_ALPHA, false);
        }
        if (!resources.skeleton_gpu.draw(PlayerSkeletonGpu::Geometry::skeleton, camera, resources.vao)) {
            resources.use_cube(camera, 0.5f);
            const PlayerSkeletonView view{
                camera.position, camera.partial, world_frustum(camera.model_view, camera.projection)
            };
            for (const auto& record : records) {
                const auto skeleton = layout_player_skeleton(record, view, settings);
                if (!skeleton || !finite(skeleton->color)) {
                    continue;
                }
                gl.Uniform4fv(resources.cube_tint, 1, skeleton->color.data());
                for (const auto& part : skeleton->parts) {
                    resources.draw_cube(camera.model_view, part);
                }
            }
        }
    }
    if (outlined) {
        region.restore_framebuffers();
        resources.composite_world_outline(source, 1.0f, logical_size[0], logical_size[1], track_blend);
    }
    player_blend_ = outlined ? PlayerBlend::premultiplied : PlayerBlend::source_alpha;
    return true;
}

bool WorldBoxGl::draw_player_models(const std::vector<PlayerSkeletonRecord>& records,
                                   const FireballWarningCamera& camera, const PlayerModelSettings& settings,
                                   const PlayerModelEffects& effects,
                                   const std::array<int, 2>& physical_size,
                                   const std::array<float, 2>& logical_size, PlayerBoxPass box_pass) {
    if (records.empty()) {
        return true;
    }
    if (!camera.has_projection || !finite(camera.position) ||
        !finite(camera.projection) || !finite(camera.model_view) || !std::isfinite(effects.outline_width) ||
        (effects.extended_effect && !std::isfinite(effects.effect_strength)) || !ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    auto* world = work_.world_render();
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, world ? DrawSetup::inherit : DrawSetup::isolate, false, !track_blend);
    const DrawRegion region(gl, world, effects.extended_effect);
    const TextureState texture(gl, source_unit);
    if (world && box_pass != PlayerBoxPass::none) {
        glCullFace(GL_BACK);
    }
    if (!resources.initialize_copy() || !resources.access_targets(physical_size)) {
        return false;
    }
    const auto& source = resources.target(SharedTarget::world_source);
    const auto& outline = resources.target(SharedTarget::model_outline);
    const auto& sharp = resources.target(SharedTarget::model_copy);
    const auto& soft = resources.target(SharedTarget::model_effect);

    if (!track_blend) {
        gl.Disablei(GL_BLEND, 0);
    }
    {
        const PlayerBoxOffsetRestore offset(box_pass);
        resources.clear_target(source, depth_component24);
        if (track_blend && resources.skeleton_gpu.can_draw(PlayerSkeletonGpu::Geometry::model, resources.vao)) {
            set_world_blend_enabled(false);
        }
        if (!world) {
            glEnable(GL_CULL_FACE);
            if (box_pass != PlayerBoxPass::none) {
                glCullFace(GL_BACK);
            }
        }
        if (!resources.skeleton_gpu.draw(PlayerSkeletonGpu::Geometry::model, camera, resources.vao)) {
            // The CPU path keeps the last player-box or skeleton blend through the model's intermediate targets.
            if (!track_blend && player_blend_ != PlayerBlend::disabled) {
                const auto blend = player_blend_ == PlayerBlend::source_alpha ? GL_SRC_ALPHA : GL_ONE;
                gl.enable_blend(blend, false);
            }
            resources.use_cube(camera, 0.5f);
            const PlayerSkeletonView view{
                camera.position, camera.partial, world_frustum(camera.model_view, camera.projection)
            };
            for (const auto& record : records) {
                const auto model = layout_player_model(record, view, settings);
                if (!model || !finite(model->color)) {
                    continue;
                }
                gl.Uniform4fv(resources.cube_tint, 1, model->color.data());
                for (const auto& part : model->parts) {
                    resources.draw_cube(camera.model_view, part);
                }
            }
        }
    }

    if (!world) {
        glDisable(GL_CULL_FACE);
    }
    enable_world_depth_test();
    resources.clear_target(outline);
    resources.composite({0.25f, 1.0f, effects.outline_width, true}, logical_size);
    resources.clear_target(sharp);
    resources.copy_color(outline);
    if (!effects.extended_effect) {
        region.restore_framebuffers();
        gl.enable_blend(GL_ONE, track_blend);
        resources.copy_color(sharp);
        player_blend_ = PlayerBlend::premultiplied;
        return true;
    }

    resources.clear_target(soft, depth_component24);
    resources.composite({1.0f, 0.1f, 0.5f, true}, logical_size);
    if (track_blend) {
        gl.enable_blend(GL_ONE, true);
    }

    // 0x87970 derives filter radius and pass count from the model effect setting.
    const auto strength = effects.effect_strength;
    const auto logarithm = strength > -1.0f ? std::log2(strength + 1.0f) : 0.0f;
    const auto integral = std::floor(logarithm);
    const int iterations = std::max(1, static_cast<int>(integral));
    const auto divisor = static_cast<float>(std::pow(static_cast<double>(iterations), static_cast<double>(0.3f)));
    const auto scale = std::max(1.01f, (1.0f - (logarithm - integral) * 0.1f) *
                                      (std::max(1.0f, strength / 5.0f) / divisor));
    if (resources.postprocess(region, sharp, soft, iterations, scale, 1.0f, physical_size, track_blend)) {
        if (world) {
            state.keep_cull_test();
        }
        player_blend_ = PlayerBlend::premultiplied;
        return true;
    }
    return false;
}

bool WorldBoxGl::draw_position_trail(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                                     const std::array<int, 2>& physical_size,
                                     const std::array<float, 2>& logical_size) {
    return draw_path_boxes(trail, camera, physical_size, logical_size, false);
}

bool WorldBoxGl::draw_reach_history(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                                    const std::array<int, 2>& physical_size,
                                    const std::array<float, 2>& logical_size) {
    return draw_path_boxes(trail, camera, physical_size, logical_size, true);
}

bool WorldBoxGl::draw_player_tracers(const std::vector<PlayerTracer>& tracers, const FireballWarningCamera& camera,
                                    int32_t version_selection, TracerCameraRestore restore_camera) {
    const bool scoped = WorldRasterScope::current() != nullptr;
    if (tracers.empty() && !scoped) {
        return true;
    }
    std::array<float, 16> projection{};
    std::copy(camera.projection.begin(), camera.projection.end(), projection.begin());
    if (!camera.has_projection || !finite(projection) || !ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, !scoped, !track_blend);
    if (!tracers.empty() && !resources.initialize_tracers()) {
        return false;
    }
    if (scoped) {
        set_world_cull_test(false);
        state.keep_cull_test();
    }
    gl.enable_blend(GL_SRC_ALPHA, track_blend);
    const TracerDrawState tracer_state(version_selection, scoped, restore_camera);
    if (tracers.empty()) {
        return true;
    }
    gl.UseProgram(resources.tracer);
    gl.BindVertexArray(resources.tracer_vao);
    gl.UniformMatrix4fv(resources.tracer_projection, 1, GL_FALSE, projection.data());
    for (const auto& tracer : tracers) {
        if (finite(tracer.model_view) && finite(tracer.color)) {
            gl.UniformMatrix4fv(resources.tracer_view, 1, GL_FALSE, tracer.model_view.data());
            gl.Uniform4fv(resources.tracer_tint, 1, tracer.color.data());
            glDrawElements(GL_LINES, static_cast<GLsizei>(tracer_indices.size()), GL_UNSIGNED_SHORT, nullptr);
        }
    }
    return true;
}

bool WorldBoxGl::draw_path_boxes(const PositionTrailLayout& trail, const FireballWarningCamera& camera,
                                 const std::array<int, 2>& physical_size,
                                 const std::array<float, 2>& logical_size, bool always_depth) {
    if (!camera.has_projection || !finite(camera.projection) || !finite(camera.model_view) ||
        !finite(trail.color) || !ready()) {
        return false;
    }

    auto& resources = *resources_;
    const auto& gl = resources.gl;
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, !scoped && !always_depth, !track_blend);
    const DrawRegion region(gl, work_.world_render());
    const TextureState texture(gl, source_unit);
    if (trail.composite_outline && !resources.initialize_world_outline()) {
        return false;
    }
    {
        WorldDepthRestore lookup_depth;
        std::optional<ReachHistoryDepthState> depth;
        if (always_depth) {
            set_world_texture_enabled(false);
        }
        if (scoped) {
            set_world_cull_test(false);
        }
        if (always_depth) {
            set_world_lighting(false);
            depth.emplace(track_blend);
        } else {
            if (track_blend) {
                gl.enable_blend(GL_SRC_ALPHA, true);
            }
            set_world_lighting(false);
            set_world_texture_enabled(false);
            disable_world_depth_test();
            set_world_depth_write(false);
        }
        if (!resources.access_targets(physical_size)) {
            return false;
        }
        lookup_depth.keep_current_state();
        if (trail.composite_outline) {
            if (track_blend && !always_depth) {
                set_world_blend_enabled(false);
            }
            resources.clear_target(resources.target(SharedTarget::trail));
        }
        if (!track_blend) {
            if (trail.composite_outline && !always_depth) {
                gl.Disablei(GL_BLEND, 0);
            } else {
                gl.enable_blend(GL_SRC_ALPHA, false);
            }
        }
        resources.use_cube(camera, 0.5f);
        gl.Uniform4fv(resources.cube_tint, 1, trail.color.data());
        for (const auto& box : trail.boxes) {
            resources.draw_cube(camera.model_view, box);
        }
    }
    if (trail.composite_outline) {
        const auto& source = resources.target(SharedTarget::trail);
        region.restore_framebuffers();
        resources.composite_world_outline(source, 0.5f, logical_size[0], logical_size[1], track_blend);
    } else if (!always_depth) {
        enable_world_depth_write();
    }
    state.keep_depth_test();
    if (scoped) {
        state.keep_cull_test();
    }
    return true;
}

bool WorldBoxGl::present(float effect_strength, const std::array<int, 2>& physical_size) {
    if (!resources_ || !resources_->deferred_pending) {
        return false;
    }
    auto& resources = *resources_;
    if (resources.context != wglGetCurrentContext()) {
        return false;
    }
    resources.deferred_pending = false;
    if (!std::isfinite(effect_strength)) {
        return false;
    }
    const auto& gl = resources.gl;
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool track_blend = world_blend_tracked();
    DrawState state(gl, scoped ? DrawSetup::inherit : DrawSetup::isolate, false, !track_blend);
    const DrawRegion region(gl, work_.world_render(), true);
    const TextureState source(gl, source_unit);
    const bool presented = resources.postprocess(region, resources.target(SharedTarget::deferred_sharp),
                                                resources.target(SharedTarget::deferred_soft), 2, 1.0f, effect_strength,
                                                physical_size, track_blend);
    if (presented && scoped) {
        state.keep_cull_test();
    }
    return presented;
}

}
