#include "hud_gl_internal.hpp"

#include "equipment_glint_atlas_gl.hpp"
#include "equipment_icon_atlas_gl.hpp"
#include "equipment_icons.hpp"
#include "hud_glyph_compute.hpp"
#include "hud_icon_atlas.hpp"
#include "sdf_text_atlas_gl.hpp"
#include "world_glyph_sort.hpp"
#include "../gl_alpha_test.hpp"
#include "../gl_blur_work.hpp"
#include "../gl_dual_filter.hpp"
#include "../gl_screen_strip.hpp"
#include "../shader_storage_bindings.hpp"
#include "../world_depth_gl.hpp"
#include "../../win_filetime.hpp"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"
#include "../rectangles.hpp"

namespace {

constexpr GLenum vertex_shader = 0x8B31;
constexpr GLenum fragment_shader = 0x8B30;
constexpr GLenum compute_shader = 0x91B9;
constexpr GLbitfield shader_storage_barrier = 0x2000;
constexpr GLenum compile_status = 0x8B81;
constexpr GLenum link_status = 0x8B82;
constexpr GLenum current_program = 0x8B8D;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum array_binding = 0x8894;
constexpr GLenum element_buffer = 0x8893;
constexpr GLenum static_draw = 0x88E4;
constexpr GLenum dynamic_draw = 0x88E8;
constexpr GLenum buffer_size = 0x8764;
constexpr GLenum vertex_array_binding = 0x85B5;
constexpr GLenum blend_src_rgb = 0x80C9;
constexpr GLenum blend_dst_rgb = 0x80C8;
constexpr GLenum blend_src_alpha = 0x80CB;
constexpr GLenum blend_dst_alpha = 0x80CA;
constexpr GLenum blend_equation_rgb = 0x8009;
constexpr GLenum blend_equation_alpha = 0x883D;
constexpr GLenum add_equation = 0x8006;
constexpr GLenum major_version = 0x821B;
constexpr GLenum minor_version = 0x821C;
constexpr GLenum extension_count = 0x821D;
constexpr GLenum context_flags = 0x821E;
constexpr GLint forward_compatible = 0x00000001;
constexpr GLenum context_profile_mask = 0x9126;
constexpr GLint compatibility_profile = 0x00000002;
constexpr GLenum framebuffer_target = 0x8D40;
constexpr GLenum read_framebuffer = 0x8CA8;
constexpr GLenum read_framebuffer_binding = 0x8CAA;
constexpr GLenum draw_framebuffer = 0x8CA9;
constexpr GLenum draw_framebuffer_binding = 0x8CA6;
constexpr GLenum rasterizer_discard = 0x8C89;
constexpr GLenum texture0 = 0x84C0;
constexpr GLenum active_texture = 0x84E0;
constexpr GLenum hud_texture_unit = 4;
constexpr GLuint equipment_glint_unit = 5;
constexpr GLenum sampler_binding = 0x8919;
constexpr GLenum pixel_unpack_buffer = 0x88EC;
constexpr GLenum pixel_unpack_binding = 0x88EF;
constexpr GLenum color_attachment0 = 0x8CE0;
constexpr GLenum complete_framebuffer = 0x8CD5;
constexpr GLenum clamp_to_edge = 0x812F;
constexpr GLenum rgba16f = 0x881A;
constexpr GLenum r8 = 0x8229;
constexpr GLenum renderbuffer = 0x8D41;
constexpr GLenum renderbuffer_binding = 0x8CA7;
constexpr GLenum max_renderbuffer_size = 0x84E8;
constexpr GLenum depth_attachment = 0x8D00;
constexpr GLenum stencil_attachment = 0x8D20;
constexpr GLenum depth_component24 = 0x81A6;
constexpr GLenum stencil_index8 = 0x8D48;
constexpr GLenum stencil_back_func = 0x8800;
constexpr GLenum stencil_back_fail = 0x8801;
constexpr GLenum stencil_back_depth_fail = 0x8802;
constexpr GLenum stencil_back_depth_pass = 0x8803;
constexpr GLenum stencil_back_ref = 0x8CA3;
constexpr GLenum stencil_back_value_mask = 0x8CA4;
constexpr GLenum stencil_back_writemask = 0x8CA5;
constexpr GLsizei instance_stride = 124;
constexpr GLsizei instance_capacity = 128;
constexpr int32_t max_blur_passes = 128; // The final finite power-of-two level is 127.

// The attributes and the distance function follow the rectangle program.
// The mask supplies white and a zero outline width in every instance.
constexpr char rectangle_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in mat4 rectangle;
layout(location = 6) in vec2 size;
layout(location = 7) in vec4 corners;
layout(location = 8) in vec4 fill;
layout(location = 9) in vec4 outline;
layout(location = 10) in float outline_width;
uniform mat4 projection;
uniform mat4 model_view;
out vec2 texture_position;
out vec2 half_extent;
out vec4 radii;
out vec4 fill_color;
out vec4 outline_color;
out float border;
void main() {
    gl_Position = projection * model_view * rectangle * vec4(position, 0.0, 1.0);
    texture_position = uv;
    half_extent = size;
    radii = corners;
    fill_color = fill;
    outline_color = outline;
    border = outline_width;
}
)glsl";

constexpr char rectangle_fragment[] = R"glsl(#version 330 core
in vec2 texture_position;
in vec2 half_extent;
in vec4 radii;
in vec4 fill_color;
in vec4 outline_color;
in float border;
uniform float edge_width;
layout(location = 0) out vec4 mask_color;
void main() {
    vec2 point = (2.0 * texture_position - 1.0) * half_extent;
    vec2 side = point.x > 0.0 ? radii.xy : radii.zw;
    float radius = point.y > 0.0 ? side.x : side.y;
    vec2 d = abs(point) - 0.5 * half_extent + radius;
    float distance = min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - radius;
    float coverage = 1.0 - smoothstep(-edge_width, edge_width, distance);
    mask_color = (border > 0.0 ? outline_color : fill_color) * coverage;
    if (border > 0.0) {
        float interior = 1.0 - smoothstep(-border, min(-border + 2.0 * edge_width, 0.0), distance);
        mask_color = mix(mask_color, fill_color, interior);
    }
}
)glsl";

constexpr char immediate_rectangle_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 uv;
uniform mat4 projection;
uniform mat4 model_view;
out vec2 texture_position;
void main() {
    gl_Position = projection * model_view * vec4(position, 0.0, 1.0);
    texture_position = uv;
}
)glsl";

constexpr char immediate_rectangle_fragment[] = R"glsl(#version 330 core
in vec2 texture_position;
uniform vec2 half_extent;
uniform vec4 radii;
uniform vec4 frag_color;
uniform vec4 outline_color;
uniform float outline_width;
uniform bool wave_direction;
uniform vec4 wave_color;
uniform float wave_offset;
uniform float wave_height;
layout(location = 0) out vec4 color;
void main() {
    const float edge = 0.2;
    vec2 point = (2.0 * texture_position - 1.0) * half_extent;
    vec2 side = point.x > 0.0 ? radii.xy : radii.zw;
    float radius = point.y > 0.0 ? side.x : side.y;
    vec2 outside = abs(point) - 0.5 * half_extent + radius;
    float distance = min(max(outside.x, outside.y), 0.0) + length(max(outside, 0.0)) - radius;
    float coverage = 1.0 - smoothstep(-edge, edge, distance);
    color = frag_color * coverage;
    if (outline_width > 0.0) {
        float interior = 1.0 - smoothstep(-outline_width, min(-outline_width + 2.0 * edge, 0.0), distance);
        color = mix(color, outline_color, interior);
    }
    if (wave_offset != 0.0) {
        float weight = 0.3 - 0.3 * sin((wave_direction ? gl_FragCoord.x : gl_FragCoord.y) * 150.0 / wave_height * 0.025 + wave_offset);
        color = vec4(mix(color.rgb, wave_color.rgb, weight), color.a);
    }
}
)glsl";

constexpr char line_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
uniform mat4 projection;
uniform mat4 model_view;
void main() {
    gl_Position = projection * model_view * vec4(position, 0.0, 1.0);
}
)glsl";

constexpr char line_fragment[] = R"glsl(#version 330 core
uniform vec4 line_color;
layout(location = 0) out vec4 color;
void main() {
    color = line_color;
}
)glsl";

constexpr char rounded_list_edge_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
uniform mat4 projection;
uniform mat4 model_view;
void main() {
    gl_Position = projection * model_view * vec4(position, 0.0, 1.0);
}
)glsl";

constexpr char rounded_list_edge_fragment[] = R"glsl(#version 330 core
uniform vec4 accent;
uniform float fade;
uniform float line_height;
uniform float phase;
uniform bool horizontal;
layout(location = 0) out vec4 edge_color;
void main() {
    float cycles = (horizontal ? gl_FragCoord.x : gl_FragCoord.y) * 150.0 / line_height;
    float weight = 0.3 - 0.3 * sin(cycles * 0.025 + phase);
    edge_color = vec4(mix(accent.rgb, vec3(fade), weight), accent.a);
}
)glsl";

constexpr char icon_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec4 vertex_color;
layout(location = 2) in vec2 tile_position;
layout(location = 3) in float enchanted;
layout(location = 4) in vec2 atlas_position;
uniform mat4 projection;
out vec4 tint;
out vec2 tile;
out vec2 atlas_uv;
flat out float glint;
void main() {
    gl_Position = projection * vec4(position, 0.0, 1.0);
    tint = vertex_color;
    tile = tile_position;
    atlas_uv = atlas_position;
    glint = enchanted;
}
)glsl";

constexpr char icon_fragment[] = R"glsl(#version 330 core
in vec4 tint;
in vec2 tile;
in vec2 atlas_uv;
flat in float glint;
uniform sampler2D icon_atlas;
uniform bool use_icon_atlas;
uniform sampler2D glint_atlas;
uniform bool use_glint_atlas;
uniform float time1, time2;
layout(location = 0) out vec4 color;
void main() {
    vec4 texel = use_icon_atlas ? texture(icon_atlas, atlas_uv) : vec4(1.0);
    vec4 icon = tint * texel;
    if (icon.a <= 0.1) {
        discard;
    }
    vec3 rgb = icon.rgb;
    if (glint != 0.0 && use_glint_atlas) {
        const float c1 = cos(-0.872664625997165), s1 = sin(-0.872664625997165);
        const float c2 = cos(0.174532925199433), s2 = sin(0.174532925199433);
        const vec3 glint_tint = vec3(0.5, 0.25, 0.8) * 1.33;
        vec2 position = tile / 8.0;
        vec3 first = texture(glint_atlas, mat2(c1, -s1, s1, c1) * position - vec2(time1, 0.0)).rgb * glint_tint;
        vec3 second = texture(glint_atlas, mat2(c2, -s2, s2, c2) * position + vec2(time2, 0.0)).rgb * glint_tint;
        rgb = second * second + (first * first + icon.rgb);
    }
    color = vec4(rgb * icon.a, icon.a);
}
)glsl";

constexpr char arrow_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 vertex;
layout(location = 1) in vec2 uv;
uniform mat4 projection;
uniform mat4 model_view;
out vec2 texcoord;
void main() {
    texcoord = uv;
    gl_Position = projection * model_view * vec4(vertex, 0.0, 1.0);
}
)glsl";

// The original triangle mesh clips a tapered distance field with a rounded base.
constexpr char arrow_fragment[] = R"glsl(#version 330 core
in vec2 texcoord;
uniform vec2 dimensions;
uniform vec4 fill_color;
layout(location = 0) out vec4 color;
float arrow_distance(vec2 point) {
    float height = dimensions.y;
    float base_radius = dimensions.x * 0.5;
    vec2 offset = point - vec2(0.0, height * 0.5);
    vec2 segment = vec2(0.0, -height);
    float length_squared = dot(segment, segment);
    vec2 along = vec2(abs(dot(offset, vec2(segment.y, 0.0))), dot(offset, segment)) / length_squared;
    vec2 taper = vec2(sqrt(length_squared - base_radius * base_radius), -base_radius);
    float region = taper.x * along.y - taper.y * along.x;
    float squared = dot(along, along);
    if (region < 0.0) {
        return sqrt(length_squared * squared);
    }
    if (region > taper.x) {
        return sqrt(length_squared * (squared + 1.0 - 2.0 * along.y)) - base_radius;
    }
    return dot(taper, along);
}
void main() {
    float distance = arrow_distance((2.0 * texcoord - 1.0) * dimensions);
    float coverage = 1.0 - smoothstep(-1.0, 1.0, distance);
    float interior = 1.0 - smoothstep(-4.5 * 0.25, 0.0, distance);
    color = mix(vec4(0.0, 0.0, 0.0, coverage), fill_color, interior);
}
)glsl";

constexpr char composite_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D mask_texture;
uniform vec4 tint;
uniform float alpha_threshold;
layout(location = 0) out vec4 color;
void main() {
    vec4 sample_color = texture(mask_texture, mask_uv);
    if (alpha_threshold > 0.0 && sample_color.a <= alpha_threshold)
        discard;
    color = sample_color * tint;
}
)glsl";

template<class Function>
Function gl_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    // Some ICDs return small non-null sentinel values for missing functions.
    const auto number = reinterpret_cast<intptr_t>(address);
    if (number >= -1 && number <= 3) {
        return nullptr;
    }
    Function proc;
    static_assert(sizeof(address) == sizeof(proc));
    std::memcpy(&proc, &address, sizeof(proc));
    return proc;
}

using GetStringi = const GLubyte* (APIENTRY*)(GLenum, GLuint);

bool has_extension(GetStringi get_string, const char* extension) {
    if (!get_string) {
        return false;
    }
    GLint extensions = 0;
    glGetIntegerv(extension_count, &extensions);
    for (GLint index = 0; index < extensions; ++index) {
        const auto* name = reinterpret_cast<const char*>(get_string(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (name && std::strcmp(name, extension) == 0) {
            return true;
        }
    }
    return false;
}

bool supports_fixed_alpha_test(long major, long minor) {
    if (major < 3) {
        return major >= 1;
    }
    if (major > 3 || minor >= 2) {
        GLint profile = 0;
        glGetIntegerv(context_profile_mask, &profile);
        return (profile & compatibility_profile) != 0 ||
               (profile == 0 && has_extension(gl_proc<GetStringi>("glGetStringi"), "GL_ARB_compatibility"));
    }
    GLint flags = 0;
    glGetIntegerv(context_flags, &flags);
    return !(flags & forward_compatible) &&
           (minor == 0 || has_extension(gl_proc<GetStringi>("glGetStringi"), "GL_ARB_compatibility"));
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
    LOAD_GL(void, DetachShader, GLuint, GLuint)
    LOAD_GL(void, LinkProgram, GLuint)
    LOAD_GL(void, GetProgramiv, GLuint, GLenum, GLint*)
    LOAD_GL(void, DeleteProgram, GLuint)
    LOAD_GL(GLint, GetUniformLocation, GLuint, const char*)
    LOAD_GL(void, UseProgram, GLuint)
    LOAD_GL(void, UniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*)
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat)
    LOAD_GL(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, DeleteVertexArrays, GLsizei, const GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteBuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, GetBufferParameteriv, GLenum, GLenum, GLint*)
    LOAD_GL(void, BufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, const void*)
    LOAD_GL(void, BindBufferBase, GLenum, GLuint, GLuint)
    LOAD_GL(void, BindBufferRange, GLenum, GLuint, GLuint, std::ptrdiff_t, std::ptrdiff_t)
    LOAD_GL(void, GetIntegeri_v, GLenum, GLuint, GLint*)
    LOAD_GL(void, GetInteger64i_v, GLenum, GLuint, std::int64_t*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, VertexAttribDivisor, GLuint, GLuint)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
    LOAD_GL(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum)
    LOAD_GL(void, BlendEquationSeparate, GLenum, GLenum)
    LOAD_GL(void, Enablei, GLenum, GLuint)
    LOAD_GL(void, Disablei, GLenum, GLuint)
    LOAD_GL(GLboolean, IsEnabledi, GLenum, GLuint)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, GenFramebuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteFramebuffers, GLsizei, const GLuint*)
    LOAD_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)
    LOAD_GL(GLenum, CheckFramebufferStatus, GLenum)
    LOAD_GL(void, ClearBufferfv, GLenum, GLint, const GLfloat*)
    LOAD_GL(void, GenRenderbuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteRenderbuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindRenderbuffer, GLenum, GLuint)
    LOAD_GL(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei)
    LOAD_GL(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint)
    LOAD_GL(void, StencilMaskSeparate, GLenum, GLuint)
    LOAD_GL(void, StencilFuncSeparate, GLenum, GLenum, GLint, GLuint)
    LOAD_GL(void, StencilOpSeparate, GLenum, GLenum, GLenum, GLenum)
    LOAD_GL(void, ActiveTexture, GLenum)
    LOAD_GL(void, BindSampler, GLuint, GLuint)
#undef LOAD_GL

    using IndexedBlend = void (APIENTRY*)(GLuint, GLenum, GLenum, GLenum, GLenum);
    using IndexedEquation = void (APIENTRY*)(GLuint, GLenum, GLenum);
    using IndexedViewport = void (APIENTRY*)(GLuint, const GLfloat*);
    using IndexedFloatQuery = void (APIENTRY*)(GLenum, GLuint, GLfloat*);
    using IndexedScissor = void (APIENTRY*)(GLuint, const GLint*);
    IndexedBlend blend_indexed = nullptr;
    IndexedEquation equation_indexed = nullptr;
    IndexedViewport viewport_indexed = nullptr;
    IndexedFloatQuery get_float_indexed = nullptr;
    IndexedScissor scissor_indexed = nullptr;

    // Only the internal window compositor owns the bindings for a full frame.
    // A disengaged value leaves standalone calls independently scoped.
    mutable std::optional<GLuint> window_program;

    void use_program(GLuint program) const {
        if (window_program) {
            if (program && *window_program == program) return;
            window_program = program;
        }
        UseProgram(program);
    }

    explicit operator bool() const {
        return CreateShader && ShaderSource && CompileShader && GetShaderiv && DeleteShader &&
               CreateProgram && AttachShader && DetachShader && LinkProgram && GetProgramiv &&
               DeleteProgram && GetUniformLocation && UseProgram && UniformMatrix4fv &&
               Uniform1f && Uniform1i && Uniform2f && Uniform3f && Uniform4f &&
               GenVertexArrays && DeleteVertexArrays && BindVertexArray && GenBuffers && DeleteBuffers &&
               BindBuffer && BufferData && GetBufferParameteriv && BufferSubData && EnableVertexAttribArray &&
               VertexAttribPointer && VertexAttribDivisor && DrawElementsInstanced &&
               BlendFuncSeparate && BlendEquationSeparate &&
               Enablei && Disablei && IsEnabledi && BindFramebuffer && GenFramebuffers && DeleteFramebuffers &&
               FramebufferTexture2D && CheckFramebufferStatus && ClearBufferfv && ActiveTexture && BindSampler &&
               GenRenderbuffers && DeleteRenderbuffers && BindRenderbuffer && RenderbufferStorage &&
               FramebufferRenderbuffer && StencilMaskSeparate && StencilFuncSeparate && StencilOpSeparate;
    }

    bool bind_optional_blend() {
        GLint major = 0;
        glGetIntegerv(major_version, &major);
        if (major >= 4) {
            blend_indexed = gl_proc<IndexedBlend>("glBlendFuncSeparatei");
            equation_indexed = gl_proc<IndexedEquation>("glBlendEquationSeparatei");
            return blend_indexed && equation_indexed;
        }
        const auto get_string = gl_proc<GetStringi>("glGetStringi");
        if (!get_string) {
            return false;
        }
        if (has_extension(get_string, "GL_ARB_draw_buffers_blend")) {
            blend_indexed = gl_proc<IndexedBlend>("glBlendFuncSeparateiARB");
            equation_indexed = gl_proc<IndexedEquation>("glBlendEquationSeparateiARB");
            return blend_indexed && equation_indexed;
        }
        return true;
    }

    bool bind_optional_viewport(GLint major, GLint minor) {
        if (major > 4 || (major == 4 && minor >= 1) ||
            has_extension(gl_proc<GetStringi>("glGetStringi"), "GL_ARB_viewport_array")) {
            viewport_indexed = gl_proc<IndexedViewport>("glViewportIndexedfv");
            get_float_indexed = gl_proc<IndexedFloatQuery>("glGetFloati_v");
            scissor_indexed = gl_proc<IndexedScissor>("glScissorIndexedv");
            return viewport_indexed && get_float_indexed && scissor_indexed;
        }
        return true;
    }

    void set_viewport(GLint x, GLint y, GLsizei width, GLsizei height) const {
        if (viewport_indexed) {
            const GLfloat bounds[]{static_cast<GLfloat>(x), static_cast<GLfloat>(y),
                                   static_cast<GLfloat>(width), static_cast<GLfloat>(height)};
            viewport_indexed(0, bounds);
        } else {
            glViewport(x, y, width, height);
        }
    }

    void set_scissor_box(const std::array<GLint, 4>& box) const {
        if (scissor_indexed) {
            scissor_indexed(0, box.data());
        } else {
            glScissor(box[0], box[1], box[2], box[3]);
        }
    }

    void set_scissor_test(bool enabled) const {
        if (scissor_indexed) {
            (enabled ? Enablei : Disablei)(GL_SCISSOR_TEST, 0);
        } else {
            (enabled ? glEnable : glDisable)(GL_SCISSOR_TEST);
        }
    }

    void mask_blend(GLenum sr, GLenum dr, GLenum sa, GLenum da) const {
        if (blend_indexed) {
            blend_indexed(0, sr, dr, sa, da);
        } else {
            BlendFuncSeparate(sr, dr, sa, da);
        }
    }

    void mask_equation(GLenum rgb, GLenum alpha) const {
        if (equation_indexed) {
            equation_indexed(0, rgb, alpha);
        } else {
            BlendEquationSeparate(rgb, alpha);
        }
    }
};

struct VertexBindings {
    explicit VertexBindings(const Gl& api) : gl(api) {
        glGetIntegerv(vertex_array_binding, &vertex_array);
        glGetIntegerv(array_binding, &buffer);
    }
    ~VertexBindings() {
        gl.BindVertexArray(static_cast<GLuint>(vertex_array));
        gl.BindBuffer(array_buffer, static_cast<GLuint>(buffer));
    }
    const Gl& gl;
    GLint vertex_array = 0;
    GLint buffer = 0;
};

struct Bindings {
    explicit Bindings(const Gl& api) : gl(api) {
        if (gl.window_program) return;
        vertices.emplace(api);
        glGetIntegerv(current_program, &program);
    }
    ~Bindings() {
        if (vertices) gl.UseProgram(static_cast<GLuint>(program));
    }
    const Gl& gl;
    std::optional<VertexBindings> vertices;
    GLint program = 0;
};

struct ProgramVertexArrayBindings {
    explicit ProgramVertexArrayBindings(const Gl& api) : gl(api) {
        glGetIntegerv(current_program, &program);
        glGetIntegerv(vertex_array_binding, &vertex_array);
    }
    ~ProgramVertexArrayBindings() {
        gl.UseProgram(static_cast<GLuint>(program));
        gl.BindVertexArray(static_cast<GLuint>(vertex_array));
    }
    const Gl& gl;
    GLint program = 0;
    GLint vertex_array = 0;
};

struct BlendState {
    BlendState(const Gl& api, opendrip::HudBlendEquation mode, bool window_frame = false)
        : gl(api), mode(mode),
          tracked(window_frame && mode == opendrip::HudBlendEquation::inherit && opendrip::world_blend_tracked()) {
        if (tracked) {
            return;
        }
        enabled = gl.IsEnabledi(GL_BLEND, 0);
        glGetIntegerv(blend_src_rgb, &src_rgb);
        glGetIntegerv(blend_dst_rgb, &dst_rgb);
        glGetIntegerv(blend_src_alpha, &src_alpha);
        glGetIntegerv(blend_dst_alpha, &dst_alpha);
        if (mode == opendrip::HudBlendEquation::additive) {
            glGetIntegerv(blend_equation_rgb, &equation_rgb);
            glGetIntegerv(blend_equation_alpha, &equation_alpha);
            gl.mask_equation(add_equation, add_equation);
        }
    }
    ~BlendState() {
        if (tracked) {
            return;
        }
        gl.mask_blend(static_cast<GLenum>(src_rgb), static_cast<GLenum>(dst_rgb),
                      static_cast<GLenum>(src_alpha), static_cast<GLenum>(dst_alpha));
        if (mode == opendrip::HudBlendEquation::additive) {
            gl.mask_equation(static_cast<GLenum>(equation_rgb), static_cast<GLenum>(equation_alpha));
        }
        set_enabled(enabled == GL_TRUE);
    }

    void set_enabled(bool value) const {
        if (tracked) {
            opendrip::set_world_blend_enabled(value);
        } else if (value) {
            gl.Enablei(GL_BLEND, 0);
        } else {
            gl.Disablei(GL_BLEND, 0);
        }
    }

    void set_factors(GLenum source, GLenum destination) const {
        if (tracked) {
            opendrip::set_world_blend_function(source, destination);
        } else {
            gl.mask_blend(source, destination, source, destination);
        }
    }

    const Gl& gl;
    const opendrip::HudBlendEquation mode;
    const bool tracked;
    GLboolean enabled = GL_FALSE;
    GLint src_rgb = GL_ONE;
    GLint dst_rgb = GL_ZERO;
    GLint src_alpha = GL_ONE;
    GLint dst_alpha = GL_ZERO;
    GLint equation_rgb = add_equation;
    GLint equation_alpha = add_equation;
};

struct ColorState {
    // Standalone calls also isolate scissor, rasterizer discard and color logic operations.
    ColorState(const Gl& api, opendrip::HudScissor policy)
        : gl(api), scissor(policy == opendrip::HudScissor::suspend && glIsEnabled(GL_SCISSOR_TEST)),
          discard(policy == opendrip::HudScissor::suspend && glIsEnabled(rasterizer_discard)) {
        for (size_t index = 0; index < capabilities.size(); ++index) {
            const auto capability = capabilities[index];
            enabled[index] = (capability != GL_COLOR_LOGIC_OP || policy == opendrip::HudScissor::suspend) &&
                             glIsEnabled(capability);
            if (enabled[index]) {
                glDisable(capability);
            }
        }
        if (scissor) {
            gl.set_scissor_test(false);
        }
        if (discard) {
            glDisable(rasterizer_discard);
        }
    }

    ~ColorState() {
        for (size_t index = 0; index < capabilities.size(); ++index) {
            if (enabled[index]) {
                glEnable(capabilities[index]);
            }
        }
        if (scissor) {
            gl.set_scissor_test(true);
        }
        if (discard) {
            glEnable(rasterizer_discard);
        }
    }

    static constexpr std::array<GLenum, 4> capabilities{
        GL_DEPTH_TEST, GL_CULL_FACE, GL_STENCIL_TEST, GL_COLOR_LOGIC_OP,
    };
    const Gl& gl;
    const GLboolean scissor;
    const GLboolean discard;
    std::array<GLboolean, capabilities.size()> enabled{};
};

struct StencilFace {
    explicit StencilFace(bool back) {
        glGetIntegerv(back ? stencil_back_func : GL_STENCIL_FUNC, &function);
        glGetIntegerv(back ? stencil_back_ref : GL_STENCIL_REF, &reference);
        glGetIntegerv(back ? stencil_back_value_mask : GL_STENCIL_VALUE_MASK, &value_mask);
        glGetIntegerv(back ? stencil_back_writemask : GL_STENCIL_WRITEMASK, &write_mask);
        glGetIntegerv(back ? stencil_back_fail : GL_STENCIL_FAIL, &fail);
        glGetIntegerv(back ? stencil_back_depth_fail : GL_STENCIL_PASS_DEPTH_FAIL, &depth_fail);
        glGetIntegerv(back ? stencil_back_depth_pass : GL_STENCIL_PASS_DEPTH_PASS, &depth_pass);
    }

    void restore(const Gl& gl, GLenum side) const {
        gl.StencilFuncSeparate(side, static_cast<GLenum>(function), reference, static_cast<GLuint>(value_mask));
        gl.StencilMaskSeparate(side, static_cast<GLuint>(write_mask));
        gl.StencilOpSeparate(side, static_cast<GLenum>(fail), static_cast<GLenum>(depth_fail),
                             static_cast<GLenum>(depth_pass));
    }

    GLint function = GL_ALWAYS;
    GLint reference = 0;
    GLint value_mask = 0;
    GLint write_mask = 0;
    GLint fail = GL_KEEP;
    GLint depth_fail = GL_KEEP;
    GLint depth_pass = GL_KEEP;
};

struct StencilState {
    const Gl& gl;
    const StencilFace front{false};
    const StencilFace back{true};
    const GLboolean enabled = glIsEnabled(GL_STENCIL_TEST);
    bool keep = false;

    ~StencilState() {
        if (keep) {
            return;
        }
        front.restore(gl, GL_FRONT);
        back.restore(gl, GL_BACK);
        if (enabled) {
            glEnable(GL_STENCIL_TEST);
        } else {
            glDisable(GL_STENCIL_TEST);
        }
    }
};

struct DrawRegion {
    explicit DrawRegion(const Gl& api, bool save_read = false) : gl(api) {
        glGetIntegerv(draw_framebuffer_binding, &framebuffer);
        if (save_read) {
            glGetIntegerv(read_framebuffer_binding, &read_buffer.emplace());
        }
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        if (gl.get_float_indexed) {
            gl.get_float_indexed(GL_VIEWPORT, 0, indexed_viewport.data());
        }
    }
    // The window path already saved the host region and bound framebuffer 0.
    // Reuse that snapshot instead of querying the same bindings again.
    DrawRegion(const Gl& api, GLint draw_target, GLint read_target, const DrawRegion& host)
        : gl(api), framebuffer(draw_target), read_buffer(read_target), viewport(host.viewport),
          indexed_viewport(host.indexed_viewport) {}
    ~DrawRegion() {
        if (restore_on_exit) restore();
    }
    void restore_framebuffers() const {
        if (read_buffer && *read_buffer == framebuffer) {
            gl.BindFramebuffer(framebuffer_target, static_cast<GLuint>(framebuffer));
            return;
        }
        gl.BindFramebuffer(draw_framebuffer, static_cast<GLuint>(framebuffer));
        if (read_buffer) {
            gl.BindFramebuffer(read_framebuffer, static_cast<GLuint>(*read_buffer));
        }
    }
    void restore() const {
        restore_framebuffers();
        if (!restore_viewport) {
            return;
        }
        if (gl.viewport_indexed) {
            gl.viewport_indexed(0, indexed_viewport.data());
        } else {
            gl.set_viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        }
    }
    void finish() {
        restore();
        restore_on_exit = false;
    }
    const Gl& gl;
    GLint framebuffer = 0;
    std::optional<GLint> read_buffer;
    std::array<GLint, 4> viewport{};
    std::array<GLfloat, 4> indexed_viewport{};
    bool restore_viewport = true;
    bool restore_on_exit = true;
};

enum class HudSampler { texture_parameters, inherit };

struct HudTextureBinding {
    explicit HudTextureBinding(const Gl& api, GLuint index = hud_texture_unit,
                               HudSampler policy = HudSampler::texture_parameters,
                               opendrip::WorldRasterScope* textures = nullptr) : gl(api), index(index), textures(textures) {
        if (textures) {
            return;
        }
        glGetIntegerv(active_texture, &unit);
        gl.ActiveTexture(texture0 + index);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        if (policy == HudSampler::texture_parameters) {
            glGetIntegerv(sampler_binding, &sampler.emplace());
            gl.BindSampler(index, 0);
        }
    }
    ~HudTextureBinding() {
        if (textures) {
            return;
        }
        gl.ActiveTexture(texture0 + index);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
        if (sampler) {
            gl.BindSampler(index, static_cast<GLuint>(*sampler));
        }
        gl.ActiveTexture(static_cast<GLenum>(unit));
    }
    const Gl& gl;
    const GLuint index;
    opendrip::WorldRasterScope* const textures;
    GLint unit = texture0;
    GLint texture = 0;
    std::optional<GLint> sampler;
};

void bind_hud_source(opendrip::WorldRasterScope* textures, GLuint name) {
    if (textures) {
        textures->bind_source_texture(static_cast<int>(name));
    } else {
        glBindTexture(GL_TEXTURE_2D, name);
    }
}

bool fits_storage_limit(GLenum limit_name, GLint width, GLint height) {
    GLint limit = 0;
    glGetIntegerv(limit_name, &limit);
    return width > 0 && height > 0 && width <= limit && height <= limit;
}

void configure_color_texture(GLint filter) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
}

void define_color_storage(const Gl& gl, GLint width, GLint height, GLenum format) {
    GLint unpack = 0;
    glGetIntegerv(pixel_unpack_binding, &unpack);
    gl.BindBuffer(pixel_unpack_buffer, 0);
    const GLenum type = format == rgba16f ? GL_FLOAT : GL_UNSIGNED_BYTE;
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, GL_RGBA, type, nullptr);
    gl.BindBuffer(pixel_unpack_buffer, static_cast<GLuint>(unpack));
}

struct ColorTarget : opendrip::GlRenderTarget {
    void release(const Gl& gl) const {
        if (framebuffer) {
            gl.DeleteFramebuffers(1, &framebuffer);
        }
        if (texture) {
            glDeleteTextures(1, &texture);
        }
        if (auxiliary) {
            gl.DeleteRenderbuffers(1, &auxiliary);
        }
    }

    bool bind(const Gl& gl, GLint next_width, GLint next_height,
              GLenum format = GL_RGBA8, GLenum auxiliary_format = 0) {
        if (framebuffer && width == next_width && height == next_height) {
            gl.BindFramebuffer(draw_framebuffer, framebuffer);
            return true;
        }
        if (!fits_storage_limit(GL_MAX_TEXTURE_SIZE, next_width, next_height) ||
            (auxiliary_format && !fits_storage_limit(max_renderbuffer_size, next_width, next_height))) {
            return false;
        }
        ColorTarget next;
        gl.GenFramebuffers(1, &next.framebuffer);
        glGenTextures(1, &next.texture);
        if (!next.framebuffer || !next.texture) {
            next.release(gl);
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, next.texture);
        configure_color_texture(GL_NEAREST);
        define_color_storage(gl, next_width, next_height, format);
        gl.BindFramebuffer(draw_framebuffer, next.framebuffer);
        gl.FramebufferTexture2D(draw_framebuffer, color_attachment0, GL_TEXTURE_2D, next.texture, 0);
        if (auxiliary_format) {
            gl.GenRenderbuffers(1, &next.auxiliary);
            if (!next.auxiliary) {
                next.release(gl);
                return false;
            }
            GLint saved = 0;
            glGetIntegerv(renderbuffer_binding, &saved);
            gl.BindRenderbuffer(renderbuffer, next.auxiliary);
            gl.RenderbufferStorage(renderbuffer, auxiliary_format, next_width, next_height);
            gl.BindRenderbuffer(renderbuffer, static_cast<GLuint>(saved));
            const GLenum attachment = auxiliary_format == stencil_index8 ? stencil_attachment : depth_attachment;
            gl.FramebufferRenderbuffer(draw_framebuffer, attachment, renderbuffer, next.auxiliary);
        }
        glDrawBuffer(color_attachment0);
        if (gl.CheckFramebufferStatus(draw_framebuffer) != complete_framebuffer) {
            next.release(gl);
            return false;
        }
        next.width = next_width;
        next.height = next_height;
        release(gl);
        *this = next;
        return true;
    }
};

void select_frame_target(const Gl& gl, const opendrip::GlRenderTarget& target, bool window_frame) {
    gl.BindFramebuffer(framebuffer_target, target.framebuffer);
    if (!window_frame) {
        gl.set_viewport(0, 0, target.width, target.height);
    }
}

struct FrameTargets {
    std::array<const opendrip::GlRenderTarget*, OPENDRIP_HUD_SCENE_EFFECT> buffers;
    const opendrip::GlRenderTarget* scene_source;
    const opendrip::GlRenderTarget* mask;
    opendrip::GlTargetClear* window_clear = nullptr;

    const opendrip::GlRenderTarget& at(OpenDripHudLayer layer) const { return *buffers[layer - 1]; }
    bool window_frame() const { return window_clear != nullptr; }

    bool contains_framebuffer(GLuint framebuffer) const {
        return framebuffer && std::any_of(buffers.begin(), buffers.end(), [framebuffer](const auto* buffer) {
            return buffer->framebuffer == framebuffer;
        });
    }

    static FrameTargets shared(const opendrip::GlBlurWork& work, opendrip::GlTargetClear& clear) {
        using opendrip::SharedTarget;
        // Match the order of OpenDripHudLayer after PRESENT.
        return {{&work.shared_target(SharedTarget::hud_rows), &work.shared_target(SharedTarget::hud_elements),
                 &work.shared_target(SharedTarget::hud_foreground), &work.shared_target(SharedTarget::hud_combined),
                 &work.shared_target(SharedTarget::hud_blur_source), &work.shared_target(SharedTarget::hud_blur),
                 &work.shared_target(SharedTarget::hud_scene_effect)},
                 &work.shared_target(SharedTarget::hud_scene_source), &work.shared_target(SharedTarget::hud_mask), &clear};
    }
};

struct FrameLayers {
    // The public standalone frame path owns these half-size targets.
    std::array<ColorTarget, OPENDRIP_HUD_SCENE_EFFECT> buffers{};
    ColorTarget scene_source;
    ColorTarget mask;
    OpenDripHudFrameState state{};

    FrameTargets targets() const {
        FrameTargets view{{}, &scene_source, &mask};
        std::transform(buffers.begin(), buffers.end(), view.buffers.begin(), [](const auto& buffer) {
            return &buffer;
        });
        return view;
    }

    static GLenum auxiliary_format(OpenDripHudLayer layer) {
        return layer == OPENDRIP_HUD_SCENE_EFFECT || layer == OPENDRIP_HUD_BLUR
                   ? stencil_index8
                   : depth_component24;
    }

    void release(const Gl& gl) const {
        scene_source.release(gl);
        mask.release(gl);
        for (const auto& buffer : buffers) {
            buffer.release(gl);
        }
    }

    bool prepare(const Gl& gl, opendrip::GlBlurWork& work, GLint width, GLint height, opendrip::HudScissor scissor) {
        const bool same_size = buffers[0].width == width && buffers[0].height == height;
        if (same_size && work.matches_frame(width, height)) {
            return true;
        }
        const HudTextureBinding texture(gl);
        const auto prepare_work = [&] {
            const ColorState color(gl, scissor);
            return work.prepare_frame(width, height);
        };
        if (same_size) {
            return prepare_work();
        }
        FrameLayers next;
        const auto prepare_target = [&](ColorTarget& target, GLenum auxiliary) {
            if (!target.bind(gl, width, height, GL_RGBA8, auxiliary)) {
                return false;
            }
            clear(gl, auxiliary, scissor);
            return true;
        };
        for (size_t index = 0; index < buffers.size(); ++index) {
            const auto layer = static_cast<OpenDripHudLayer>(index + 1);
            if (!prepare_target(next.buffers[index], auxiliary_format(layer))) {
                next.release(gl);
                return false;
            }
        }
        if (!prepare_target(next.scene_source, depth_component24) || !prepare_target(next.mask, 0) || !prepare_work()) {
            next.release(gl);
            return false;
        }
        next.state = state;
        release(gl);
        *this = next;
        return true;
    }

    static void clear(const Gl& gl, GLenum format, opendrip::HudScissor scissor,
                      opendrip::GlTargetClear* window_clear = nullptr) {
        if (window_clear) {
            window_clear->clear(format);
            return;
        }
        const ColorState color(gl, scissor);
        constexpr float transparent[4]{};
        gl.ClearBufferfv(GL_COLOR, 0, transparent);
        if (format == depth_component24) {
            constexpr float far_plane = 1.0f;
            gl.ClearBufferfv(GL_DEPTH, 0, &far_plane);
        } else if (format == stencil_index8) {
            glClear(GL_STENCIL_BUFFER_BIT);
        }
    }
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

GLuint link_program(const Gl& gl, std::initializer_list<GLuint> shaders) {
    GLuint program = gl.CreateProgram();
    if (program) {
        for (const auto shader : shaders) {
            gl.AttachShader(program, shader);
        }
        gl.LinkProgram(program);
        GLint linked = GL_FALSE;
        gl.GetProgramiv(program, link_status, &linked);
        for (const auto shader : shaders) {
            gl.DetachShader(program, shader);
        }
        if (!linked) {
            gl.DeleteProgram(program);
            program = 0;
        }
    }
    return program;
}

GLuint make_program(const Gl& gl, const char* vertex_source, const char* fragment_source) {
    const GLuint vertex = compile(gl, vertex_shader, vertex_source);
    if (!vertex) {
        return 0;
    }
    const GLuint fragment = compile(gl, fragment_shader, fragment_source);
    if (!fragment) {
        gl.DeleteShader(vertex);
        return 0;
    }
    const GLuint program = link_program(gl, {vertex, fragment});
    gl.DeleteShader(fragment);
    gl.DeleteShader(vertex);
    return program;
}

GLuint make_compute_program(const Gl& gl, const char* source) {
    const GLuint shader = compile(gl, compute_shader, source);
    if (!shader) {
        return 0;
    }
    const GLuint program = link_program(gl, {shader});
    gl.DeleteShader(shader);
    return program;
}

bool store(const Gl& gl, GLenum target, GLuint name, GLsizei size, const void* data, GLenum usage) {
    gl.BindBuffer(target, name);
    gl.BufferData(target, size, data, usage);
    GLint stored = 0;
    gl.GetBufferParameteriv(target, buffer_size, &stored);
    return stored == size;
}

void attribute(const Gl& gl, GLuint index, GLint size, GLsizei stride, uintptr_t offset) {
    gl.EnableVertexAttribArray(index);
    gl.VertexAttribPointer(index, size, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset));
    if (stride == instance_stride) {
        gl.VertexAttribDivisor(index, 1);
    }
}

void upload_matrix(const Gl& gl, GLint location, const double* input) {
    std::array<GLfloat, 16> matrix;
    std::transform(input, input + matrix.size(), matrix.begin(), [](double x) {
        return static_cast<GLfloat>(x);
    });
    gl.UniformMatrix4fv(location, 1, GL_FALSE, matrix.data());
}

struct HudIndexedMesh {
    template<std::size_t Vertices, std::size_t Indices>
    bool initialize(const Gl& gl, const char* vertex_shader, const char* fragment_shader,
                    const std::array<GLfloat, Vertices>& vertices, const std::array<GLushort, Indices>& indices,
                    bool has_uv = false) {
        if (program) {
            return true;
        }
        program = make_program(gl, vertex_shader, fragment_shader);
        if (!program) {
            return false;
        }
        gl.GenVertexArrays(1, &vao);
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        if (vao) {
            gl.BindVertexArray(vao);
        }
        if (!vao || !buffers[0] || !buffers[1] ||
            !store(gl, array_buffer, buffers[0], sizeof(vertices), vertices.data(), static_draw) ||
            !store(gl, element_buffer, buffers[1], sizeof(indices), indices.data(), static_draw)) {
            release(gl);
            *this = {};
            return false;
        }
        const GLsizei stride = has_uv ? 4 * sizeof(GLfloat) : 0;
        attribute(gl, 0, 2, stride, 0);
        if (has_uv) {
            attribute(gl, 1, 2, stride, 2 * sizeof(GLfloat));
        }
        return true;
    }

    void release(const Gl& gl) const {
        if (program) {
            gl.DeleteProgram(program);
            gl.DeleteVertexArrays(1, &vao);
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
    }

    GLuint program = 0;
    GLuint vao = 0;
    std::array<GLuint, 2> buffers{};
};

struct HudEquipmentVertex {
    float x, y;
    OpenDripHudColor color;
    float u, v, glint;
    float atlas_u, atlas_v;
};

struct HudIconMesh {
    bool initialize(const Gl& gl) {
        if (program) {
            return true;
        }
        program = make_program(gl, icon_vertex, icon_fragment);
        if (!program) {
            return false;
        }
        projection = gl.GetUniformLocation(program, "projection");
        icon_atlas = gl.GetUniformLocation(program, "icon_atlas");
        icon_enabled = gl.GetUniformLocation(program, "use_icon_atlas");
        glint_atlas = gl.GetUniformLocation(program, "glint_atlas");
        glint_enabled = gl.GetUniformLocation(program, "use_glint_atlas");
        time1 = gl.GetUniformLocation(program, "time1");
        time2 = gl.GetUniformLocation(program, "time2");
        gl.GenVertexArrays(1, &vao);
        gl.GenBuffers(1, &buffer);
        if (projection < 0 || icon_atlas < 0 || icon_enabled < 0 || glint_atlas < 0 || glint_enabled < 0 ||
            time1 < 0 || time2 < 0 || !vao || !buffer) {
            release(gl);
            *this = {};
            return false;
        }
        gl.BindVertexArray(vao);
        gl.BindBuffer(array_buffer, buffer);
        constexpr GLsizei stride = sizeof(HudEquipmentVertex);
        attribute(gl, 0, 2, stride, offsetof(HudEquipmentVertex, x));
        attribute(gl, 1, 4, stride, offsetof(HudEquipmentVertex, color));
        attribute(gl, 2, 2, stride, offsetof(HudEquipmentVertex, u));
        attribute(gl, 3, 1, stride, offsetof(HudEquipmentVertex, glint));
        attribute(gl, 4, 2, stride, offsetof(HudEquipmentVertex, atlas_u));
        return true;
    }

    bool upload_vertices(const Gl& gl, const std::vector<HudEquipmentVertex>& vertices) {
        const auto bytes = static_cast<GLsizei>(vertices.size() * sizeof(HudEquipmentVertex));
        if (bytes > vertex_capacity) {
            if (!store(gl, array_buffer, buffer, bytes, vertices.data(), dynamic_draw)) {
                return false;
            }
            vertex_capacity = bytes;
            return true;
        }
        gl.BindBuffer(array_buffer, buffer);
        gl.BufferSubData(array_buffer, 0, bytes, vertices.data());
        return true;
    }

    void release(const Gl& gl) const {
        if (vao) {
            gl.DeleteVertexArrays(1, &vao);
        }
        if (buffer) {
            gl.DeleteBuffers(1, &buffer);
        }
        if (program) {
            gl.DeleteProgram(program);
        }
    }

    GLuint program = 0;
    GLuint vao = 0;
    GLuint buffer = 0;
    GLsizei vertex_capacity = 0;
    GLint projection = -1, icon_atlas = -1, icon_enabled = -1;
    GLint glint_atlas = -1, glint_enabled = -1, time1 = -1, time2 = -1;
};

struct HudFontVertex {
    float x, y, u, v;
    std::array<float, 3> rgb;
    float linear_coverage, thickness;
    float wave = 0.0f;
};

struct CachedFontVertex {
    float x, y, u, v;
};

enum class HudFontAtlas { icons, text };
constexpr std::array<float, 3> white_wave{1.0f, 1.0f, 1.0f};

struct HudTextAtlasLayout {
    opendrip::FontAtlasView source;
    int width, height;

    std::array<int, 2> origin(std::size_t index) const {
        const auto& glyph = opendrip::sdf_text_atlas::glyphs[index];
        return source ? std::array{glyph.atlas_x, glyph.atlas_y} : opendrip::sdf_text_atlas::glyph_origin(index);
    }
};

const HudTextAtlasLayout& hud_text_atlas_layout() {
    static const auto layout = [] {
        if (const auto source = opendrip::sdf_text_atlas::hud_msdf_source()) {
            return HudTextAtlasLayout{source, static_cast<int>(source.width), static_cast<int>(source.height)};
        }
        return HudTextAtlasLayout{{}, opendrip::sdf_text_atlas::atlas_width, opendrip::sdf_text_atlas::atlas_height};
    }();
    return layout;
}

struct HudFontUniforms {
    bool locate(const Gl& gl, GLuint program, bool immediate = false) {
        projection = gl.GetUniformLocation(program, "projection");
        scale = gl.GetUniformLocation(program, "scale");
        shadow = gl.GetUniformLocation(program, "shadow");
        atlas = gl.GetUniformLocation(program, "atlas");
        multichannel_atlas = gl.GetUniformLocation(program, "multichannel_atlas");
        minimum_alpha = gl.GetUniformLocation(program, "minimum_alpha");
        wave_base_color = gl.GetUniformLocation(program, "wave_base_color");
        if (immediate) {
            translation = gl.GetUniformLocation(program, "translation");
            glyph_scale = gl.GetUniformLocation(program, "glyph_scale");
            cached_style = gl.GetUniformLocation(program, "cached_style");
        }
        return projection >= 0 && scale >= 0 && shadow >= 0 && atlas >= 0 && minimum_alpha >= 0 &&
               wave_base_color >= 0 && multichannel_atlas >= 0 &&
               (!immediate || (translation >= 0 && glyph_scale >= 0 && cached_style >= 0));
    }

    void upload(const Gl& gl, const double* transform, float multiplier,
                bool multichannel, bool draw_shadow, float cutoff, const std::array<float, 3>& wave_color) const {
        gl.Uniform1i(atlas, hud_texture_unit);
        gl.Uniform1i(multichannel_atlas, multichannel);
        gl.Uniform1f(scale, multiplier);
        gl.Uniform1i(shadow, draw_shadow);
        gl.Uniform1f(minimum_alpha, cutoff);
        gl.Uniform3f(wave_base_color, wave_color[0], wave_color[1], wave_color[2]);
        upload_matrix(gl, projection, transform);
    }

    GLint projection = -1, scale = -1, shadow = -1, atlas = -1, minimum_alpha = -1;
    GLint wave_base_color = -1, multichannel_atlas = -1;
    GLint translation = -1, glyph_scale = -1, cached_style = -1;
};

struct HudFontMesh {
    bool initialize(const Gl& gl) {
        if (program) {
            return true;
        }
        program = make_program(gl, opendrip::hud_font_immediate_vertex, opendrip::hud_font_fragment);
        if (!program) {
            return false;
        }
        gl.GenVertexArrays(1, &vao);
        gl.GenBuffers(1, &buffer);
        if (!vao || !buffer || !uniforms.locate(gl, program, true)) {
            release(gl);
            *this = {};
            return false;
        }
        gl.BindVertexArray(vao);
        gl.BindBuffer(array_buffer, buffer);
        constexpr GLsizei stride = sizeof(HudFontVertex);
        attribute(gl, 0, 2, stride, offsetof(HudFontVertex, x));
        attribute(gl, 1, 2, stride, offsetof(HudFontVertex, u));
        attribute(gl, 2, 3, stride, offsetof(HudFontVertex, rgb));
        attribute(gl, 3, 2, stride, offsetof(HudFontVertex, linear_coverage));
        attribute(gl, 4, 1, stride, offsetof(HudFontVertex, wave));
        return true;
    }

    bool prepare_icon_atlas(const Gl& gl) {
        if (icon_texture) {
            return true;
        }
        if (const auto source = opendrip::hud_icon_msdf_source()) {
            return prepare_msdf_atlas(gl, icon_texture, source);
        }
        const auto pixels = opendrip::make_hud_icon_atlas();
        constexpr auto size = opendrip::hud_icon_atlas_size;
        const HudTextureBinding texture(gl, opendrip::sdf_text_atlas::upload_unit, HudSampler::inherit);
        return upload_atlas(gl, icon_texture, pixels.data(), size, size, r8, GL_RED);
    }

    static bool prepare_msdf_atlas(const Gl& gl, GLuint& texture, const opendrip::FontAtlasView& source) {
        if (texture) {
            return true;
        }
        const HudTextureBinding binding(gl, opendrip::sdf_text_atlas::upload_unit, HudSampler::inherit);
        return upload_atlas(gl, texture, source.rgba, static_cast<GLsizei>(source.width),
                            static_cast<GLsizei>(source.height), GL_RGBA8, GL_RGBA);
    }

    static bool upload_atlas(const Gl& gl, GLuint& texture, const void* pixels,
                             GLsizei width, GLsizei height, GLint storage, GLenum channels) {
        glGenTextures(1, &texture);
        if (!texture) {
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
        {
            const opendrip::TextureUnpack unpack(gl.BindBuffer);
            glTexImage2D(GL_TEXTURE_2D, 0, storage, width, height, 0, channels, GL_UNSIGNED_BYTE, pixels);
        }
        GLint stored_width = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &stored_width);
        if (stored_width != width) {
            glDeleteTextures(1, &texture);
            texture = 0;
            return false;
        }
        return true;
    }

    bool upload_vertices(const Gl& gl, const std::vector<HudFontVertex>& vertices) {
        const auto bytes = static_cast<GLsizei>(vertices.size() * sizeof(HudFontVertex));
        if (bytes > vertex_capacity) {
            if (!store(gl, array_buffer, buffer, bytes, vertices.data(), dynamic_draw)) {
                return false;
            }
            vertex_capacity = bytes;
            return true;
        }
        gl.BindBuffer(array_buffer, buffer);
        gl.BufferSubData(array_buffer, 0, bytes, vertices.data());
        return true;
    }

    void release(const Gl& gl) const {
        if (icon_texture) {
            glDeleteTextures(1, &icon_texture);
        }
        if (text_texture) {
            glDeleteTextures(1, &text_texture);
        }
        if (vao) {
            gl.DeleteVertexArrays(1, &vao);
        }
        if (buffer) {
            gl.DeleteBuffers(1, &buffer);
        }
        if (program) {
            gl.DeleteProgram(program);
        }
    }

    GLuint program = 0;
    GLuint vao = 0;
    GLuint buffer = 0;
    GLuint icon_texture = 0;
    GLuint text_texture = 0;
    GLsizei vertex_capacity = 0;
    HudFontUniforms uniforms;
};

constexpr std::array<GLuint, 3> hud_glyph_storage_slots{0, 1, 2};

struct HudFontGpu {
    static bool available(const Gl& gl) {
        return gl.BindBufferBase && gl.BindBufferRange && gl.GetIntegeri_v && gl.GetInteger64i_v &&
               gl.DispatchCompute && gl.MemoryBarrier;
    }

    bool initialize(const Gl& gl) {
        if (attempted) {
            return ready;
        }
        attempted = true;
        compute = make_compute_program(gl, opendrip::hud_glyph_compute);
        draw = make_program(gl, opendrip::hud_glyph_vertex, opendrip::hud_font_fragment);
        if (!compute || !draw || !draw_uniforms.locate(gl, draw)) {
            return false;
        }
        count_uniform = gl.GetUniformLocation(compute, "glyphCount");
        base_instance = gl.GetUniformLocation(draw, "baseInstance");
        constexpr std::array names{"fontPadding", "fontHeight", "fontImageSize", "imageWidth", "imageHeight"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            compute_uniforms[i] = gl.GetUniformLocation(compute, names[i]);
        }
        if (count_uniform < 0 || base_instance < 0 || std::any_of(compute_uniforms.begin(), compute_uniforms.end(),
                                              [](GLint location) { return location < 0; })) {
            return false;
        }

        gl.GenVertexArrays(1, &vao);
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        if (!vao || std::find(buffers.begin(), buffers.end(), 0u) != buffers.end()) {
            return false;
        }
        gl.BindVertexArray(vao);
        constexpr auto& indices = opendrip::hud_glyph_indices;
        if (!store(gl, element_buffer, buffers[3], sizeof(indices), indices.data(), static_draw)) {
            return false;
        }

        const auto& layout = hud_text_atlas_layout();
        gl.use_program(compute);
        const std::array<float, 5> constant_uniforms{
            opendrip::sdf_text_atlas::font_padding, 155.0f, opendrip::world_glyph_base_size,
            static_cast<float>(layout.width), static_cast<float>(layout.height)};
        for (std::size_t i = 0; i < constant_uniforms.size(); ++i) {
            gl.Uniform1f(compute_uniforms[i], constant_uniforms[i]);
        }
        std::array<opendrip::HudGlyphMetric, 256> metrics{};
        for (std::size_t i = 0; i < std::size(opendrip::sdf_text_atlas::glyphs); ++i) {
            const auto& glyph = opendrip::sdf_text_atlas::glyphs[i];
            const auto [x, y] = layout.origin(i);
            // The pen is already positioned by CPU byte traversal before compute.
            metrics[glyph.symbol] = {x, y, glyph.width, glyph.height, glyph.x_offset, glyph.y_offset, 0, 0};
        }
        constexpr std::size_t capacity = opendrip::hud_text_batch_capacity + 1;
        ready = store(gl, opendrip::shader_storage, buffers[0], sizeof(metrics), metrics.data(), dynamic_draw) &&
                store(gl, opendrip::shader_storage, buffers[1], capacity * sizeof(opendrip::HudGlyphInput),
                      nullptr, dynamic_draw) &&
                store(gl, opendrip::shader_storage, buffers[2], capacity * opendrip::hud_glyph_output_size,
                      nullptr, dynamic_draw);
        return ready;
    }

    void dispatch(const Gl& gl, const std::vector<opendrip::HudGlyphInput>& glyphs) const {
        const auto count = static_cast<GLsizei>(glyphs.size());
        gl.BindBuffer(opendrip::shader_storage, buffers[1]);
        gl.BufferSubData(opendrip::shader_storage, 0, count * sizeof(opendrip::HudGlyphInput), glyphs.data());
        for (const auto slot : hud_glyph_storage_slots) {
            gl.BindBufferBase(opendrip::shader_storage, slot, buffers[slot]);
        }
        gl.use_program(compute);
        gl.Uniform1i(count_uniform, count);
        constexpr auto group = opendrip::hud_glyph_group_size;
        gl.DispatchCompute((static_cast<GLuint>(count) + group - 1) / group, 1, 1);
        gl.MemoryBarrier(shader_storage_barrier);
    }

    void release(const Gl& gl) const {
        if (std::any_of(buffers.begin(), buffers.end(), [](GLuint buffer) { return buffer != 0; })) {
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
        if (vao) {
            gl.DeleteVertexArrays(1, &vao);
        }
        if (compute) {
            gl.DeleteProgram(compute);
        }
        if (draw) {
            gl.DeleteProgram(draw);
        }
    }

    bool attempted = false, ready = false;
    GLuint compute = 0, draw = 0, vao = 0;
    std::array<GLuint, 4> buffers{};
    GLint count_uniform = -1;
    GLint base_instance = -1;
    std::array<GLint, 5> compute_uniforms{};
    HudFontUniforms draw_uniforms;
};

}

namespace opendrip {

bool fixed_alpha_test_available() {
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    if (!version) {
        return false;
    }
    char* minor_start = nullptr;
    const auto major = std::strtol(version, &minor_start, 10);
    const auto minor = *minor_start == '.' ? std::strtol(minor_start + 1, nullptr, 10) : 0;
    return supports_fixed_alpha_test(major, minor);
}

LegacyAlphaPause::LegacyAlphaPause(bool available)
    : available_(available), enabled_(available && glIsEnabled(GL_ALPHA_TEST)) {
    if (available_) {
        glGetIntegerv(GL_ALPHA_TEST_FUNC, &comparison_);
        glGetFloatv(GL_ALPHA_TEST_REF, &reference_);
        if (enabled_) {
            glDisable(GL_ALPHA_TEST);
        }
    }
}

LegacyAlphaPause::~LegacyAlphaPause() {
    if (available_) {
        glAlphaFunc(static_cast<GLenum>(comparison_), reference_);
        (enabled_ ? glEnable : glDisable)(GL_ALPHA_TEST);
    }
}

}

struct ImmediateTextKey {
    std::string_view bytes;
    std::uint32_t argb;
    bool panel;
};

struct ImmediateTextGeometry {
    explicit ImmediateTextGeometry(const Gl& api, const ImmediateTextKey& key)
        : gl(api), bytes(key.bytes), panel(key.panel) {}
    ~ImmediateTextGeometry() {
        if (vao) gl.DeleteVertexArrays(1, &vao);
        if (vertex_buffer) gl.DeleteBuffers(1, &vertex_buffer);
    }
    ImmediateTextGeometry(const ImmediateTextGeometry&) = delete;
    ImmediateTextGeometry& operator=(const ImmediateTextGeometry&) = delete;

    const Gl& gl;
    std::string bytes;
    bool panel;
    GLuint vao = 0;
    GLuint vertex_buffer = 0;
    GLuint bound_color = 0;
    GLsizei index_count = 0;
    std::size_t glyph_count = 0;
};

struct ImmediateTextCacheEntry {
    static constexpr unsigned lifetime = 100;
    std::shared_ptr<ImmediateTextGeometry> geometry;
    std::uint32_t argb = 0;
    GLuint color_buffer = 0;
    std::uint64_t last_use = 0;
    unsigned remaining = lifetime;

    void release(const Gl& gl) const {
        if (geometry->bound_color == color_buffer) geometry->bound_color = 0;
        if (color_buffer) gl.DeleteBuffers(1, &color_buffer);
    }
};

struct OpenDripHudGl {
    explicit OpenDripHudGl(HGLRC current) : context(current) {}

    bool initialize() {
        if (!gl) {
            return false;
        }
        program = make_program(gl, rectangle_vertex, rectangle_fragment);
        if (!program || !gl.bind_optional_blend()) {
            return false;
        }
        GLint major = 0;
        GLint minor = 0;
        glGetIntegerv(major_version, &major);
        glGetIntegerv(minor_version, &minor);
        if (!gl.bind_optional_viewport(major, minor)) {
            return false;
        }
        batched_text = major > 4 || (major == 4 && minor >= 3);
        compatibility = supports_fixed_alpha_test(major, minor);
        projection_location = gl.GetUniformLocation(program, "projection");
        model_location = gl.GetUniformLocation(program, "model_view");
        edge_location = gl.GetUniformLocation(program, "edge_width");
        gl.GenVertexArrays(1, &vao);
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        if (projection_location < 0 || model_location < 0 || edge_location < 0 ||
            !vao || !buffers[0] || !buffers[1] || !buffers[2]) {
            return false;
        }
        const VertexBindings saved(gl);
        gl.BindVertexArray(vao);
        const auto& quad = opendrip::screen_strip::vertices;
        const auto& indices = opendrip::screen_strip::indices;
        if (!store(gl, element_buffer, buffers[0], sizeof(indices), indices.data(), static_draw) ||
            !store(gl, array_buffer, buffers[1], sizeof(quad), quad.data(), static_draw)) {
            return false;
        }
        attribute(gl, 0, 2, 16, 0);
        attribute(gl, 1, 2, 16, 8);
        if (!store(gl, array_buffer, buffers[2], instance_stride * instance_capacity, nullptr, dynamic_draw)) {
            return false;
        }
        constexpr std::array<GLint, 9> sizes{4, 4, 4, 4, 2, 4, 4, 4, 1};
        constexpr std::array<uintptr_t, 9> offsets{0, 16, 32, 48, 64, 72, 88, 104, 120};
        for (GLuint index = 0; index < sizes.size(); ++index) {
            attribute(gl, index + 2, sizes[index], instance_stride, offsets[index]);
        }
        return true;
    }

    void release() {
        for (const auto& item : immediate_text_cache) {
            item.second.release(gl);
        }
        immediate_text_cache.clear();
        if (immediate_indices) gl.DeleteBuffers(1, &immediate_indices);
        mask_target.release(gl);
        frame_layers.release(gl);
        icons.release(gl);
        font.release(gl);
        font_gpu.release(gl);
        lines.release(gl);
        arrow_mesh.release(gl);
        if (immediate_rectangle) {
            gl.DeleteProgram(immediate_rectangle);
        }
        if (rounded_list_edge) {
            gl.DeleteProgram(rounded_list_edge);
        }
        if (blur) {
            gl.DeleteProgram(blur);
        }
        if (composite) {
            gl.DeleteProgram(composite);
        }
        if (vao) {
            gl.DeleteVertexArrays(1, &vao);
        }
        if (buffers[0] || buffers[1] || buffers[2]) {
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
        if (program) {
            gl.DeleteProgram(program);
        }
    }

    bool initialize_composite() {
        if (!composite) {
            composite = make_program(gl, opendrip::screen_strip::vertex_shader, composite_fragment);
            if (composite) {
                composite_mask = gl.GetUniformLocation(composite, "mask_texture");
                composite_reverse = gl.GetUniformLocation(composite, "reverse_strip_y");
                composite_tint = gl.GetUniformLocation(composite, "tint");
                composite_threshold = gl.GetUniformLocation(composite, "alpha_threshold");
            }
        }
        return composite != 0;
    }

    bool initialize_immediate_rectangle() {
        if (!immediate_rectangle) {
            immediate_rectangle = make_program(gl, immediate_rectangle_vertex, immediate_rectangle_fragment);
            if (immediate_rectangle) {
                immediate_projection = gl.GetUniformLocation(immediate_rectangle, "projection");
                immediate_model = gl.GetUniformLocation(immediate_rectangle, "model_view");
                immediate_half_extent = gl.GetUniformLocation(immediate_rectangle, "half_extent");
                immediate_radii = gl.GetUniformLocation(immediate_rectangle, "radii");
                immediate_fill = gl.GetUniformLocation(immediate_rectangle, "frag_color");
                immediate_outline = gl.GetUniformLocation(immediate_rectangle, "outline_color");
                immediate_width = gl.GetUniformLocation(immediate_rectangle, "outline_width");
                immediate_wave_direction = gl.GetUniformLocation(immediate_rectangle, "wave_direction");
                immediate_wave_color = gl.GetUniformLocation(immediate_rectangle, "wave_color");
                immediate_wave_offset = gl.GetUniformLocation(immediate_rectangle, "wave_offset");
                immediate_wave_height = gl.GetUniformLocation(immediate_rectangle, "wave_height");
            }
        }
        return immediate_rectangle != 0;
    }

    bool prepare_text_atlas() {
        if (const auto& source = hud_text_atlas_layout().source) {
            return HudFontMesh::prepare_msdf_atlas(gl, font.text_texture, source);
        }
        return text_atlas.prepare(gl.ActiveTexture, gl.BindBuffer);
    }

    bool window_frame_active() const {
        return active_frame_targets && active_frame_targets->window_frame();
    }

    void set_hud_alpha_test(bool enabled) const {
        if (!runtime_legacy_alpha) {
            return;
        }
        if (opendrip::world_alpha_tracked()) {
            opendrip::set_world_alpha_test(enabled);
            if (enabled) {
                opendrip::set_world_alpha_function(GL_GREATER, 0.1f);
            }
            return;
        }
        if (enabled) {
            glAlphaFunc(GL_GREATER, 0.1f);
            glEnable(GL_ALPHA_TEST);
        } else {
            glDisable(GL_ALPHA_TEST);
        }
    }

    HGLRC context;
    bool batched_text = false;
    bool compatibility = false;
    bool runtime_legacy_alpha = false;
    Gl gl;
    GLuint vao = 0;
    GLuint program = 0;
    GLuint immediate_rectangle = 0;
    GLint immediate_projection = -1, immediate_model = -1, immediate_half_extent = -1, immediate_radii = -1;
    GLint immediate_fill = -1, immediate_outline = -1, immediate_width = -1;
    GLint immediate_wave_direction = -1, immediate_wave_color = -1, immediate_wave_offset = -1, immediate_wave_height = -1;
    HudIndexedMesh lines;
    HudIndexedMesh arrow_mesh;
    GLuint rounded_list_edge = 0;
    GLuint composite = 0;
    GLint composite_mask = -1, composite_reverse = -1, composite_tint = -1, composite_threshold = -1;
    mutable bool composite_constants_set = false;
    mutable bool composite_values_valid = false;
    mutable std::array<GLfloat, 4> composite_tint_value{};
    mutable GLfloat composite_threshold_value = 0.0f;
    GLuint blur = 0;
    GLint blur_scene = -1, blur_reverse = -1, blur_scale = -1, blur_level = -1, blur_kernel = -1;
    ColorTarget mask_target;
    opendrip::GlBlurWork blur_work;
    FrameLayers frame_layers;
    const FrameTargets* active_frame_targets = nullptr;
    HudIconMesh icons;
    opendrip::EquipmentIconAtlas equipment_icon_atlas;
    opendrip::EquipmentGlintAtlas equipment_glint_atlas;
    // Per-renderer scratch storage preserves capacity across text refreshes.
    std::vector<opendrip::HudGlyphInput> glyph_scratch;
    std::vector<HudFontVertex> font_vertex_scratch;
    std::vector<CachedFontVertex> immediate_vertex_scratch;
    std::vector<std::array<float, 4>> immediate_color_scratch;
    std::vector<GLsizei> immediate_prefix_scratch;
    std::vector<opendrip::HudFontTextFragment> caption_fragment_scratch;
    std::vector<HudEquipmentVertex> equipment_vertex_scratch;
    std::unordered_multimap<std::uint64_t, ImmediateTextCacheEntry> immediate_text_cache;
    GLuint immediate_indices = 0;
    std::size_t immediate_text_bytes = 0;
    std::uint64_t immediate_text_cache_clock = 0;
    std::size_t immediate_text_cache_hits = 0;
    std::size_t immediate_text_cache_misses = 0;
    std::size_t immediate_text_cache_uploads = 0;
    std::size_t immediate_color_uploads = 0;
    HudFontMesh font;
    HudFontGpu font_gpu;
    opendrip::sdf_text_atlas::SharedTexture text_atlas;
    std::array<GLuint, 3> buffers{};
    GLint projection_location = -1;
    GLint model_location = -1;
    GLint edge_location = -1;
};

namespace {

struct DrawContext {
    const OpenDripHudGl& renderer;
    const double* projection;
    float edge_width;
    const BlendState& blend;
};

int enable_blend(void* context) {
    static_cast<DrawContext*>(context)->blend.set_enabled(true);
    return 1;
}

int blend_function(void* context, uint32_t source, uint32_t destination) {
    static_cast<DrawContext*>(context)->blend.set_factors(source, destination);
    return 1;
}

int submit_rectangles(void* context, const OpenDripHudRectangles* batch) {
    if (batch->instance_count > instance_capacity) {
        return 0;
    }
    const auto& state = *static_cast<DrawContext*>(context);
    const auto& renderer = state.renderer;
    const auto& gl = renderer.gl;
    gl.use_program(renderer.program);
    upload_matrix(gl, renderer.projection_location, state.projection);
    upload_matrix(gl, renderer.model_location, batch->model_view);
    gl.Uniform1f(renderer.edge_location, state.edge_width);
    gl.BindVertexArray(renderer.vao);
    gl.BindBuffer(batch->buffer_target, renderer.buffers[2]);
    gl.BufferSubData(batch->buffer_target, 0, static_cast<std::ptrdiff_t>(batch->byte_count), batch->instances);
    gl.DrawElementsInstanced(batch->primitive, static_cast<GLsizei>(batch->index_count), batch->index_type,
                             nullptr, static_cast<GLsizei>(batch->instance_count));
    return 1;
}

void submit_immediate_rectangles(const OpenDripHudGl& renderer, const opendrip::HudImmediateRectangle* rectangles,
                                 size_t count, const double* projection, const double* model) {
    const auto& gl = renderer.gl;
    const GLuint program = renderer.immediate_rectangle;
    gl.use_program(program);
    gl.BindVertexArray(renderer.vao);
    upload_matrix(gl, renderer.immediate_projection, projection);
    const GLint model_uniform = renderer.immediate_model;
    const GLint half_extent_uniform = renderer.immediate_half_extent;
    const GLint radii_uniform = renderer.immediate_radii;
    const GLint fill_uniform = renderer.immediate_fill;
    const GLint outline_uniform = renderer.immediate_outline;
    const GLint width_uniform = renderer.immediate_width;
    const GLint wave_direction_uniform = renderer.immediate_wave_direction;
    const GLint wave_color_uniform = renderer.immediate_wave_color;
    const GLint wave_offset_uniform = renderer.immediate_wave_offset;
    const GLint wave_height_uniform = renderer.immediate_wave_height;
    for (size_t index = 0; index < count; ++index) {
        const auto& rectangle = rectangles[index];
        const float half_width = rectangle.width * 0.5f;
        const float half_height = rectangle.height * 0.5f;
        const float center_x = rectangle.x + half_width;
        const float center_y = rectangle.y + half_height;
        std::array<double, 16> transform{};
        for (size_t row = 0; row < 4; ++row) {
            transform[row] = model[row] * rectangle.width;
            transform[row + 4] = model[row + 4] * rectangle.height;
            transform[row + 12] = (model[row + 4] * center_y + model[row] * center_x) + model[row + 12];
        }
        // The captured shader's base pass uses frag_color at the outer edge and
        // outline_color for the interior. OpenDrip's rectangle struct names the
        // role-based colors fill (interior) and outline (outer border), so map
        // them to the captured uniform roles here.
        const bool bordered = rectangle.outline_width > 0.0f;
        const auto& outer = bordered ? rectangle.outline : rectangle.fill;
        const auto& inner = bordered ? rectangle.fill : rectangle.outline;
        const auto& radii = rectangle.corner_radii;
        upload_matrix(gl, model_uniform, transform.data());
        gl.Uniform2f(half_extent_uniform, half_width, half_height);
        gl.Uniform4f(radii_uniform, radii[0] * 0.5f, radii[1] * 0.5f,
                     radii[2] * 0.5f, radii[3] * 0.5f);
        gl.Uniform4f(fill_uniform, outer.red, outer.green, outer.blue, outer.alpha);
        gl.Uniform4f(outline_uniform, inner.red, inner.green, inner.blue, inner.alpha);
        gl.Uniform1f(width_uniform, rectangle.outline_width * 0.25f);
        gl.Uniform1i(wave_direction_uniform, rectangle.wave_direction ? 1 : 0);
        gl.Uniform4f(wave_color_uniform, rectangle.wave_color.red, rectangle.wave_color.green,
                     rectangle.wave_color.blue, rectangle.wave_color.alpha);
        gl.Uniform1f(wave_offset_uniform, rectangle.wave_offset);
        gl.Uniform1f(wave_height_uniform, rectangle.wave_height);
        glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
    }
}

void bind_composite(const OpenDripHudGl& renderer, const OpenDripHudColor& tint, float alpha_threshold) {
    const auto& gl = renderer.gl;
    gl.use_program(renderer.composite);
    if (!renderer.composite_constants_set) {
        gl.Uniform1i(renderer.composite_mask, hud_texture_unit);
        // The screen projection reverses the strip; the filter draws it directly in clip space.
        gl.Uniform1i(renderer.composite_reverse, 1);
        renderer.composite_constants_set = true;
    }
    const std::array<GLfloat, 4> values{tint.red, tint.green, tint.blue, tint.alpha};
    if (!renderer.composite_values_valid || values != renderer.composite_tint_value ||
        alpha_threshold != renderer.composite_threshold_value) {
        gl.Uniform4f(renderer.composite_tint, values[0], values[1], values[2], values[3]);
        gl.Uniform1f(renderer.composite_threshold, alpha_threshold);
        renderer.composite_tint_value = values;
        renderer.composite_threshold_value = alpha_threshold;
        renderer.composite_values_valid = true;
    }
    gl.BindVertexArray(renderer.vao);
}

void draw_composite(const OpenDripHudGl& renderer, std::optional<GLuint> source, opendrip::WorldRasterScope* textures,
                    const OpenDripHudColor& tint = {1, 1, 1, 1}, float alpha_threshold = 0.0f) {
    bind_composite(renderer, tint, alpha_threshold);
    if (source) {
        bind_hud_source(textures, *source);
    }
    glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
}

}

OpenDripHudGl* opendrip_hud_gl_create() {
    const HGLRC context = wglGetCurrentContext();
    if (!context) {
        return nullptr;
    }
    auto* renderer = new (std::nothrow) OpenDripHudGl(context);
    if (renderer && !renderer->initialize()) {
        renderer->release();
        delete renderer;
        return nullptr;
    }
    return renderer;
}

int opendrip_hud_gl_draw_mask(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                             const double projection[16]) {
    if (!renderer || !mask || !projection) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (wglGetCurrentContext() != renderer->context) {
        return OPENDRIP_HOST_FAILURE;
    }
    const Bindings bindings(renderer->gl);
    const BlendState blend(renderer->gl, opendrip::HudBlendEquation::additive);
    DrawContext context{*renderer, projection, 0.2f, blend};
    const OpenDripHudMaskTargetV1 target{sizeof(OpenDripHudMaskTargetV1), &context, enable_blend,
                                        blend_function, submit_rectangles};
    return opendrip_draw_hud_mask(mask, &target);
}

int opendrip::hud_gl_draw_background(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                    const double* projection, int32_t mode, uint8_t effects,
                                    HudBlendEquation equation, HudScissor scissor, bool reset_alpha,
                                    const RectangleBatch* mask_overlay, const HudImmediateRectangle* immediate_mask,
                                    HudRaster raster) {
    if (!renderer || !mask || mask->size != sizeof(*mask) || !projection || (mask->row_count && !mask->rows)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (wglGetCurrentContext() != renderer->context) {
        return OPENDRIP_HOST_FAILURE;
    }
    if (!mask->row_count && !mask_overlay && !immediate_mask) {
        return OPENDRIP_OK;
    }

    const auto& gl = renderer->gl;
    DrawRegion target(gl, true);
    const GLint width = target.viewport[2];
    const GLint height = target.viewport[3];
    const auto frame_targets = renderer->active_frame_targets ? *renderer->active_frame_targets
                                                               : renderer->frame_layers.targets();
    const auto& frame_mask = *frame_targets.mask;
    const bool in_frame = frame_targets.contains_framebuffer(static_cast<GLuint>(target.framebuffer));
    const bool use_window_mask = in_frame && frame_targets.window_frame();
    const bool window_background = use_window_mask && raster == HudRaster::window_frame;
    if (!use_window_mask && (width < 5 || height < 5)) {
        return OPENDRIP_OK;
    }
    if (!renderer->initialize_composite() || (immediate_mask && !renderer->initialize_immediate_rectangle())) {
        return OPENDRIP_HOST_FAILURE;
    }
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    if (!window_background) {
        color.emplace(gl, scissor);
    }
    const BlendState blend(gl, equation, window_background);
    auto* textures = use_window_mask ? world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit,
                                    use_window_mask ? HudSampler::inherit : HudSampler::texture_parameters, textures);
    const bool use_frame_mask = use_window_mask || (in_frame && frame_mask.width == width && frame_mask.height == height);
    const auto& mask_target = use_frame_mask ? frame_mask : renderer->mask_target;
    if (use_frame_mask) {
        target.restore_viewport = !use_window_mask;
        select_frame_target(gl, frame_mask, use_window_mask);
    } else {
        if (!renderer->mask_target.bind(gl, width, height)) {
            return OPENDRIP_HOST_FAILURE;
        }
        gl.set_viewport(0, 0, width, height);
    }
    if (use_window_mask) {
        frame_targets.window_clear->clear(0);
    } else {
        constexpr float transparent[4]{};
        gl.ClearBufferfv(GL_COLOR, 0, transparent);
    }

    DrawContext context{*renderer, projection, 0.2f, blend};
    const OpenDripHudMaskTargetV1 mask_output{sizeof(OpenDripHudMaskTargetV1), &context, enable_blend,
                                             blend_function, submit_rectangles};
    if (immediate_mask) {
        enable_blend(&context);
        blend_function(&context, GL_ONE, GL_ONE);
        submit_immediate_rectangles(*renderer, immediate_mask, 1, projection, mask->model_view);
        if (!blend.tracked) {
            blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
    } else {
        const int status = opendrip_draw_hud_mask(mask, &mask_output);
        if (status != OPENDRIP_OK) {
            return status;
        }
    }
    // The row pass leaves source-over factors active for the panel's full mask.
    if (mask_overlay && !mask_overlay->submit(mask_output, mask->model_view)) {
        return OPENDRIP_HOST_FAILURE;
    }

    target.finish();
    if (window_background) {
        if (WorldRasterScope::current()) {
            set_world_depth_test(false);
            set_world_lighting(false);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
    }
    if (reset_alpha) {
        renderer->set_hud_alpha_test(false);
    }
    if (textures) {
        textures->select_texture_unit(hud_texture_unit);
        textures->set_texture_enabled(true);
    }
    if (immediate_mask && blend.tracked) {
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    const float alpha = mode == 1 ? 0.75f : effects ? 0.5f : 0.65f;
    draw_composite(*renderer, mask_target.texture, textures, {0.05f, 0.05f, 0.05f, alpha});
    if (textures) {
        textures->restore_source_texture();
    }
    return OPENDRIP_OK;
}

int opendrip_hud_gl_draw_background(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                    const double projection[16], int32_t mode, uint8_t effects) {
    return opendrip::hud_gl_draw_background(renderer, mask, projection, mode, effects, opendrip::HudBlendEquation::additive);
}

namespace {

int draw_blur(OpenDripHudGl* renderer, GLuint scene_texture, int32_t passes, float scale,
              GLint raster_width, GLint raster_height, opendrip::GlBlurWork& work,
              opendrip::BlurFramebuffer work_target, opendrip::HudBlendEquation equation,
              opendrip::HudScissor scissor, bool clip_to_stencil = false, bool window_frame = false) {
    const auto& gl = renderer->gl;
    DrawRegion target(gl, true);
    if (!renderer->blur) {
        renderer->blur = make_program(gl, opendrip::screen_strip::vertex_shader, opendrip::dual_filter_fragment);
        if (!renderer->blur) {
            return OPENDRIP_HOST_FAILURE;
        }
        renderer->blur_scene = gl.GetUniformLocation(renderer->blur, "scene");
        renderer->blur_reverse = gl.GetUniformLocation(renderer->blur, "reverse_strip_y");
        renderer->blur_scale = gl.GetUniformLocation(renderer->blur, "scale");
        renderer->blur_level = gl.GetUniformLocation(renderer->blur, "level");
        renderer->blur_kernel = gl.GetUniformLocation(renderer->blur, "expanded_kernel");
    }

    const Bindings bindings(gl);
    std::optional<ColorState> color;
    if (!window_frame) {
        color.emplace(gl, scissor);
    }
    const BlendState blend(gl, equation, window_frame);
    auto* textures = window_frame ? opendrip::world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit,
                                    window_frame ? HudSampler::inherit : HudSampler::texture_parameters, textures);
    if (!work.prepare_filter(raster_width, raster_height, work_target)) {
        return OPENDRIP_HOST_FAILURE;
    }
    work.bind(work_target);
    const auto [width, height] = work.filter_size();
    gl.set_viewport(0, 0, width, height);
    const bool tracked_raster = window_frame && opendrip::WorldRasterScope::current();
    if (tracked_raster) {
        blend.set_enabled(false);
        opendrip::set_world_cull_test(false);
        opendrip::set_world_depth_test(false);
        opendrip::set_world_depth_write(false);
        opendrip::set_world_lighting(false);
    } else {
        if (window_frame) {
            glDisable(GL_CULL_FACE);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
        }
        blend.set_enabled(false);
    }
    if (work_target == opendrip::BlurFramebuffer::frame) {
        renderer->set_hud_alpha_test(false);
    }
    if (textures) {
        textures->select_texture_unit(hud_texture_unit);
        textures->set_texture_enabled(true);
    }
    gl.use_program(renderer->blur);
    gl.BindVertexArray(renderer->vao);
    gl.Uniform1i(renderer->blur_scene, hud_texture_unit);
    gl.Uniform1i(renderer->blur_reverse, 0);
    gl.Uniform1f(renderer->blur_scale, scale);
    const GLint level_uniform = renderer->blur_level;
    const GLint kernel_uniform = renderer->blur_kernel;

    size_t destination = 0;
    GLuint source = scene_texture;
    const auto filter = [&](int32_t level, bool check_target = false) {
        const GLuint texture = work.attach(destination);
        if (check_target && !work.complete()) {
            return false;
        }
        bind_hud_source(textures, source);
        gl.Uniform1f(level_uniform, static_cast<float>(level));
        glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
        source = texture;
        destination ^= 1;
        return true;
    };
    gl.Uniform1i(kernel_uniform, 1);
    for (int32_t level = 0; level < passes; ++level) {
        if (!filter(level, level == 0)) {
            return OPENDRIP_HOST_FAILURE;
        }
    }
    gl.Uniform1i(kernel_uniform, 0);
    for (int32_t level = passes - 1; level > 0; --level) {
        if (!filter(level)) {
            return OPENDRIP_HOST_FAILURE;
        }
    }

    // The final composite reuses the last level sent to the shader.
    target.restore_viewport = !window_frame;
    target.finish();
    if (window_frame) {
        gl.set_viewport(0, 0, raster_width, raster_height);
    }
    blend.set_enabled(true);
    blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    bind_hud_source(textures, source);
    if (clip_to_stencil && !window_frame) {
        glEnable(GL_STENCIL_TEST);
    }
    glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
    if (tracked_raster) {
        opendrip::set_world_depth_write(true);
    } else if (window_frame) {
        glDepthMask(GL_TRUE);
    }
    if (clip_to_stencil && !window_frame) {
        glDisable(GL_STENCIL_TEST);
    }
    return OPENDRIP_OK;
}

// The window's final layers are consecutive, without host drawing callbacks.
// Keep the same draw order and blend factors with one save/restore for the run.
struct WindowPresentation {
    BlendState blend;
    HudTextureBinding texture;

    WindowPresentation(const OpenDripHudGl& renderer, opendrip::HudBlendEquation equation)
        : blend(renderer.gl, equation, true),
          texture(renderer.gl, hud_texture_unit, HudSampler::inherit, opendrip::world_texture_scope()) {
        blend.set_enabled(true);
        if (blend.tracked) {
            blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
        bind_composite(renderer, {1, 1, 1, 1}, 0.0f);
    }

    void draw(GLuint source, bool straight_alpha) const {
        blend.set_factors(straight_alpha ? GL_SRC_ALPHA : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        bind_hud_source(texture.textures, source);
        glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
    }
};

struct FrameDrawContext {
    OpenDripHudGl& renderer;
    const OpenDripHudGlFrameV1& frame;
    const FrameTargets& layers;
    const DrawRegion& output;
    int32_t (*query_scene_texture)(void*);
    opendrip::GlBlurWork& work;
    opendrip::HudBlendEquation composite_equation;
    opendrip::HudScissor scissor;
    bool* keep_stencil;
    std::optional<WindowPresentation> presentation{};
    OpenDripHudLayer selected_layer = OPENDRIP_HUD_PRESENT;
};

bool blend_layer(OpenDripHudGl& renderer, const opendrip::GlRenderTarget& source, bool straight_alpha,
                 opendrip::HudBlendEquation equation, opendrip::HudScissor scissor, bool window_frame, bool merge_rows) {
    if (!renderer.initialize_composite()) {
        return false;
    }
    const auto& gl = renderer.gl;
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    if (!window_frame) {
        color.emplace(gl, scissor);
    }
    const BlendState blend(gl, equation, window_frame);
    auto* textures = window_frame ? opendrip::world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit,
                                    window_frame ? HudSampler::inherit : HudSampler::texture_parameters, textures);
    if (!blend.tracked || merge_rows) {
        blend.set_enabled(true);
    }
    const GLenum factor = straight_alpha ? GL_SRC_ALPHA : GL_ONE;
    blend.set_factors(factor, GL_ONE_MINUS_SRC_ALPHA);
    const bool tracked_merge = merge_rows && opendrip::WorldRasterScope::current();
    if (tracked_merge) {
        opendrip::set_world_depth_test(false);
        opendrip::set_world_depth_write(false);
        opendrip::set_world_lighting(false);
        opendrip::set_world_alpha_test(false);
    }
    if (textures && merge_rows) {
        textures->select_texture_unit(hud_texture_unit);
        textures->set_texture_enabled(true);
    }
    draw_composite(renderer, source.texture, textures);
    if (textures && merge_rows) {
        textures->restore_source_texture();
    }
    if (tracked_merge) {
        opendrip::set_world_depth_write(true);
    }
    return true;
}

bool draw_scene_effect(OpenDripHudGl& renderer, const FrameTargets& layers, GLuint scene_texture,
                       opendrip::GlBlurWork& work, opendrip::HudBlendEquation equation, opendrip::HudScissor scissor,
                       bool handoff_stencil) {
    const bool window_frame = layers.window_frame();
    if ((!window_frame && !glIsTexture(scene_texture)) || !renderer.initialize_composite()) {
        if (handoff_stencil) {
            FrameLayers::clear(renderer.gl, stencil_index8, scissor, layers.window_clear);
        }
        return false;
    }
    const auto& gl = renderer.gl;
    DrawRegion destination(gl, true);
    destination.restore_viewport = !window_frame;
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    if (!window_frame) {
        color.emplace(gl, scissor);
    }
    const BlendState blend(gl, equation, window_frame);
    auto* textures = window_frame ? opendrip::world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit,
                                    window_frame ? HudSampler::inherit : HudSampler::texture_parameters, textures);
    const auto& source = *layers.scene_source;
    select_frame_target(gl, source, window_frame);
    if (window_frame) {
        // The scene bind precedes the blend change and bypasses the logical source cache.
        glBindTexture(GL_TEXTURE_2D, scene_texture);
    }
    blend.set_enabled(false);
    if (window_frame) {
        draw_composite(renderer, std::nullopt, nullptr);
    } else {
        draw_composite(renderer, scene_texture, nullptr);
    }
    blend.set_enabled(true);
    if (!blend.tracked) {
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    draw_composite(renderer, layers.at(OPENDRIP_HUD_ELEMENTS).texture, textures);

    destination.finish();
    if (handoff_stencil) {
        FrameLayers::clear(gl, stencil_index8, scissor, layers.window_clear);
    }
    StencilState stencil{gl};
    glEnable(GL_STENCIL_TEST);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilMask(0xff);
    glStencilFunc(GL_ALWAYS, 1, 0xff);
    draw_composite(renderer, layers.at(OPENDRIP_HUD_COMBINED).texture, textures, {1, 1, 1, 1}, 0.33f);
    glStencilMask(0);
    glStencilFunc(GL_EQUAL, 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    if (blend.tracked) {
        // The scene overlay and mask used the factors inherited by the copy.
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    const bool drawn = draw_blur(&renderer, source.texture, 2, 1.33f, source.width, source.height,
                                 work, opendrip::BlurFramebuffer::frame, equation, scissor, true,
                                 window_frame) == OPENDRIP_OK;
    if (drawn && handoff_stencil) {
        glStencilMask(0xff);
        glStencilFunc(GL_ALWAYS, 0, 0xff);
        stencil.keep = true;
    }
    return drawn;
}

int execute_frame(void* context, const OpenDripHudFrameCommand* command) {
    auto& drawing = *static_cast<FrameDrawContext*>(context);
    const auto& frame = drawing.frame;
    auto& renderer = drawing.renderer;
    const auto& gl = renderer.gl;
    const auto& layers = drawing.layers;
    if (command->destination == OPENDRIP_HUD_PRESENT) {
        if (layers.window_frame() && command->action == OPENDRIP_HUD_BLEND_LAYER) {
            if (!drawing.presentation) {
                drawing.output.restore_framebuffers();
                if (!renderer.initialize_composite()) {
                    return 0;
                }
                drawing.presentation.emplace(renderer, drawing.composite_equation);
            }
            drawing.presentation->draw(layers.at(command->source).texture, command->straight_alpha != 0);
            return 1;
        }
        if (layers.window_frame()) {
            drawing.output.restore_framebuffers();
        } else {
            drawing.output.restore();
        }
    } else if (!layers.window_frame() || drawing.selected_layer != command->destination) {
        select_frame_target(gl, layers.at(command->destination), layers.window_frame());
    }
    // 0x8bf2..0x8c4f clears and submits three composites to one destination.
    // Only carry a binding across our own clears and blends. Stage callbacks,
    // text and filters may change both framebuffer bindings.
    drawing.selected_layer = command->action == OPENDRIP_HUD_CLEAR_LAYER ||
                                     command->action == OPENDRIP_HUD_BLEND_LAYER
                                 ? command->destination
                                 : OPENDRIP_HUD_PRESENT;
    switch (command->action) {
        case OPENDRIP_HUD_CLEAR_LAYER: {
            const auto layer = command->destination;
            const bool blur = layer == OPENDRIP_HUD_BLUR_SOURCE || layer == OPENDRIP_HUD_BLUR;
            if (blur && layers.window_frame()) {
                // The ordinary filter clears color with the value inherited from the current frame.
                glClear(GL_COLOR_BUFFER_BIT);
            } else {
                const auto format = blur ? 0 : FrameLayers::auxiliary_format(layer);
                FrameLayers::clear(gl, format, drawing.scissor, layers.window_clear);
            }
            return 1;
        }
        case OPENDRIP_HUD_DRAW_STAGE:
            return frame.draw_stage(frame.context, command->destination);
        case OPENDRIP_HUD_DRAW_TEXT:
            if (layers.window_frame() && command->destination == OPENDRIP_HUD_FOREGROUND &&
                opendrip::world_blend_tracked()) {
                opendrip::set_world_blend_enabled(true);
                opendrip::set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
            return !frame.draw_text || frame.draw_text(frame.context, command->destination);
        case OPENDRIP_HUD_BLEND_LAYER: {
            const bool merge_rows = layers.window_frame() && command->destination == OPENDRIP_HUD_COMBINED &&
                                    command->source == OPENDRIP_HUD_ROWS;
            const bool isolate_merge = merge_rows && !opendrip::WorldRasterScope::current();
            if (isolate_merge) {
                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
            }
            const bool drawn = blend_layer(renderer, layers.at(command->source), command->straight_alpha != 0,
                                           drawing.composite_equation, drawing.scissor, layers.window_frame(), merge_rows);
            if (isolate_merge) {
                glDepthMask(GL_TRUE);
            }
            return drawn;
        }
        case OPENDRIP_HUD_FILTER_LAYER: {
            const auto& source = layers.at(command->source);
            return draw_blur(&renderer, source.texture, 2, 1.33f, source.width, source.height,
                             drawing.work, opendrip::BlurFramebuffer::frame,
                             drawing.composite_equation, drawing.scissor, false, layers.window_frame()) == OPENDRIP_OK;
        }
        case OPENDRIP_HUD_CAPTURE_SCENE_EFFECT: {
            const auto source = drawing.query_scene_texture ? drawing.query_scene_texture(frame.context) : 0;
            const bool handoff_stencil = drawing.keep_stencil && source > 0;
            if (!handoff_stencil) {
                FrameLayers::clear(gl, stencil_index8, drawing.scissor, layers.window_clear);
            }
            if (drawing.query_scene_texture) {
                if (source <= 0) {
                    return 1;
                }
                const bool drawn = draw_scene_effect(renderer, layers, static_cast<GLuint>(source), drawing.work,
                                                     drawing.composite_equation, drawing.scissor, handoff_stencil);
                if (drawn && layers.window_frame()) {
                    glDisable(GL_STENCIL_TEST);
                    if (handoff_stencil) {
                        *drawing.keep_stencil = true;
                    }
                }
                return drawn;
            }
            return !frame.draw_scene_effect || frame.draw_scene_effect(frame.context);
        }
    }
    return 0;
}

uintptr_t current_display(void* context) {
    const auto window = WindowFromDC(wglGetCurrentDC());
    if (!window) {
        return 0;
    }
    const auto display = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!display) {
        // Requery the mode if the same monitor returns.
        auto& drawing = *static_cast<FrameDrawContext*>(context);
        drawing.renderer.frame_layers.state.display = 0;
    }
    return reinterpret_cast<uintptr_t>(display);
}

int32_t display_refresh_hz(void*, uintptr_t display) {
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(reinterpret_cast<HMONITOR>(display), reinterpret_cast<LPMONITORINFO>(&monitor))) {
        return 0;
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    return EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode)
               ? static_cast<int32_t>(mode.dmDisplayFrequency)
               : 0;
}

struct FrameAlphaState {
    FrameAlphaState(OpenDripHudGl& renderer, bool compatibility, bool runtime, bool tracked)
        : restore(compatibility && !tracked), renderer(renderer), previous(renderer.runtime_legacy_alpha) {
        renderer.runtime_legacy_alpha = compatibility && runtime;
    }

    ~FrameAlphaState() {
        renderer.runtime_legacy_alpha = previous;
    }

    const opendrip::LegacyAlphaPause restore;
    OpenDripHudGl& renderer;
    const bool previous;
};

struct WindowRasterState {
    WindowRasterState(bool tracked_depth, bool tracked_cull) : keep_depth(tracked_depth), keep_cull(tracked_cull) {
        if (!keep_depth) {
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
            enabled[0] = glIsEnabled(capabilities[0]);
        }
        if (!keep_cull) {
            enabled[1] = glIsEnabled(capabilities[1]);
        }
        enabled[2] = glIsEnabled(capabilities[2]);
    }

    ~WindowRasterState() {
        if (!keep_depth) {
            GLboolean current_write = GL_FALSE;
            glGetBooleanv(GL_DEPTH_WRITEMASK, &current_write);
            if (current_write != depth_write) {
                glDepthMask(depth_write);
            }
        }
        for (size_t index = 0; index < capabilities.size(); ++index) {
            const auto capability = capabilities[index];
            if ((capability == GL_DEPTH_TEST && keep_depth) || (capability == GL_CULL_FACE && keep_cull) ||
                (capability == GL_STENCIL_TEST && keep_stencil)) {
                continue;
            }
            if (glIsEnabled(capability) != enabled[index]) {
                enabled[index] ? glEnable(capability) : glDisable(capability);
            }
        }
    }

    static constexpr std::array<GLenum, 3> capabilities{
        GL_DEPTH_TEST, GL_CULL_FACE, GL_STENCIL_TEST,
    };
    std::array<GLboolean, capabilities.size()> enabled{};
    GLboolean depth_write = GL_FALSE;
    bool keep_depth = false;
    bool keep_cull = false;
    bool keep_stencil = false;
};

struct FrameTargetsScope {
    FrameTargetsScope(OpenDripHudGl& renderer, const FrameTargets& targets)
        : gl(renderer.gl), active(renderer.active_frame_targets), previous(active) {
        // 0x8faf ends the shared drawing context. 0xdfacb restores the host
        // program once. Preserve the host VAO and array buffer here as well.
        if (targets.window_frame() && !gl.window_program) {
            bindings.emplace(gl);
            gl.window_program = 0;
        }
        active = &targets;
    }

    ~FrameTargetsScope() {
        active = previous;
        if (bindings) gl.window_program.reset();
    }

    const Gl& gl;
    std::optional<Bindings> bindings;
    const FrameTargets*& active;
    const FrameTargets* const previous;
};

int draw_frame(OpenDripHudGl& renderer, const OpenDripHudGlFrameV1& frame, opendrip::GlBlurWork& work,
               int32_t (*query_scene_texture)(void*), std::optional<std::array<int, 2>> physical_size,
               bool compatibility_alpha, opendrip::HudBlendEquation composite_equation, opendrip::HudScissor scissor,
               const opendrip::GlClearColorCache* clear_color_cache = nullptr,
               const opendrip::GlTextureCache* texture_cache = nullptr,
               const opendrip::HudRasterCache* raster_cache = nullptr, const DrawRegion* window_host = nullptr) {
    if (wglGetCurrentContext() != renderer.context) {
        return OPENDRIP_HOST_FAILURE;
    }
    std::optional<DrawRegion> local_output;
    if (window_host) {
        local_output.emplace(renderer.gl, 0, 0, *window_host);
    } else {
        local_output.emplace(renderer.gl, true);
    }
    auto& output = *local_output;
    const auto [width, height] = physical_size.value_or(std::array{output.viewport[2], output.viewport[3]});
    if (width < 5 || height < 5) {
        return OPENDRIP_OK;
    }
    const FrameAlphaState alpha_test(renderer, compatibility_alpha, physical_size.has_value(),
                                     raster_cache && opendrip::world_alpha_tracked());
    std::optional<WindowRasterState> raster;
    opendrip::GlTargetClear window_clear(clear_color_cache);
    if (physical_size) {
        auto* tracked = raster_cache ? opendrip::WorldRasterScope::current() : nullptr;
        const bool keep_depth = tracked && tracked->depth().has_value();
        const bool keep_cull = tracked && tracked->cull().has_value();
        raster.emplace(keep_depth, keep_cull);
        const auto access = work.access_shared_targets(*physical_size, &window_clear);
        if (access == opendrip::SharedTargetAccess::failed) {
            return OPENDRIP_HOST_FAILURE;
        }
        if (access == opendrip::SharedTargetAccess::rebuilt) {
            renderer.gl.set_viewport(0, 0, width, height);
        }
    } else if (!renderer.frame_layers.prepare(renderer.gl, work, width / 2, height / 2, scissor)) {
        return OPENDRIP_HOST_FAILURE;
    }
    const auto targets = physical_size ? FrameTargets::shared(work, window_clear) : renderer.frame_layers.targets();
    const FrameTargetsScope target_scope(renderer, targets);
    auto* keep_stencil = raster && raster_cache && opendrip::WorldRasterScope::current() ? &raster->keep_stencil : nullptr;
    FrameDrawContext context{renderer, frame, targets, output, query_scene_texture, work, composite_equation, scissor,
                             keep_stencil};
    const OpenDripHudFrameTargetV1 target{sizeof(target), &context, execute_frame, current_display, display_refresh_hz};
    const OpenDripHudFrameV1 input{sizeof(input), frame.time_ms, width, height, frame.mode,
                                  frame.effects, frame.draw_stage != nullptr};
    const auto result = opendrip_hud_compose_frame(&renderer.frame_layers.state, &input, &target);
    context.presentation.reset();
    if (result == OPENDRIP_OK) {
        // A window frame has already presented to framebuffer 0. Its outer
        // DrawRegion restores the actual host bindings, including split read/draw.
        output.restore_on_exit = !window_host;
        auto* state = raster_cache ? opendrip::WorldRasterScope::current() : nullptr;
        if (state) {
            opendrip::set_world_alpha_test(true);
        }
        auto* textures = texture_cache ? opendrip::world_texture_scope() : nullptr;
        if (textures) {
            textures->finish_textures();
        }
        if (state) {
            raster->keep_depth = state->depth().has_value();
            raster->keep_cull = state->cull().has_value();
            raster_cache->write(raster_cache->context, *state);
        }
        window_clear.publish();
        if (physical_size) {
            window_clear.retain_depth();
        }
        if (textures) {
            texture_cache->write(texture_cache->context, *textures->textures());
        }
    }
    return result;
}

}

int opendrip_hud_gl_draw_blur(OpenDripHudGl* renderer, uint32_t scene_texture, int32_t passes, float scale) {
    if (!renderer || passes < 0 || passes > max_blur_passes || !std::isfinite(scale) || scale < 0.0f) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (wglGetCurrentContext() != renderer->context) {
        return OPENDRIP_HOST_FAILURE;
    }
    if (passes == 0) {
        return OPENDRIP_OK;
    }
    if (!glIsTexture(scene_texture)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (viewport[2] < 5 || viewport[3] < 5) {
        return OPENDRIP_OK;
    }
    return draw_blur(renderer, scene_texture, passes, scale, viewport[2] / 2, viewport[3] / 2,
                     renderer->blur_work, opendrip::BlurFramebuffer::standalone,
                     opendrip::HudBlendEquation::additive, opendrip::HudScissor::suspend);
}

int opendrip_hud_gl_draw_frame(OpenDripHudGl* renderer, const OpenDripHudGlFrameV1* frame) {
    return opendrip_hud_gl_draw_frame_with_scene(renderer, frame, nullptr);
}

int opendrip_hud_gl_draw_frame_with_scene(OpenDripHudGl* renderer, const OpenDripHudGlFrameV1* frame,
                                         int32_t (*query_scene_texture)(void*)) {
    if (!renderer || !frame || frame->size != sizeof(*frame)) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    return draw_frame(*renderer, *frame, renderer->blur_work, query_scene_texture,
                      std::nullopt, renderer->compatibility,
                      opendrip::HudBlendEquation::additive, opendrip::HudScissor::suspend);
}

int opendrip::hud_gl_draw_post_colors(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                     const OpenDripHudColor* colors, const double* projection,
                                     HudBlendEquation equation, HudScissor scissor) {
    if (!renderer || !mask || mask->size != sizeof(*mask) || !projection ||
        (mask->row_count && (!mask->rows || !colors))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (wglGetCurrentContext() != renderer->context) {
        return OPENDRIP_HOST_FAILURE;
    }
    if (!mask->row_count) {
        return OPENDRIP_OK;
    }
    const auto& gl = renderer->gl;
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    const bool window_frame = scissor == HudScissor::inherit && renderer->window_frame_active();
    if (!window_frame) {
        color.emplace(gl, scissor);
    }
    const BlendState blend(gl, equation, window_frame);
    DrawContext context{*renderer, projection, 0.2f, blend};
    const OpenDripHudMaskTargetV1 target{sizeof(OpenDripHudMaskTargetV1), &context, nullptr, nullptr,
                                        submit_rectangles};
    if (!blend.tracked) {
        blend.set_enabled(true);
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    return opendrip_draw_hud_post_colors(mask, colors, &target);
}

int opendrip_hud_gl_draw_post_colors(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                    const OpenDripHudColor* colors, const double projection[16]) {
    return opendrip::hud_gl_draw_post_colors(renderer, mask, colors, projection, opendrip::HudBlendEquation::additive);
}

int opendrip_hud_gl_destroy(OpenDripHudGl* renderer) {
    if (!renderer) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    if (wglGetCurrentContext() != renderer->context) {
        return OPENDRIP_HOST_FAILURE;
    }
    renderer->release();
    delete renderer;
    return OPENDRIP_OK;
}

namespace opendrip {

HudScissorState::~HudScissorState() {
    if (window_clip_open_) {
        glDisable(GL_SCISSOR_TEST);
    }
    if (saved_) {
        renderer_.gl.set_scissor_box(previous_box_);
        renderer_.gl.set_scissor_test(previous_enabled_);
    }
}

void HudScissorState::begin(const HudViewportClip& clip) {
    if (renderer_.window_frame_active()) {
        // The window panel applies the same clip to every viewport index.
        glEnable(GL_SCISSOR_TEST);
        glScissor(clip.x, clip.y, clip.width, clip.height);
        window_clip_open_ = true;
        return;
    }
    if (!saved_) {
        previous_enabled_ = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
        glGetIntegerv(GL_SCISSOR_BOX, previous_box_.data());
        saved_ = true;
    }
    renderer_.gl.set_scissor_test(true);
    renderer_.gl.set_scissor_box({clip.x, clip.y, clip.width, clip.height});
}

void HudScissorState::end() {
    if (window_clip_open_) {
        glDisable(GL_SCISSOR_TEST);
        window_clip_open_ = false;
    } else {
        renderer_.gl.set_scissor_test(false);
    }
}

bool hud_gl_is_current(const OpenDripHudGl& renderer) {
    return renderer.context == wglGetCurrentContext();
}

void hud_gl_begin_textures(const OpenDripHudGl* renderer, WorldRasterScope& raster,
                           WorldTextureState textures, bool fixed_pipeline) noexcept {
    // 0xdf576 calls 0xd7eb0 through the procedure table initialized at 0xd5905.
    // A cold frame can precede renderer creation. Never reuse another context's address.
    const auto select = renderer && hud_gl_is_current(*renderer) ? renderer->gl.ActiveTexture : nullptr;
    raster.begin_textures(textures, fixed_pipeline, select);
}

bool hud_gl_uses_batched_text(const OpenDripHudGl& renderer) {
    return renderer.batched_text;
}

bool hud_gl_fixed_alpha_available(const OpenDripHudGl& renderer) {
    return renderer.compatibility;
}

int hud_gl_draw_window_frame(OpenDripHudGl& renderer, const OpenDripHudGlFrameV1& frame, GlBlurWork& work,
                             int width, int height, int32_t (*query_scene_texture)(void*), bool legacy_client,
                             const GlClearColorCache* clear_color_cache, const GlTextureCache* texture_cache,
                             const HudRasterCache* raster_cache) {
    try {
        DrawRegion host(renderer.gl, true);
        renderer.gl.BindFramebuffer(framebuffer_target, 0);
        const auto result = draw_frame(renderer, frame, work, query_scene_texture, std::array{width, height},
                                       legacy_client && renderer.compatibility, HudBlendEquation::inherit, HudScissor::inherit,
                                       legacy_client ? clear_color_cache : nullptr, texture_cache, raster_cache, &host);
        if (result == OPENDRIP_OK) {
            host.restore_viewport = false;
        }
        return result;
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    }
}

bool hud_gl_draw_label(OpenDripHudGl& renderer, const RectangleBatch& text,
                       const double* projection, const double* model, float edge_width, bool straight_alpha,
                       HudRaster raster) {
    const Bindings bindings(renderer.gl);
    std::optional<ColorState> color;
    const bool window_frame = raster == HudRaster::window_frame && renderer.window_frame_active();
    if (!window_frame) {
        color.emplace(renderer.gl, HudScissor::inherit);
    }
    const BlendState blend(renderer.gl, HudBlendEquation::inherit, window_frame);
    DrawContext context{renderer, projection, edge_width, blend};
    const OpenDripHudMaskTargetV1 target{sizeof(OpenDripHudMaskTargetV1), &context, enable_blend,
                                        blend_function, submit_rectangles};
    enable_blend(&context);
    blend_function(&context, straight_alpha ? GL_SRC_ALPHA : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return text.submit(target, model, static_cast<size_t>(instance_capacity));
}

bool hud_gl_draw_immediate_rectangles(OpenDripHudGl& renderer, const HudImmediateRectangle* rectangles, size_t count,
                                      const double* projection, const double* model) {
    if (!renderer.initialize_immediate_rectangle()) {
        return false;
    }
    const auto& gl = renderer.gl;
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    const bool window_frame = renderer.window_frame_active();
    if (!window_frame) {
        color.emplace(gl, HudScissor::inherit);
    }
    const BlendState blend(gl, HudBlendEquation::inherit, window_frame);
    if (!blend.tracked) {
        blend.set_enabled(true);
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    submit_immediate_rectangles(renderer, rectangles, count, projection, model);
    return true;
}

bool hud_gl_draw_rounded_list_edge(OpenDripHudGl& renderer, const double* projection, const double* model,
                                  const OpenDripHudColor& accent, float fade, float line_height, float phase,
                                  bool horizontal) {
    const auto& gl = renderer.gl;
    if (!renderer.rounded_list_edge) {
        renderer.rounded_list_edge = make_program(gl, rounded_list_edge_vertex, rounded_list_edge_fragment);
        if (!renderer.rounded_list_edge) {
            return false;
        }
    }

    const GLuint program = renderer.rounded_list_edge;
    const Bindings bindings(gl);
    std::optional<ColorState> color;
    const bool window_frame = renderer.window_frame_active();
    if (!window_frame) {
        color.emplace(gl, HudScissor::inherit);
    }
    const BlendState blend(gl, HudBlendEquation::inherit, window_frame);
    if (!blend.tracked) {
        blend.set_enabled(true);
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    gl.use_program(program);
    gl.BindVertexArray(renderer.vao);
    upload_matrix(gl, gl.GetUniformLocation(program, "projection"), projection);
    upload_matrix(gl, gl.GetUniformLocation(program, "model_view"), model);
    gl.Uniform4f(gl.GetUniformLocation(program, "accent"), accent.red, accent.green, accent.blue, accent.alpha);
    gl.Uniform1f(gl.GetUniformLocation(program, "fade"), fade);
    gl.Uniform1f(gl.GetUniformLocation(program, "line_height"), line_height);
    gl.Uniform1f(gl.GetUniformLocation(program, "phase"), phase);
    gl.Uniform1i(gl.GetUniformLocation(program, "horizontal"), horizontal ? 1 : 0);
    glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, nullptr);
    return true;
}

bool hud_gl_prepare_equipment_atlas(OpenDripHudGl& renderer) {
    const bool icons = renderer.equipment_icon_atlas.prepare(renderer.gl.ActiveTexture, renderer.gl.BindBuffer);
    const bool glint = renderer.equipment_glint_atlas.prepare(renderer.gl.ActiveTexture, renderer.gl.BindBuffer);
    return icons && glint;
}

namespace {

struct FontDrawState {
    explicit FontDrawState(const OpenDripHudGl& renderer)
        : blend(renderer.gl, HudBlendEquation::inherit, renderer.window_frame_active()) {
        const auto& gl = renderer.gl;
        if (renderer.window_frame_active()) {
            if (WorldRasterScope::current()) {
                set_world_cull_test(true);
            } else if (!glIsEnabled(GL_CULL_FACE)) {
                glEnable(GL_CULL_FACE);
            }
        } else {
            color.emplace(gl, HudScissor::inherit);
        }
        blend.set_enabled(true);
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    std::optional<ColorState> color;
    const BlendState blend;
};

}

bool hud_gl_draw_equipment_icons(OpenDripHudGl& renderer, const std::vector<HudEquipmentIcon>& icons,
                                 const double* projection) {
    if (icons.empty()) {
        return true;
    }
    if (icons.size() > hud_equipment_capacity) {
        return false;
    }
    const auto& gl = renderer.gl;
    const bool icon_atlas_ready =
        renderer.equipment_icon_atlas.prepare(gl.ActiveTexture, gl.BindBuffer);
    const bool glint_atlas_ready =
        renderer.equipment_glint_atlas.prepare(gl.ActiveTexture, gl.BindBuffer);
    const bool textured = icon_atlas_ready && opendrip::original_equipment_font_atlas().valid();
    auto& vertices = renderer.equipment_vertex_scratch;
    vertices.clear();
    vertices.reserve(icons.size() * equipment_icons::quad_triangles.size() * 4);
    constexpr std::array<equipment_icons::IconPoint, 4> tile{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};
    for (const auto& icon : icons) {
        if (!icon.glyph) {
            continue;
        }
        const auto channel = [&](unsigned shift) {
            return static_cast<float>((icon.argb >> shift) & 0xffu) / 255.0f;
        };
        const OpenDripHudColor tint{channel(16), channel(8), channel(0), channel(24)};
        const float scale = icon.size / 12.0f;
        const float glint = icon.glint ? 1.0f : 0.0f;
        if (textured) {
            const auto glyph = icon.glyph < 64 ? icon.glyph : 0;
            const float atlas_left = glyph ? static_cast<float>((glyph - 1) * equipment_icons::tile_size) : 0.0f;
            for (const auto index : equipment_icons::quad_triangles) {
                const auto [u, v] = tile[index];
                vertices.push_back({icon.x + u * equipment_icons::tile_size * scale,
                                    icon.y + v * equipment_icons::tile_size * scale, tint, u, v, glint,
                                    (atlas_left + u * equipment_icons::tile_size) / 768.0f, v});
            }
        } else {
            for (const auto& quad : equipment_icons::shape(icon.glyph)) {
                for (const auto index : equipment_icons::quad_triangles) {
                    const auto [u, v] = quad[index];
                    vertices.push_back({icon.x + u * scale, icon.y + v * scale, tint,
                                        u / equipment_icons::tile_size, v / equipment_icons::tile_size, glint,
                                        0.0f, 0.0f});
                }
            }
        }
    }
    if (vertices.empty()) {
        return true;
    }
    renderer.set_hud_alpha_test(true);
    const Bindings bindings(gl);
    auto& mesh = renderer.icons;
    if (!mesh.initialize(gl) || !mesh.upload_vertices(gl, vertices)) {
        return false;
    }

    auto* textures = renderer.window_frame_active() ? world_texture_scope() : nullptr;
    const FontDrawState state(renderer);
    const HudTextureBinding icon_binding(gl, hud_texture_unit, HudSampler::texture_parameters, textures);
    const HudTextureBinding glint_binding(gl, equipment_glint_unit, HudSampler::texture_parameters, textures);
    bool have_icon = textured;
    bool have_glint = glint_atlas_ready;
    if (textures) {
        textures->set_texture_enabled(true);
        if (have_icon) {
            textures->select_texture_unit(hud_texture_unit);
            textures->bind_source_texture(static_cast<int>(renderer.equipment_icon_atlas.name()));
        }
        if (have_glint) {
            textures->select_texture_unit(equipment_glint_unit);
            textures->bind_source_texture(static_cast<int>(renderer.equipment_glint_atlas.name()));
        }
        textures->select_texture_unit(hud_texture_unit);
    } else {
        if (have_icon) {
            have_icon = renderer.equipment_icon_atlas.bind(gl.ActiveTexture, gl.BindBuffer);
        }
        gl.ActiveTexture(texture0 + equipment_glint_unit);
        if (have_glint) {
            have_glint = renderer.equipment_glint_atlas.bind(gl.ActiveTexture, gl.BindBuffer);
        }
        gl.ActiveTexture(texture0 + hud_texture_unit);
    }
    gl.use_program(mesh.program);
    gl.BindVertexArray(mesh.vao);
    upload_matrix(gl, mesh.projection, projection);
    gl.Uniform1i(mesh.icon_atlas, hud_texture_unit);
    gl.Uniform1i(mesh.icon_enabled, have_icon);
    gl.Uniform1i(mesh.glint_atlas, equipment_glint_unit);
    gl.Uniform1i(mesh.glint_enabled, have_glint);
    if (have_glint) {
        const auto phases = world_glyph_glint_phases(windows_filetime_ticks());
        gl.Uniform1f(mesh.time1, phases.time1);
        gl.Uniform1f(mesh.time2, phases.time2);
    }
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
    return true;
}

namespace {

constexpr auto font_quad_capacity = std::numeric_limits<GLsizei>::max() /
                                    (hud_glyph_indices.size() * sizeof(HudFontVertex));
constexpr std::size_t immediate_glyph_cycle = (std::size_t{std::numeric_limits<GLushort>::max()} + 1) / 4;

std::array<float, 3> font_rgb(uint32_t argb) {
    const auto channel = [argb](unsigned shift) {
        return static_cast<float>((argb >> shift) & 255u) / 255.0f;
    };
    return {channel(16), channel(8), channel(0)};
}

std::array<HudFontVertex, 4> font_quad(const HudFontVertex& top_left, float right, float bottom, float u1, float v1) {
    auto top_right = top_left;
    top_right.x = right;
    top_right.u = u1;
    auto bottom_left = top_left;
    bottom_left.y = bottom;
    bottom_left.v = v1;
    auto bottom_right = top_right;
    bottom_right.y = bottom;
    bottom_right.v = v1;
    return {top_right, bottom_right, bottom_left, top_left};
}

void append_font_quad(std::vector<HudFontVertex>& vertices, const std::array<HudFontVertex, 4>& quad) {
    for (const auto index : hud_glyph_indices) {
        vertices.push_back(quad[index]);
    }
}

std::optional<std::array<HudFontVertex, 4>> text_glyph_quad(const OpenDripHudText& text, uint8_t symbol,
                                                           float pen, float glyph_scale, const std::array<float, 3>& rgb,
                                                           float linear, float thickness, float wave) {
    const auto* glyph = sdf_text_atlas::find_glyph(symbol);
    if (!glyph || !glyph->width || !glyph->height) {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(glyph - sdf_text_atlas::glyphs);
    const auto& layout = hud_text_atlas_layout();
    const auto origin = layout.origin(index);
    const auto atlas_width = static_cast<float>(layout.width), atlas_height = static_cast<float>(layout.height);
    const float left = pen + glyph->x_offset;
    const float top = glyph->y_offset - 2 * sdf_text_atlas::font_padding;
    const HudFontVertex top_left{text.x + left * glyph_scale, text.y + top * glyph_scale,
                                 origin[0] / atlas_width, origin[1] / atlas_height, rgb, linear, thickness, wave};
    return font_quad(top_left, text.x + (left + glyph->width) * glyph_scale,
                     text.y + (top + glyph->height) * glyph_scale, top_left.u + glyph->width / atlas_width,
                     top_left.v + glyph->height / atlas_height);
}

void append_text_glyph(std::vector<HudFontVertex>& vertices, const OpenDripHudText& text, uint8_t symbol,
                       float pen, float glyph_scale, const std::array<float, 3>& rgb, float linear, float thickness,
                       float wave = 0.0f) {
    if (const auto quad = text_glyph_quad(text, symbol, pen, glyph_scale, rgb, linear, thickness, wave)) {
        append_font_quad(vertices, *quad);
    }
}

struct FontDrawCount {
    std::size_t full_draws = 1;
    GLsizei remaining_vertices = 0;
};

bool bind_hud_text_atlas(OpenDripHudGl& renderer, WorldRasterScope* textures) {
    const auto& gl = renderer.gl;
    if (hud_text_atlas_layout().source) {
        if (!renderer.prepare_text_atlas()) {
            return false;
        }
        bind_hud_source(textures, renderer.font.text_texture);
        return true;
    }
    if (!textures) {
        return renderer.text_atlas.bind(gl.ActiveTexture, gl.BindBuffer);
    }
    if (!renderer.prepare_text_atlas()) {
        return false;
    }
    bind_hud_source(textures, renderer.text_atlas.name());
    return true;
}

bool submit_font_vertices(OpenDripHudGl& renderer, const std::vector<HudFontVertex>& vertices, HudFontAtlas atlas,
                          const double* projection, float scale, bool shadow,
                          float minimum_alpha = -1.0f, const std::array<float, 3>& wave_color = white_wave,
                          FontDrawCount draws = {}, const std::array<float, 2>& text_translation = {0.0f, 0.0f},
                          float text_glyph_scale = 1.0f) {
    if (vertices.empty()) {
        return true;
    }
    const auto& gl = renderer.gl;
    const Bindings bindings(gl);
    auto* textures = renderer.window_frame_active() ? world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit, HudSampler::inherit, textures);
    auto& mesh = renderer.font;
    if (!mesh.initialize(gl)) {
        return false;
    }
    if (textures) {
        textures->select_texture_unit(hud_texture_unit);
    }
    if (atlas == HudFontAtlas::icons) {
        bind_hud_source(textures, mesh.icon_texture);
    } else if (!bind_hud_text_atlas(renderer, textures)) {
        return false;
    }
    if (!mesh.upload_vertices(gl, vertices)) {
        return false;
    }

    const FontDrawState state(renderer);
    if (textures) {
        textures->set_texture_enabled(true);
    }
    gl.use_program(mesh.program);
    gl.BindVertexArray(mesh.vao);
    const bool multichannel = atlas == HudFontAtlas::icons ? static_cast<bool>(hud_icon_msdf_source())
                                                         : static_cast<bool>(hud_text_atlas_layout().source);
    mesh.uniforms.upload(gl, projection, scale, multichannel, shadow, minimum_alpha, wave_color);
    gl.Uniform2f(mesh.uniforms.translation, text_translation[0], text_translation[1]);
    gl.Uniform1f(mesh.uniforms.glyph_scale, text_glyph_scale);
    gl.Uniform4f(mesh.uniforms.cached_style, 0, 0, 0, 0);
    for (std::size_t index = 0; index < draws.full_draws; ++index) {
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
    }
    if (draws.remaining_vertices) {
        glDrawArrays(GL_TRIANGLES, 0, draws.remaining_vertices);
    }
    return true;
}

class ImmediateFontGeometry {
public:
    ImmediateFontGeometry(const OpenDripHudText& text, std::size_t byte_count, HudFontStyle style, float wave,
                          std::vector<HudFontVertex>& vertices, std::vector<GLsizei>& prefix_vertices)
        : text_(text), style_(style), glyph_scale_(text.size / world_glyph_base_size), wave_(wave),
          vertices_(vertices), prefix_vertices_(prefix_vertices) {
        vertices_.clear();
        prefix_vertices_.clear();
        if (byte_count > immediate_glyph_cycle) {
            prefix_vertices_.resize(immediate_glyph_cycle);
        }
        vertices_.reserve(std::min(byte_count, immediate_glyph_cycle) * hud_glyph_indices.size());
    }

    void append(uint8_t glyph, float pen, const std::array<float, 3>& rgb) {
        // Blank quads advance the native ordinal even when they emit no visible vertices.
        const auto ordinal = glyph_count_++;
        if (ordinal >= immediate_glyph_cycle) {
            return;
        }
        append_text_glyph(vertices_, text_, glyph, pen, glyph_scale_, rgb, style_.linear_coverage ? 1.0f : 0.0f,
                          style_.thickness, wave_);
        if (!prefix_vertices_.empty()) {
            prefix_vertices_[ordinal] = static_cast<GLsizei>(vertices_.size());
        }
    }

    bool draw(OpenDripHudGl& renderer, const double* projection, float scale,
              const std::array<float, 3>& wave_color = white_wave,
              const std::array<float, 2>& text_translation = {0.0f, 0.0f}, float text_glyph_scale = 1.0f) const {
        if (glyph_count_ && vertices_.empty() && renderer.window_frame_active() && world_blend_tracked()) {
            // Native immediate text still changes state when its glyphs are all blank.
            auto* textures = world_texture_scope();
            if (textures) {
                textures->select_texture_unit(hud_texture_unit);
                if (!bind_hud_text_atlas(renderer, textures)) {
                    return false;
                }
            }
            const FontDrawState state(renderer);
            set_world_texture_enabled(true);
            return true;
        }
        FontDrawCount draws;
        if (glyph_count_ > immediate_glyph_cycle) {
            // Each index cycle selects the same geometry at the start of this fragment.
            draws.full_draws = glyph_count_ / immediate_glyph_cycle;
            const auto remainder = glyph_count_ % immediate_glyph_cycle;
            if (remainder != 0) {
                draws.remaining_vertices = prefix_vertices_[remainder - 1];
            }
        }
        return submit_font_vertices(renderer, vertices_, HudFontAtlas::text, projection, scale, style_.shadow,
                                    -1.0f, wave_color, draws, text_translation, text_glyph_scale);
    }

private:
    const OpenDripHudText& text_;
    const HudFontStyle style_;
    const float glyph_scale_;
    const float wave_;
    std::vector<HudFontVertex>& vertices_;
    std::vector<GLsizei>& prefix_vertices_;
    std::size_t glyph_count_ = 0;
};

// Allow the whole 44-entry catalog with three distinct fragments per row,
// while retaining the previous upper bound on cached text/vertex storage.
constexpr std::size_t immediate_cache_capacity = 256;
constexpr std::size_t immediate_cache_max_bytes = 2048;
constexpr std::size_t immediate_cache_total_bytes = 64 * immediate_cache_max_bytes;

std::uint64_t immediate_text_hash(const ImmediateTextKey& key) noexcept {
    // 0x14864 shares positions and UVs across all ARGB variants. Compare the
    // bytes as well, since two unrelated strings can have the same hash.
    return std::hash<std::string_view>{}(key.bytes) ^ key.panel;
}

template<typename Append>
void visit_immediate_glyphs(const ImmediateTextKey& key, Append append) {
    uint8_t glyph;
    float pen;
    if (key.panel) {
        HudPanelTextRun run(key.bytes, key.argb);
        std::array<float, 4> rgba;
        while (run.next(glyph, pen, rgba)) append(glyph, pen, rgba);
    } else {
        const auto rgb = font_rgb(key.argb);
        const std::array rgba{rgb[0], rgb[1], rgb[2], static_cast<float>(key.argb >> 24) / 255.0f};
        HudTextRun run(key.bytes, world_glyph_base_size);
        while (run.next(glyph, pen)) append(glyph, pen, rgba);
    }
}

bool upload_immediate_cache_geometry(OpenDripHudGl& renderer, ImmediateTextGeometry& geometry) {
    const auto& vertices = renderer.immediate_vertex_scratch;
    const auto& gl = renderer.gl;
    gl.GenVertexArrays(1, &geometry.vao);
    gl.GenBuffers(1, &geometry.vertex_buffer);
    if (!geometry.vao || !geometry.vertex_buffer ||
        !store(gl, array_buffer, geometry.vertex_buffer,
               static_cast<GLsizei>(vertices.size() * sizeof(CachedFontVertex)), vertices.data(), static_draw)) {
        return false;
    }
    gl.BindVertexArray(geometry.vao);
    constexpr GLsizei stride = sizeof(CachedFontVertex);
    attribute(gl, 0, 2, stride, offsetof(CachedFontVertex, x));
    attribute(gl, 1, 2, stride, offsetof(CachedFontVertex, u));
    gl.EnableVertexAttribArray(2);

    // All cached runs use the same unsigned-short quad sequence.
    if (!renderer.immediate_indices) {
        static constexpr auto indices = [] {
            std::array<GLushort, immediate_cache_max_bytes * hud_glyph_indices.size()> result{};
            for (std::size_t i = 0; i < result.size(); ++i) {
                result[i] = static_cast<GLushort>(4 * (i / 6) + hud_glyph_indices[i % 6]);
            }
            return result;
        }();
        GLuint buffer = 0;
        gl.GenBuffers(1, &buffer);
        if (!buffer || !store(gl, element_buffer, buffer, sizeof(indices), indices.data(), static_draw)) {
            if (buffer) gl.DeleteBuffers(1, &buffer);
            return false;
        }
        renderer.immediate_indices = buffer;
    } else {
        gl.BindBuffer(element_buffer, renderer.immediate_indices);
    }
    geometry.index_count = static_cast<GLsizei>(vertices.size() / 4 * hud_glyph_indices.size());
    return true;
}

using ImmediateCacheIterator = decltype(OpenDripHudGl::immediate_text_cache)::iterator;

ImmediateCacheIterator erase_immediate_cache_entry(OpenDripHudGl& renderer, ImmediateCacheIterator item) {
    renderer.immediate_text_bytes -= item->second.geometry->bytes.size();
    item->second.release(renderer.gl);
    return renderer.immediate_text_cache.erase(item);
}

ImmediateTextCacheEntry* cache_immediate_text(OpenDripHudGl& renderer, const ImmediateTextKey& key) {
    const auto hash = immediate_text_hash(key);
    auto& cache = renderer.immediate_text_cache;
    std::shared_ptr<ImmediateTextGeometry> geometry;
    const auto [first, last] = cache.equal_range(hash);
    for (auto item = first; item != last; ++item) {
        auto& entry = item->second;
        if (entry.geometry->panel != key.panel || std::string_view{entry.geometry->bytes} != key.bytes) continue;
        if (entry.argb == key.argb) {
            entry.last_use = ++renderer.immediate_text_cache_clock;
            entry.remaining = ImmediateTextCacheEntry::lifetime;
            ++renderer.immediate_text_cache_hits;
            return &entry;
        }
        if (!geometry) geometry = entry.geometry;
    }

    // 0x14470..0x14516 includes ARGB in the color key. Position/UV storage
    // survives until its last color expires; both timers refresh on every draw.
    const bool build_geometry = !geometry;
    if (build_geometry) geometry = std::make_shared<ImmediateTextGeometry>(renderer.gl, key);
    auto& vertices = renderer.immediate_vertex_scratch;
    auto& colors = renderer.immediate_color_scratch;
    vertices.clear();
    colors.clear();
    if (build_geometry) vertices.reserve(key.bytes.size() * 4);
    colors.reserve(key.bytes.size() * 4);
    visit_immediate_glyphs(key, [&](uint8_t glyph, float pen, const std::array<float, 4>& rgba) {
        if (build_geometry) {
            ++geometry->glyph_count;
            const auto quad = text_glyph_quad({}, glyph, pen, 1.0f, {}, 0, 0, 0);
            if (!quad) return;
            for (const auto& v : *quad) vertices.push_back({v.x, v.y, v.u, v.v});
        } else {
            const auto* metric = sdf_text_atlas::find_glyph(glyph);
            if (!metric || !metric->width || !metric->height) return;
        }
        colors.insert(colors.end(), 4, rgba);
    });

    while (cache.size() >= immediate_cache_capacity ||
           renderer.immediate_text_bytes + key.bytes.size() > immediate_cache_total_bytes) {
        const auto oldest = std::min_element(cache.begin(), cache.end(), [](const auto& a, const auto& b) {
            return a.second.last_use < b.second.last_use;
        });
        erase_immediate_cache_entry(renderer, oldest);
    }
    const auto item = cache.emplace(hash, ImmediateTextCacheEntry{
        geometry, key.argb, 0, ++renderer.immediate_text_cache_clock});
    auto& entry = item->second;
    if (!colors.empty()) {
        const auto& gl = renderer.gl;
        const VertexBindings saved(gl);
        gl.GenBuffers(1, &entry.color_buffer);
        if (!entry.color_buffer ||
            !store(gl, array_buffer, entry.color_buffer, static_cast<GLsizei>(colors.size() * sizeof(colors[0])),
                   colors.data(), static_draw) ||
            (build_geometry && !upload_immediate_cache_geometry(renderer, *geometry))) {
            entry.release(gl);
            cache.erase(item);
            return nullptr;
        }
        if (build_geometry) ++renderer.immediate_text_cache_uploads;
        ++renderer.immediate_color_uploads;
    }
    renderer.immediate_text_bytes += key.bytes.size();
    ++renderer.immediate_text_cache_misses;
    return &entry;
}

// Adjacent text fragments have no intervening host calls. Hold the state only
// for that run, ending it before any icon, streamed fallback or callback.
struct ImmediateTextPass {
    explicit ImmediateTextPass(OpenDripHudGl& renderer)
        : bindings(renderer.gl),
          texture(renderer.gl, hud_texture_unit, HudSampler::inherit,
                  renderer.window_frame_active() ? world_texture_scope() : nullptr) {}

    bool begin(OpenDripHudGl& renderer, const double* projection, float scale,
               const std::array<float, 3>& wave_color, bool shadow) {
        const auto& gl = renderer.gl;
        auto& mesh = renderer.font;
        if (!mesh.initialize(gl)) return false;
        if (texture.textures) texture.textures->select_texture_unit(hud_texture_unit);
        if (!bind_hud_text_atlas(renderer, texture.textures)) return false;
        state.emplace(renderer);
        if (texture.textures) texture.textures->set_texture_enabled(true);
        gl.use_program(mesh.program);
        mesh.uniforms.upload(gl, projection, scale, static_cast<bool>(hud_text_atlas_layout().source),
                             shadow, -1.0f, wave_color);
        draw_shadow = shadow;
        return true;
    }

    void draw(const OpenDripHudGl& renderer, const ImmediateTextCacheEntry& entry,
              const OpenDripHudText& text, HudFontStyle style, float wave) {
        const auto& gl = renderer.gl;
        const auto& uniforms = renderer.font.uniforms;
        if (draw_shadow != style.shadow) {
            draw_shadow = style.shadow;
            gl.Uniform1i(uniforms.shadow, draw_shadow);
        }
        // 0x1542e..0x1555c uploads style and phase after both native cache lookups.
        gl.Uniform4f(uniforms.cached_style, style.linear_coverage ? 1.0f : 0.0f, style.thickness, wave, 1.0f);
        gl.Uniform2f(uniforms.translation, text.x, text.y);
        gl.Uniform1f(uniforms.glyph_scale, text.size / world_glyph_base_size);
        auto& geometry = *entry.geometry;
        gl.BindVertexArray(geometry.vao);
        // 0x155c7..0x15618 updates the color attribute only on a color buffer change.
        if (geometry.bound_color != entry.color_buffer) {
            gl.BindBuffer(array_buffer, entry.color_buffer);
            gl.VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
            geometry.bound_color = entry.color_buffer;
        }
        glDrawElements(GL_TRIANGLES, geometry.index_count, GL_UNSIGNED_SHORT, nullptr);
    }

    Bindings bindings;
    HudTextureBinding texture;
    std::optional<FontDrawState> state;
    bool draw_shadow = false;
};

bool draw_immediate_text_internal(OpenDripHudGl& renderer, const OpenDripHudText& text, const double* projection,
                                  float scale, HudFontStyle style, float wave,
                                  const std::array<float, 3>& wave_color, bool panel,
                                  std::optional<ImmediateTextPass>& pass) {
    if (!renderer.prepare_text_atlas()) {
        return false;
    }
    if (!text.text || *text.text == '\0') {
        return true;
    }
    renderer.set_hud_alpha_test(false);
    const std::string_view bytes{text.text};
    if (bytes.size() > font_quad_capacity) {
        return false;
    }
    const std::array<float, 2> translation{text.x, text.y};
    const float glyph_scale = text.size / world_glyph_base_size;
    const ImmediateTextKey key{bytes, text.argb, panel};
    if (bytes.size() <= immediate_cache_max_bytes) {
        if (const auto* entry = cache_immediate_text(renderer, key)) {
            if (!entry->geometry->index_count) {
                if (entry->geometry->glyph_count && !pass && renderer.window_frame_active() && world_blend_tracked()) {
                    if (auto* textures = world_texture_scope()) {
                        textures->select_texture_unit(hud_texture_unit);
                        if (!bind_hud_text_atlas(renderer, textures)) return false;
                    }
                    const FontDrawState state(renderer);
                    set_world_texture_enabled(true);
                }
                return true;
            }
            if (!pass && !pass.emplace(renderer).begin(renderer, projection, scale, wave_color, style.shadow)) {
                return false;
            }
            pass->draw(renderer, *entry, text, style, wave);
            return true;
        }
    }
    pass.reset();
    const OpenDripHudText local_text{text.text, 0.0f, 0.0f, static_cast<float>(world_glyph_base_size), text.argb};
    ImmediateFontGeometry geometry(local_text, bytes.size(), style, wave, renderer.font_vertex_scratch,
                                   renderer.immediate_prefix_scratch);
    visit_immediate_glyphs(key, [&](uint8_t glyph, float pen, const std::array<float, 4>& rgba) {
        geometry.append(glyph, pen, {rgba[0], rgba[1], rgba[2]});
    });
    return geometry.draw(renderer, projection, scale, wave_color, translation, glyph_scale);
}

bool draw_immediate_text(OpenDripHudGl& renderer, const OpenDripHudText& text, const double* projection, float scale,
                         HudFontStyle style, float wave = 0.0f,
                         const std::array<float, 3>& wave_color = white_wave) {
    std::optional<ImmediateTextPass> pass;
    return draw_immediate_text_internal(renderer, text, projection, scale, style, wave, wave_color, false, pass);
}

bool submit_font_compute(OpenDripHudGl& renderer, const std::vector<HudGlyphInput>& glyphs, const double* projection,
                         float scale, float minimum_alpha, const std::array<float, 3>& wave_color) {
    const auto& gl = renderer.gl;
    if (!HudFontGpu::available(gl)) {
        return false;
    }
    // submit_font_compute never changes GL_ARRAY_BUFFER; keep the lighter binding snapshot.
    std::optional<ProgramVertexArrayBindings> bindings;
    if (!gl.window_program) bindings.emplace(gl);
    const StorageBindings storage(gl, hud_glyph_storage_slots);
    auto* textures = renderer.window_frame_active() ? world_texture_scope() : nullptr;
    const HudTextureBinding texture(gl, hud_texture_unit, HudSampler::inherit, textures);
    auto& gpu = renderer.font_gpu;
    if (!gpu.initialize(gl)) {
        return false;
    }
    if (textures) {
        textures->select_texture_unit(hud_texture_unit);
    }
    if (!bind_hud_text_atlas(renderer, textures)) {
        return false;
    }

    gpu.dispatch(gl, glyphs);
    const FontDrawState state(renderer);
    gl.use_program(gpu.draw);
    gl.BindVertexArray(gpu.vao);
    gpu.draw_uniforms.upload(gl, projection, scale, static_cast<bool>(hud_text_atlas_layout().source), false,
                             minimum_alpha, wave_color);
    for (std::size_t first = 0; first < glyphs.size();) {
        const auto style = glyphs[first].style;
        auto end = first + 1;
        while (end < glyphs.size() && glyphs[end].style == style) {
            ++end;
        }
        gl.Uniform1i(gpu.base_instance, static_cast<GLint>(first));
        gl.Uniform1i(gpu.draw_uniforms.shadow, (style & 2u) != 0);
        gl.DrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(hud_glyph_indices.size()), GL_UNSIGNED_SHORT,
                                 nullptr, static_cast<GLsizei>(end - first));
        first = end;
    }
    return true;
}

bool submit_batched_font(OpenDripHudGl& renderer, std::vector<HudGlyphInput>& glyphs, const double* projection,
                         float scale, bool legacy,
                         const std::array<float, 3>& wave_color = white_wave) {
    if (glyphs.empty()) {
        return true;
    }
    if (renderer.window_frame_active()) {
        if (world_blend_tracked()) {
            const FontDrawState state(renderer);
        }
        set_world_texture_enabled(true);
    }
    renderer.set_hud_alpha_test(true);
    const float minimum_alpha = legacy ? 0.1f : -1.0f;
    // The screen and world upload routines use the same mask ordering, including equal masks.
    sort_world_glyphs(glyphs.data(), glyphs.size());
    if (submit_font_compute(renderer, glyphs, projection, scale, minimum_alpha, wave_color)) {
        return true;
    }
    auto& vertices = renderer.font_vertex_scratch;
    vertices.clear();
    bool shadow = (glyphs.front().style & 2u) != 0;
    const auto submit = [&] {
        return submit_font_vertices(renderer, vertices, HudFontAtlas::text, projection, scale, shadow,
                                    minimum_alpha, wave_color);
    };
    for (const auto& glyph : glyphs) {
        const bool draw_shadow = (glyph.style & 2u) != 0;
        if (draw_shadow != shadow) {
            if (!submit()) {
                return false;
            }
            vertices.clear();
            shadow = draw_shadow;
        }
        if (glyph.rgba[3] != 0.0f) {
            const OpenDripHudText text{nullptr, glyph.position[0], glyph.position[1], glyph.size, 0};
            append_text_glyph(vertices, text, static_cast<uint8_t>(glyph.glyph), glyph.pen,
                              glyph.size / world_glyph_base_size, {glyph.rgba[0], glyph.rgba[1], glyph.rgba[2]},
                              static_cast<float>(glyph.linear), glyph.thickness, glyph.wave);
        }
    }
    return submit();
}

}

HudImmediateTextCacheStats hud_gl_immediate_text_cache_stats(const OpenDripHudGl& renderer) {
    HudImmediateTextCacheStats stats;
    stats.hits = renderer.immediate_text_cache_hits;
    stats.misses = renderer.immediate_text_cache_misses;
    stats.uploads = renderer.immediate_text_cache_uploads;
    stats.color_uploads = renderer.immediate_color_uploads;
    stats.entries = renderer.immediate_text_cache.size();
    return stats;
}

void hud_gl_advance_immediate_text_cache(OpenDripHudGl& renderer) {
    if (renderer.immediate_text_cache.empty() || !hud_gl_is_current(renderer)) return;
    // The two font caches at 0xe72b and 0xe7ab are maintained once per phase 6.
    for (auto item = renderer.immediate_text_cache.begin(); item != renderer.immediate_text_cache.end();) {
        if (--item->second.remaining == 0) {
            item = erase_immediate_cache_entry(renderer, item);
        } else {
            ++item;
        }
    }
}

void hud_gl_reset_immediate_text_cache_stats(OpenDripHudGl& renderer) {
    renderer.immediate_text_cache_hits = 0;
    renderer.immediate_text_cache_misses = 0;
    renderer.immediate_text_cache_uploads = 0;
    renderer.immediate_color_uploads = 0;
}

bool hud_gl_draw_font_icons(OpenDripHudGl& renderer, const HudFontIcon* icons, std::size_t count,
                            const double* projection, float scale, bool shadow) {
    if (count == 0) {
        return true;
    }
    if (count > font_quad_capacity || !renderer.font.prepare_icon_atlas(renderer.gl)) {
        return false;
    }
    auto& vertices = renderer.font_vertex_scratch;
    vertices.clear();
    vertices.reserve(count * hud_glyph_indices.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto& icon = icons[i];
        const auto& metric = hud_icon_metric(icon.glyph);
        if (metric.width == 0) {
            continue;
        }
        const auto bounds = hud_icon_bounds(icon.glyph, icon.size);
        constexpr float atlas_size = hud_icon_atlas_size;
        const HudFontVertex top_left{icon.x + bounds.x, icon.y + bounds.y,
                                     metric.atlas_x / atlas_size, metric.atlas_y / atlas_size,
                                     font_rgb(icon.argb), icon.linear_coverage ? 1.0f : 0.0f, icon.thickness};
        append_font_quad(vertices, font_quad(top_left, top_left.x + bounds.width, top_left.y + bounds.height,
                                             top_left.u + metric.width / atlas_size, top_left.v + metric.height / atlas_size));
    }
    if (!vertices.empty()) {
        renderer.set_hud_alpha_test(false);
    }
    return submit_font_vertices(renderer, vertices, HudFontAtlas::icons, projection, scale, shadow);
}

bool hud_gl_draw_font_text(OpenDripHudGl& renderer, const OpenDripHudText& text, const double* projection,
                           float scale, HudFontStyle style) {
    const float size = text.size == -1.0f ? 11.0f : text.size;
    if (!text.text || !(size > 0.0f) || !std::isfinite(text.x) || !std::isfinite(text.y)) {
        if (!renderer.prepare_text_atlas()) {
            return false;
        }
        if (text.text && *text.text != '\0') {
            renderer.set_hud_alpha_test(false);
        }
        return true;
    }
    const OpenDripHudText sized{text.text, text.x, text.y, size, text.argb};
    return draw_immediate_text(renderer, sized, projection, scale, style);
}

bool hud_gl_draw_panel_text(OpenDripHudGl& renderer, const HudPanelTextFragment* fragments, std::size_t count,
                            const double* projection, float scale, bool linear, bool legacy) {
    auto& glyphs = renderer.glyph_scratch;
    glyphs.clear();
    auto remaining = hud_text_batch_capacity;
    auto* slots = renderer.batched_text ? &remaining : nullptr;
    std::optional<ImmediateTextPass> pass;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& fragment = fragments[i];
        const auto& text = fragment.text;
        if (!text.text) {
            continue;
        }
        if (fragment.icon) {
            pass.reset();
            if (!hud_gl_draw_font_icons(renderer, &*fragment.icon, 1, projection, scale, true)) return false;
        }
        const bool empty = *text.text == '\0';
        // Immediate text initializes the atlas even for an empty title.
        if (slots && empty) {
            continue;
        }
        if (glyphs.empty() && !renderer.prepare_text_atlas()) {
            return false;
        }
        if (empty) {
            continue;
        }
        if (!slots) {
            if (!draw_immediate_text_internal(renderer, text, projection, scale,
                                              {linear, true, fragment.thickness}, 0.0f, white_wave, true, pass)) {
                return false;
            }
            continue;
        }
        const std::string_view bytes{text.text};
        HudPanelTextRun run(bytes, text.argb, slots);
        uint8_t glyph;
        float pen;
        std::array<float, 4> rgba;
        while (run.next(glyph, pen, rgba)) {
            constexpr uint32_t shadow_style = 2;
            glyphs.push_back({{text.x, text.y}, pen, 0.0f, rgba, text.size, glyph, shadow_style, 0.0f,
                              linear ? 1 : 0, fragment.thickness, {}});
        }
    }
    return submit_batched_font(renderer, glyphs, projection, scale, legacy);
}

bool hud_gl_draw_font_fragments(OpenDripHudGl& renderer, const std::vector<HudFontTextFragment>& fragments,
                                const double* projection, float scale, bool legacy,
                                const std::array<float, 3>& wave_color) {
    if (!renderer.batched_text) {
        std::optional<ImmediateTextPass> pass;
        for (const auto& fragment : fragments) {
            if (!draw_immediate_text_internal(renderer, fragment.text, projection, scale, fragment.style,
                                              fragment.wave, wave_color, false, pass)) {
                return false;
            }
        }
        return true;
    }

    auto& glyphs = renderer.glyph_scratch;
    glyphs.clear();
    auto remaining = hud_text_batch_capacity;
    for (const auto& fragment : fragments) {
        const auto& text = fragment.text;
        if (!text.text || *text.text == '\0') {
            continue;
        }
        if (glyphs.empty() && !renderer.prepare_text_atlas()) {
            return false;
        }
        const std::string_view bytes{text.text};
        const auto rgb = font_rgb(text.argb);
        const std::array<float, 4> rgba{rgb[0], rgb[1], rgb[2], static_cast<float>(text.argb >> 24) / 255.0f};
        const uint32_t style = (fragment.style.shadow ? 2u : 0u) + (fragment.wave != 0.0f ? 1u : 0u);
        const int linear = fragment.style.linear_coverage ? 1 : 0;
        HudBatchTextRun run(bytes, world_glyph_base_size, remaining);
        uint8_t glyph;
        float pen;
        while (run.next(glyph, pen)) {
            glyphs.push_back({{text.x * scale, text.y * scale}, pen, 0.0f, rgba,
                              text.size * scale, glyph, style, fragment.wave, linear,
                              fragment.style.thickness, {}});
        }
    }
    return submit_batched_font(renderer, glyphs, projection, 1.0f, legacy, wave_color);
}

bool hud_gl_draw_element_captions(OpenDripHudGl& renderer, const std::vector<HudElementCaption>& captions,
                                  const double* projection, bool legacy) {
    constexpr float thickness = 0.15f;
    if (!renderer.batched_text) {
        for (const auto& caption : captions) {
            const OpenDripHudText text{caption.text.c_str(), caption.x, caption.y, caption.size, caption.argb};
            if (!hud_gl_draw_font_text(renderer, text, projection, 1.0f, {false, caption.shadow, thickness})) {
                return false;
            }
        }
        return true;
    }
    auto& fragments = renderer.caption_fragment_scratch;
    fragments.clear();
    fragments.reserve(captions.size());
    for (const auto& text : captions) {
        fragments.push_back({{text.text.c_str(), text.x, text.y, text.size, text.argb}, {false, text.shadow, thickness}});
    }
    return hud_gl_draw_font_fragments(renderer, fragments, projection, 1.0f, legacy);
}

bool hud_gl_draw_line_pair(OpenDripHudGl& renderer, const std::array<float, 4>& first,
                           const std::array<float, 4>& second, const OpenDripHudColor& color,
                           const double* projection, const double* model, bool force_unit_width) {
    const auto& gl = renderer.gl;
    const Bindings bindings(gl);
    constexpr std::array<GLfloat, 4> vertices{0, 0, 1, 1};
    constexpr std::array<GLushort, 2> indices{0, 1};
    if (!renderer.lines.initialize(gl, line_vertex, line_fragment, vertices, indices)) {
        return false;
    }
    const GLuint program = renderer.lines.program;
    const bool window_frame = renderer.window_frame_active();
    std::optional<ColorState> color_state;
    if (!window_frame) {
        color_state.emplace(gl, HudScissor::inherit);
    }
    const BlendState blend(gl, HudBlendEquation::inherit, window_frame);
    if (!blend.tracked) {
        blend.set_enabled(true);
        blend.set_factors(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    gl.use_program(program);
    gl.BindVertexArray(renderer.lines.vao);
    upload_matrix(gl, gl.GetUniformLocation(program, "projection"), projection);
    gl.Uniform4f(gl.GetUniformLocation(program, "line_color"), color.red, color.green, color.blue, color.alpha);
    const GLint model_uniform = gl.GetUniformLocation(program, "model_view");
    GLfloat previous_width = 1.0f;
    if (force_unit_width) {
        if (!window_frame) {
            glGetFloatv(GL_LINE_WIDTH, &previous_width);
        }
        glLineWidth(1.0f);
    }
    for (const auto* segment : {&first, &second}) {
        const auto& [x, y, width, height] = *segment;
        std::array<double, 16> transform{};
        for (size_t row = 0; row < 4; ++row) {
            transform[row] = model[row] * width;
            transform[row + 4] = model[row + 4] * height;
            transform[row + 12] = (model[row + 4] * y + model[row] * x) + model[row + 12];
        }
        upload_matrix(gl, model_uniform, transform.data());
        glDrawElements(GL_LINES, 2, GL_UNSIGNED_SHORT, nullptr);
    }
    if (force_unit_width && previous_width != 1.0f) {
        glLineWidth(previous_width);
    }
    return true;
}

bool hud_gl_draw_arrows(OpenDripHudGl& renderer, const std::vector<FireballWarningArrow>& arrows,
                        const double* projection) {
    if (arrows.empty()) {
        return true;
    }
    const auto& gl = renderer.gl;
    const Bindings bindings(gl);
    constexpr std::array<GLfloat, 12> vertices{
        0, 0.5f, 0.5f, 1,
        -0.5f, -0.5f, 0, 0,
        0.5f, -0.5f, 1, 0,
    };
    constexpr std::array<GLushort, 3> indices{0, 2, 1};
    if (!renderer.arrow_mesh.initialize(gl, arrow_vertex, arrow_fragment, vertices, indices, true)) {
        return false;
    }

    const auto program = renderer.arrow_mesh.program;
    std::optional<ColorState> color;
    const bool window_frame = renderer.window_frame_active();
    if (!window_frame) {
        color.emplace(gl, HudScissor::inherit);
    }
    const BlendState blend(gl, HudBlendEquation::inherit, window_frame);
    blend.set_enabled(true);
    blend.set_factors(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl.use_program(program);
    gl.BindVertexArray(renderer.arrow_mesh.vao);
    upload_matrix(gl, gl.GetUniformLocation(program, "projection"), projection);
    const GLint model_location = gl.GetUniformLocation(program, "model_view");
    const GLint dimensions_location = gl.GetUniformLocation(program, "dimensions");
    const GLint fill_location = gl.GetUniformLocation(program, "fill_color");
    for (const auto& arrow : arrows) {
        if (arrow.width <= 0.0f || arrow.height <= 0.0f) {
            continue;
        }
        const double radians = arrow.rotation * 0.017453292519943295;
        const double cosine = std::cos(radians);
        const double sine = std::sin(radians);
        const double width = 2.0 * arrow.width;
        const double height = 2.0 * arrow.height;
        const double model[]{cosine * width, sine * width, 0, 0,
                             -sine * height, cosine * height, 0, 0,
                             0, 0, 0, 0,
                             arrow.x, arrow.y, 0, 1};
        upload_matrix(gl, model_location, model);
        gl.Uniform2f(dimensions_location, arrow.width, arrow.height);
        gl.Uniform4f(fill_location, arrow.red, arrow.green, arrow.blue, arrow.alpha);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(indices.size()), GL_UNSIGNED_SHORT, nullptr);
    }
    return true;
}

}
