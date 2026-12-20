#include "item_esp_labels_gl.hpp"
#include "equipment_glint_atlas_gl.hpp"
#include "equipment_icon_atlas_gl.hpp"
#include "equipment_icons.hpp"
#include "sdf_text_atlas_gl.hpp"
#include "world_glyph_batch.hpp"
#include "world_glyph_compute.hpp"
#include "world_glyph_fragment.hpp"

#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"
#include "../../modules/visual/name_tags_background.hpp"
#include "../shader_storage_bindings.hpp"
#include "../world_depth_gl.hpp"
#include "../world_frustum.hpp"
#include "../../win_filetime.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

namespace opendrip {
namespace {

using sdf_text_atlas::atlas_height;
using sdf_text_atlas::atlas_width;
using sdf_text_atlas::find_glyph;
using sdf_text_atlas::font_padding;
using sdf_text_atlas::glyph_origin;
using sdf_text_atlas::glyphs;

constexpr GLenum vertex_shader = 0x8b31;
constexpr GLenum fragment_shader = 0x8b30;
constexpr GLenum compute_shader = 0x91b9;
constexpr GLenum compile_status = 0x8b81;
constexpr GLenum link_status = 0x8b82;
constexpr GLenum current_program = 0x8b8d;
constexpr GLenum vertex_array_binding = 0x85b5;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum array_buffer_binding = 0x8894;
constexpr GLenum element_array_buffer = 0x8893;
constexpr GLenum stream_draw = 0x88e0;
constexpr GLenum static_draw = 0x88e4;
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLenum dynamic_copy = 0x88ea;
constexpr GLenum buffer_size = 0x8764;
constexpr GLenum storage_barrier = 0x2000;
constexpr GLenum blend_source_rgb = 0x80c9;
constexpr GLenum blend_destination_rgb = 0x80c8;
constexpr GLenum blend_source_alpha = 0x80cb;
constexpr GLenum blend_destination_alpha = 0x80ca;
constexpr GLenum active_texture = 0x84e0;
constexpr GLenum texture0 = 0x84c0;
constexpr GLuint atlas_unit = 4;
constexpr GLuint glint_unit = 5;
constexpr GLenum sampler_binding = 0x8919;
constexpr GLenum context_profile_mask = 0x9126;
constexpr GLint core_profile_bit = 0x0001;

constexpr char vertex_source[] = R"glsl(#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 atlas_uv;
layout(location = 2) in vec4 tint;
layout(location = 3) in vec3 glyph_style;
layout(location = 4) in vec2 glyph_sampling;
uniform mat4 projection, model_view;
uniform float clip_bias;
out vec2 uv;
out vec4 rgba;
flat out float glint;
flat out float shadow_enabled;
flat out float thickness;
flat out int linear_filtering;
void main() {
    gl_Position = projection * model_view * vec4(position, 1.0);
    gl_Position.z += clip_bias + glyph_style.x;
    uv = atlas_uv;
    rgba = tint;
    glint = glyph_style.y;
    shadow_enabled = glyph_style.z;
    thickness = glyph_sampling.y;
    linear_filtering = int(glyph_sampling.x);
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
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform4fv, GLint, GLsizei, const GLfloat*)
    LOAD_GL(void, GenVertexArrays, GLsizei, GLuint*)
    LOAD_GL(void, DeleteVertexArrays, GLsizei, const GLuint*)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteBuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, BufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, const void*)
    LOAD_GL(void, GetBufferParameteri64v, GLenum, GLenum, std::int64_t*)
    LOAD_GL(void, EnableVertexAttribArray, GLuint)
    LOAD_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)
    LOAD_GL(void, VertexAttribIPointer, GLuint, GLint, GLenum, GLsizei, const void*)
    LOAD_GL(void, BindBufferBase, GLenum, GLuint, GLuint)
    LOAD_GL(void, BindBufferRange, GLenum, GLuint, GLuint, std::ptrdiff_t, std::ptrdiff_t)
    LOAD_GL(void, GetIntegeri_v, GLenum, GLuint, GLint*)
    LOAD_GL(void, GetInteger64i_v, GLenum, GLuint, std::int64_t*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
    LOAD_GL(void, ActiveTexture, GLenum)
    LOAD_GL(void, BindSampler, GLuint, GLuint)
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
            !GetUniformLocation || !UseProgram || !UniformMatrix4fv || !Uniform1f || !Uniform1i ||
            !GenVertexArrays || !DeleteVertexArrays || !BindVertexArray || !GenBuffers || !DeleteBuffers ||
            !BindBuffer || !BufferData || !EnableVertexAttribArray || !VertexAttribPointer ||
            !ActiveTexture || !BindSampler || !BlendFuncSeparate ||
            !GetStringi || !Enablei || !Disablei || !IsEnabledi) {
            return false;
        }
        GLint major = 0;
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        if (major >= 4) {
            return BlendFuncSeparatei != nullptr;
        }
        BlendFuncSeparatei = nullptr;
        GLint count = 0;
        glGetIntegerv(0x821d, &count); // GL_NUM_EXTENSIONS
        for (GLint index = 0; index < count; ++index) {
            const auto* name = reinterpret_cast<const char*>(GetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
            if (name && std::strcmp(name, "GL_ARB_draw_buffers_blend") == 0) {
                BlendFuncSeparatei = gl_proc<BlendFuncSeparateiFunction>("glBlendFuncSeparateiARB");
                return BlendFuncSeparatei != nullptr;
            }
        }
        return true;
    }

    bool compute_available() const {
        GLint major = 0, minor = 0;
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
        return (major > 4 || (major == 4 && minor >= 3)) && Uniform2f && Uniform4fv && VertexAttribIPointer &&
               BindBufferBase && BindBufferRange && GetIntegeri_v && GetInteger64i_v && GetBufferParameteri64v &&
               BufferSubData && DispatchCompute && MemoryBarrier && DrawElementsInstanced;
    }

    void blend(GLenum src_rgb, GLenum dst_rgb, GLenum src_alpha, GLenum dst_alpha) const {
        if (BlendFuncSeparatei) {
            BlendFuncSeparatei(0, src_rgb, dst_rgb, src_alpha, dst_alpha);
        } else {
            BlendFuncSeparate(src_rgb, dst_rgb, src_alpha, dst_alpha);
        }
    }
};

struct TextureBinding {
    explicit TextureBinding(const Gl& api, GLuint index = atlas_unit, WorldRasterScope* world = nullptr)
        : gl(api), index(index), world(world) {
        if (world) {
            world->select_texture_unit(index);
            glGetIntegerv(sampler_binding, &sampler);
        } else {
            glGetIntegerv(active_texture, &previous_unit);
            gl.ActiveTexture(texture0 + index);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            glGetIntegerv(sampler_binding, &sampler);
        }
        gl.BindSampler(index, 0);
    }

    ~TextureBinding() {
        if (!world) {
            gl.ActiveTexture(texture0 + index);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
            gl.ActiveTexture(static_cast<GLenum>(previous_unit));
        }
        gl.BindSampler(index, static_cast<GLuint>(sampler));
    }

    TextureBinding(const TextureBinding&) = delete;
    TextureBinding& operator=(const TextureBinding&) = delete;

    const Gl& gl;
    const GLuint index;
    WorldRasterScope* const world;
    GLint previous_unit = texture0;
    GLint texture = 0;
    GLint sampler = 0;
};

struct GlintUniforms {
    bool locate(const Gl& gl, GLuint program) {
        atlas = gl.GetUniformLocation(program, "glint_atlas");
        enabled = gl.GetUniformLocation(program, "use_glint_atlas");
        time1 = gl.GetUniformLocation(program, "glint_time1");
        time2 = gl.GetUniformLocation(program, "glint_time2");
        return atlas >= 0 && enabled >= 0 && time1 >= 0 && time2 >= 0;
    }

    void set(const Gl& gl, bool have_texture) const {
        gl.Uniform1i(atlas, glint_unit);
        gl.Uniform1i(enabled, have_texture);
        if (have_texture) {
            const auto phases = world_glyph_glint_phases(windows_filetime_ticks());
            gl.Uniform1f(time1, phases.time1);
            gl.Uniform1f(time2, phases.time2);
        }
    }

    GLint atlas = -1, enabled = -1, time1 = -1, time2 = -1;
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

enum class DrawPass { world_glyphs, immediate_text, cpu_background, published_background };

constexpr bool is_background(DrawPass pass) {
    return pass == DrawPass::cpu_background || pass == DrawPass::published_background;
}

struct DrawState {
    DrawState(const Gl& api, bool compatibility_alpha, DrawPass pass, WorldGlyphDrawState inherited,
              PlayerBlend blend = PlayerBlend::premultiplied)
        : gl(api), scoped(WorldRasterScope::current() != nullptr), restore_blend(!world_blend_tracked()),
          alpha_enabled(compatibility_alpha && !world_alpha_tracked() && glIsEnabled(GL_ALPHA_TEST)), pass(pass),
          change_cull_mode(inherited.cull_back), inherit_raster(scoped || inherited.inherit_raster) {
        glGetIntegerv(current_program, &program);
        if (restore_blend) {
            glGetIntegerv(blend_source_rgb, &src_rgb);
            glGetIntegerv(blend_destination_rgb, &dst_rgb);
            glGetIntegerv(blend_source_alpha, &src_alpha);
            glGetIntegerv(blend_destination_alpha, &dst_alpha);
        }
        const bool published = pass == DrawPass::published_background;
        if (published || change_cull_mode) {
            glGetIntegerv(GL_CULL_FACE_MODE, &cull_mode);
        }
        if (published) {
            glGetIntegerv(GL_FRONT_FACE, &front_face);
        }
        if (alpha_enabled) {
            glDisable(GL_ALPHA_TEST);
        }
        if (scoped && pass == DrawPass::immediate_text) {
            enable_world_cull_test();
        }
        if (restore_blend) {
            if (blend == PlayerBlend::disabled) {
                gl.Disablei(GL_BLEND, 0);
            } else {
                const GLenum source = blend == PlayerBlend::source_alpha ? GL_SRC_ALPHA : GL_ONE;
                gl.Enablei(GL_BLEND, 0);
                gl.blend(source, GL_ONE_MINUS_SRC_ALPHA, source, GL_ONE_MINUS_SRC_ALPHA);
            }
        } else if (pass == DrawPass::immediate_text) {
            set_world_blend_enabled(true);
            set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
        if (pass == DrawPass::immediate_text) {
            set_world_alpha_test(false);
        }
        if (!inherit_raster && !depth_enabled) {
            glEnable(GL_DEPTH_TEST);
        }
        if (!inherit_raster && (pass != DrawPass::world_glyphs || inherited.depth_write)) {
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
            if (!depth_write) {
                glDepthMask(GL_TRUE);
            }
        }
        if (published) {
            if (!inherit_raster) {
                glDisable(GL_CULL_FACE);
            }
        } else {
            if (!inherit_raster) {
                glEnable(GL_CULL_FACE);
            }
            if (change_cull_mode) {
                glCullFace(GL_BACK);
            }
        }
    }

    ~DrawState() {
        gl.UseProgram(static_cast<GLuint>(program));
        if (restore_blend) {
            gl.blend(src_rgb, dst_rgb, src_alpha, dst_alpha);
            blend_enabled ? gl.Enablei(GL_BLEND, 0) : gl.Disablei(GL_BLEND, 0);
        }
        const bool published = pass == DrawPass::published_background;
        if (!inherit_raster) {
            if (!depth_enabled) {
                glDisable(GL_DEPTH_TEST);
            }
            cull_enabled ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        }
        if (published || change_cull_mode) {
            glCullFace(cull_mode);
        }
        if (published) {
            glFrontFace(front_face);
        }
        if (!depth_write) {
            glDepthMask(GL_FALSE);
        }
        if (alpha_enabled) {
            glEnable(GL_ALPHA_TEST);
        }
    }

    const Gl& gl;
    const bool scoped;
    const bool restore_blend;
    const bool blend_enabled = restore_blend && gl.IsEnabledi(GL_BLEND, 0) == GL_TRUE;
    const bool depth_enabled = glIsEnabled(GL_DEPTH_TEST) != GL_FALSE;
    const bool cull_enabled = glIsEnabled(GL_CULL_FACE) != GL_FALSE;
    const bool alpha_enabled;
    const DrawPass pass;
    const bool change_cull_mode;
    const bool inherit_raster;
    GLboolean depth_write = GL_TRUE;
    GLint program = 0;
    GLint src_rgb = GL_ONE;
    GLint dst_rgb = GL_ZERO;
    GLint src_alpha = GL_ONE;
    GLint dst_alpha = GL_ZERO;
    GLint cull_mode = GL_BACK;
    GLint front_face = GL_CCW;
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

using Point = std::array<GLfloat, 3>;
using Matrix = std::array<GLfloat, 16>;

GLuint make_program(const Gl& gl, std::initializer_list<std::pair<GLenum, const char*>> sources) {
    const auto program = gl.CreateProgram();
    if (!program) {
        return 0;
    }
    for (const auto& [type, source] : sources) {
        const auto shader = make_shader(gl, type, source);
        if (!shader) {
            gl.DeleteProgram(program);
            return 0;
        }
        gl.AttachShader(program, shader);
        gl.DeleteShader(shader);
    }
    gl.LinkProgram(program);
    GLint linked = GL_FALSE;
    gl.GetProgramiv(program, link_status, &linked);
    if (!linked) {
        gl.DeleteProgram(program);
        return 0;
    }
    return program;
}

struct Vertex {
    Point position;
    std::array<GLfloat, 2> uv;
    std::array<GLfloat, 4> rgba;
    // Clip-space bias, glint intensity (negative for text), and text shadow.
    std::array<GLfloat, 3> glyph_style{0.f, -1.f, 0.f};
    std::array<GLfloat, 2> glyph_sampling{};
};

constexpr float world_text_depth_bias = 0.005f;
constexpr float world_text_thickness = 0.15f;
using equipment_icons::quad_triangles;

template<class T, size_t N>
bool finite(const std::array<T, N>& components) {
    return std::all_of(components.begin(), components.end(), [](T value) { return std::isfinite(value); });
}

float interpolate(float previous, float current, float partial) {
    return previous + (current - previous) * partial;
}

float previous_eye_height(const DroppedItemLabelPose& pose) {
    return pose.previous_eye_height == -1.f ? pose.eye_height : pose.previous_eye_height;
}

struct Billboard {
    Point x_axis;
    Point y_axis;
    float eye;
    float partial;
    WorldFrustum frustum;
};

Billboard make_billboard(const DroppedItemLabelPose& pose, const FireballWarningCamera& camera) {
    constexpr float radians_per_degree = 0.017453292519943295f;
    constexpr float scale = -0.025f;
    const auto partial = camera.partial;
    const float yaw = -interpolate(pose.previous_yaw, pose.yaw, partial) * radians_per_degree;
    const float pitch = interpolate(pose.previous_pitch, pose.pitch, partial) * radians_per_degree;
    const float cos_yaw = std::cos(yaw);
    const float sin_yaw = std::sin(yaw);
    const float cos_pitch = std::cos(pitch);
    const float sin_pitch = std::sin(pitch);
    return {{scale * cos_yaw, 0.0f, -scale * sin_yaw},
            {scale * sin_yaw * sin_pitch, scale * cos_pitch, scale * cos_yaw * sin_pitch},
            pose.eye_relative ? interpolate(previous_eye_height(pose), pose.eye_height, partial) : 0.0f,
            partial, world_frustum(camera.model_view, camera.projection)};
}

bool visible(const WorldFrustum& planes, const Point& point) {
    return std::none_of(planes.begin(), planes.end(), [&point](const auto& plane) {
        return plane[0] * point[0] + plane[1] * point[1] + plane[2] * point[2] + plane[3] <= -2.0f;
    });
}

float color_channel(uint32_t argb, unsigned shift) {
    return static_cast<float>((argb >> shift) & 0xffu) / 255.0f;
}

void append_glyph(std::vector<Vertex>& vertices, const Point& x_axis, const Point& y_axis, const Point& anchor,
                  const Point& rgb, const std::array<double, 2>& offset, float pen, float scale, uint8_t symbol,
                  float depth_bias, bool shadow, bool linear_filtering = true) {
    const auto entry = find_glyph(symbol);
    if (!entry || entry->width == 0 || entry->height == 0) {
        return;
    }
    const auto& glyph = *entry;
    const auto origin = glyph_origin(static_cast<size_t>(entry - std::begin(glyphs)));
    const float left = static_cast<float>(offset[0]) + (glyph.x_offset + pen) * scale;
    const float top = static_cast<float>(offset[1]) + (glyph.y_offset - 2 * font_padding) * scale;
    for (const size_t corner : quad_triangles) {
        const int dx = (corner & 1) ? glyph.width : 0;
        const int dy = (corner & 2) ? glyph.height : 0;
        const float x = left + dx * scale;
        const float y = top + dy * scale;
        Point position;
        for (size_t axis = 0; axis < position.size(); ++axis) {
            position[axis] = anchor[axis] + x * x_axis[axis] + y * y_axis[axis];
        }
        vertices.push_back({position,
                            {static_cast<float>(origin[0] + dx) / atlas_width,
                             static_cast<float>(origin[1] + dy) / atlas_height},
                            {rgb[0], rgb[1], rgb[2], 1.f}, {depth_bias, -1.f, shadow ? 1.f : 0.f},
                            {linear_filtering ? 1.f : 0.f, world_text_thickness}});
    }
}

void append_tag_run(std::vector<Vertex>& vertices, const PlayerTagLine& line, const Point& x_axis,
                    const Point& y_axis, const Point& anchor, double local_y_bias, float depth_bias, bool shadow) {
    if ((line.argb >> 24) == 0 || !finite(line.offset) || !finite(x_axis) || !finite(y_axis) || !finite(anchor)) {
        return;
    }
    Point rgb{color_channel(line.argb, 16), color_channel(line.argb, 8), color_channel(line.argb, 0)};
    HudFormattedTextRun run(line.text, world_glyph_base_size, rgb, HudTextColorCodes::section);
    const std::array<double, 2> offset{line.offset[0], line.offset[1] + local_y_bias};
    uint8_t glyph = 0;
    float pen = 0.f;
    while (run.next(glyph, pen, rgb)) {
        append_glyph(vertices, x_axis, y_axis, anchor, rgb, offset, pen, player_tag_font_size / world_glyph_base_size,
                     glyph, depth_bias, shadow);
    }
}

void append_tag_background(std::vector<Vertex>& vertices, const PlayerTagBackground& tag) {
    if (!finite(tag.model) || !finite(tag.rgba)) {
        return;
    }
    for (const auto index : player_tag_background_indices) {
        const auto& point = player_tag_background_vertices[index];
        Point position;
        for (size_t axis = 0; axis < position.size(); ++axis) {
            position[axis] = static_cast<float>(tag.model[axis] * point[0] + tag.model[axis + 4] * point[1] +
                                                tag.model[axis + 12]);
        }
        vertices.push_back({position, {}, tag.rgba});
    }
}

struct TagBillboard {
    Point anchor, x_axis, y_axis;
};

template<class Tag>
std::optional<TagBillboard> make_tag_billboard(const Billboard& view, const Tag& tag) {
    TagBillboard placed{{}, view.x_axis, view.y_axis};
    auto& anchor = placed.anchor;
    for (size_t axis = 0; axis < anchor.size(); ++axis) {
        anchor[axis] = interpolate(static_cast<float>(tag.previous_position[axis]),
                                   static_cast<float>(tag.position[axis]), view.partial);
    }
    anchor[1] -= view.eye;
    if (tag.sneaking) {
        anchor[1] -= 0.125f;
    }
    if (!finite(anchor) || !visible(view.frustum, anchor)) {
        return std::nullopt;
    }
    const float distance_squared = anchor[0] * anchor[0] + anchor[1] * anchor[1] + anchor[2] * anchor[2];
    if (tag.scoreboard && distance_squared < 100.f) {
        anchor[1] += 0.2760000345f;
    }
    if (tag.height > 0.f) {
        anchor[1] += tag.height + 0.5f - (tag.sneaking ? 0.25f : 0.f);
    }
    const float scale = !tag.fixed_scale && distance_squared > 56.25f ? std::sqrt(distance_squared) / 7.5f : 1.f;
    for (size_t axis = 0; axis < anchor.size(); ++axis) {
        placed.x_axis[axis] *= scale;
        placed.y_axis[axis] *= scale;
    }
    if (!finite(placed.anchor) || !finite(placed.x_axis) || !finite(placed.y_axis)) {
        return std::nullopt;
    }
    return placed;
}

void append_text_glyph(std::vector<Vertex>& vertices, const Billboard& view, const WorldTextGlyph& glyph) {
    if (glyph.alpha == 0.f || !finite(glyph.placement.offset)) {
        return;
    }
    if (const auto placed = make_tag_billboard(view, glyph.placement)) {
        const std::array<double, 2> offset{glyph.placement.offset[0], static_cast<float>(glyph.placement.offset[1]) + 1.f};
        append_glyph(vertices, placed->x_axis, placed->y_axis, placed->anchor, glyph.rgb, offset,
                     glyph.pen, glyph.scale, glyph.symbol, world_text_depth_bias, glyph.style >= 2, glyph.linear_filter);
    }
}

void append_equipment_glyph(std::vector<Vertex>& vertices, const Billboard& view,
                            const PlayerTagEquipmentGlyph& glyph) {
    if (glyph.rgba[3] <= 0.1f || !finite(glyph.offset)) {
        return;
    }
    const auto placed = make_tag_billboard(view, glyph);
    if (!placed) {
        return;
    }
    const float scale = glyph.size / 12.f;
    for (const auto& quad : equipment_icons::shape(glyph.glyph)) {
        for (const size_t corner : quad_triangles) {
            const auto [u, v] = quad[corner];
            const float x = glyph.offset[0] + (glyph.glyph_x_offset + u) * scale;
            const float y = (glyph.offset[1] + 1.f) + (glyph.glyph_y_offset + v) * scale;
            Point position;
            for (size_t axis = 0; axis < position.size(); ++axis) {
                position[axis] = placed->anchor[axis] + x * placed->x_axis[axis] + y * placed->y_axis[axis];
            }
            vertices.push_back({position, {u / equipment_icons::tile_size, v / equipment_icons::tile_size},
                                glyph.rgba, {glyph.depth_bias, glyph.glint}});
        }
    }
}

// Both world fonts use the same std430 input record and output stride.
static_assert(sizeof(PlayerTagEquipmentGlyph) == 112 && offsetof(PlayerTagEquipmentGlyph, offset) == 0x20 &&
              offsetof(PlayerTagEquipmentGlyph, rgba) == 0x30 && offsetof(PlayerTagEquipmentGlyph, glyph) == 0x44 &&
              offsetof(PlayerTagEquipmentGlyph, fixed_scale) == 0x64);
constexpr std::size_t glyph_output_size = 128;
constexpr GLuint glyph_group_size = 64;
constexpr std::array<GLuint, 3> glyph_storage_slots{0, 3, 2};
constexpr std::array<std::uint16_t, 6> glyph_indices{3, 1, 0, 3, 2, 1};
constexpr std::size_t equipment_metrics_count = 49;

struct GlyphMetric {
    std::int32_t x, y, width, height, x_offset, y_offset, advance, padding;
};
static_assert(sizeof(GlyphMetric) == 32);

struct EquipmentVertex {
    equipment_icons::IconPoint position;
    GLuint glyph;
};

struct WorldGlyphFont {
    float padding, height, base_size, image_width, image_height;
};
constexpr WorldGlyphFont text_font{font_padding, 155.f, world_glyph_base_size, atlas_width, atlas_height};
constexpr WorldGlyphFont equipment_font{0.f, equipment_icons::tile_size, 12.f, 768.f, equipment_icons::tile_size};

PlayerTagEquipmentGlyph pack_world_text(const WorldTextGlyph& glyph) {
    const auto& placement = glyph.placement;
    const auto anchor = [](const std::array<double, 3>& point) {
        return std::array{static_cast<float>(point[0]), static_cast<float>(point[1]), static_cast<float>(point[2]), 1.f};
    };
    const auto entry = find_glyph(glyph.symbol);
    PlayerTagEquipmentGlyph input{
        anchor(placement.position), anchor(placement.previous_position),
        {static_cast<float>(placement.offset[0]), static_cast<float>(placement.offset[1])}, glyph.pen, 0.f,
        {glyph.rgb[0], glyph.rgb[1], glyph.rgb[2], glyph.alpha}, glyph.scale * world_glyph_base_size,
        entry ? static_cast<std::int32_t>(entry - std::begin(glyphs)) : 0,
        glyph.style, 0.f, glyph.linear_filter, world_text_thickness, placement.scoreboard, placement.height,
        placement.sneaking, placement.fixed_scale, {},
    };
    if (!entry || !entry->width || !entry->height || !finite(input.position) || !finite(input.previous_position) ||
        !finite(input.offset)) {
        input.rgba[3] = 0.f;
    }
    return input;
}

struct WorldGlyphGpu {
    struct FontBuffers {
        std::array<GLuint, 3> names{};
        GLsizei count = 0;
        GLsizei capacity = 0;
        GLsizei input_capacity = 0;
    };

    bool initialize(const Gl& gl) {
        if (attempted) {
            return ready;
        }
        attempted = true;
        if (!gl.compute_available()) {
            return false;
        }
        compute = make_program(gl, {{compute_shader, world_glyph_compute}});
        draw = make_program(gl, {{vertex_shader, world_glyph_vertex}, {fragment_shader, world_glyph_fragment}});
        if (!compute || !draw) {
            return false;
        }
        glyph_count = gl.GetUniformLocation(compute, "glyphCount");
        partial = gl.GetUniformLocation(compute, "partialTick");
        eye = gl.GetUniformLocation(compute, "eyeHeight");
        previous_eye = gl.GetUniformLocation(compute, "prevEyeHeight");
        pitch = gl.GetUniformLocation(compute, "cameraPitch");
        yaw = gl.GetUniformLocation(compute, "cameraYaw");
        protocol = gl.GetUniformLocation(compute, "protocolVersion");
        padding = gl.GetUniformLocation(compute, "fontPadding");
        font_height = gl.GetUniformLocation(compute, "fontHeight");
        font_base = gl.GetUniformLocation(compute, "fontImageSize");
        image_width = gl.GetUniformLocation(compute, "imageWidth");
        image_height = gl.GetUniformLocation(compute, "imageHeight");
        constexpr std::array frustum_names{"frustum1", "frustum2", "frustum3", "frustum4", "frustum5", "frustum6"};
        std::transform(frustum_names.begin(), frustum_names.end(), frustum.begin(),
                       [&](const char* name) { return gl.GetUniformLocation(compute, name); });
        projection = gl.GetUniformLocation(draw, "projection");
        view = gl.GetUniformLocation(draw, "model_view");
        atlas_sampler = gl.GetUniformLocation(draw, "atlas");
        textured = gl.GetUniformLocation(draw, "textured");
        alpha_minimum = gl.GetUniformLocation(draw, "alpha_minimum");
        if (!glint.locate(gl, draw)) {
            return false;
        }
        draw_icons = gl.GetUniformLocation(draw, "draw_icons");
        equipment_textured = gl.GetUniformLocation(draw, "equipment_textured");
        draw_shadow = gl.GetUniformLocation(draw, "draw_shadow");
        base_instance = gl.GetUniformLocation(draw, "baseInstance");
        if (draw_icons < 0 || equipment_textured < 0 || draw_shadow < 0 || base_instance < 0) {
            return false;
        }

        const VertexBinding vertices(gl);
        const StorageBindings storage(gl, glyph_storage_slots);
        gl.GenVertexArrays(1, &text_vao);
        gl.GenVertexArrays(1, &equipment_vao);
        gl.GenBuffers(1, &text_indices);
        gl.GenBuffers(1, &equipment_vertices);
        for (auto* buffer : {&text, &equipment}) {
            gl.GenBuffers(static_cast<GLsizei>(buffer->names.size()), buffer->names.data());
            if (std::find(buffer->names.begin(), buffer->names.end(), 0u) != buffer->names.end()) {
                return false;
            }
        }
        if (!text_vao || !equipment_vao || !text_indices || !equipment_vertices) {
            return false;
        }

        std::array<GlyphMetric, std::size(glyphs)> text_metrics{};
        for (std::size_t index = 0; index < text_metrics.size(); ++index) {
            const auto [x, y] = glyph_origin(index);
            const auto& glyph = glyphs[index];
            text_metrics[index] = {x, y, glyph.width, glyph.height, glyph.x_offset, glyph.y_offset, 0, 0};
        }
        std::array<GlyphMetric, equipment_metrics_count> equipment_metrics{};
        constexpr int tile = static_cast<int>(equipment_icons::tile_size);
        for (std::size_t index = 0; index < equipment_metrics.size(); ++index) {
            const auto x = index ? (static_cast<int>(index) - 1) * tile : 0;
            equipment_metrics[index] = {x, 0, tile, tile, 0, 0, tile, 0};
        }
        gl.BindVertexArray(text_vao);
        if (!upload(gl, element_array_buffer, text_indices, sizeof(glyph_indices), glyph_indices.data(), static_draw) ||
            !upload(gl, shader_storage, text.names[0], sizeof(text_metrics), text_metrics.data(), static_draw) ||
            !upload(gl, shader_storage, equipment.names[0], sizeof(equipment_metrics), equipment_metrics.data(), static_draw)) {
            return false;
        }
        gl.BindVertexArray(equipment_vao);
        gl.BindBuffer(array_buffer, equipment_vertices);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(EquipmentVertex), nullptr);
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribIPointer(1, 1, GL_UNSIGNED_INT, sizeof(EquipmentVertex),
                                reinterpret_cast<const void*>(offsetof(EquipmentVertex, glyph)));
        ready = true;
        return true;
    }

    void release(const Gl& gl) const {
        if (!attempted) {
            return;
        }
        if (compute) gl.DeleteProgram(compute);
        if (draw) gl.DeleteProgram(draw);
        gl.DeleteVertexArrays(1, &text_vao);
        gl.DeleteVertexArrays(1, &equipment_vao);
        gl.DeleteBuffers(1, &text_indices);
        gl.DeleteBuffers(1, &equipment_vertices);
        gl.DeleteBuffers(static_cast<GLsizei>(text.names.size()), text.names.data());
        gl.DeleteBuffers(static_cast<GLsizei>(equipment.names.size()), equipment.names.data());
    }

    bool publish(const Gl& gl, const WorldGlyphBatch& batch, std::uint64_t generation) {
        if (publication == generation) {
            return true;
        }
        auto& text_data = text_scratch;
        auto& icon_data = icon_scratch;
        auto& geometry = geometry_scratch;
        text_data.clear();
        text_data.reserve(batch.text().size());
        icon_data.assign(batch.icons().begin(), batch.icons().end());
        const auto& glyph_text = batch.text();
        std::transform(glyph_text.begin(), glyph_text.end(), std::back_inserter(text_data), pack_world_text);
        const auto shadow = std::find_if(glyph_text.begin(), glyph_text.end(), [](const auto& glyph) { return glyph.style >= 2; });
        const auto plain_count = static_cast<GLsizei>(shadow - batch.text().begin());

        textured_icons = original_equipment_font_atlas().valid();
        geometry.clear();
        geometry.reserve(icon_data.size() * quad_triangles.size() * 4);
        constexpr std::array<equipment_icons::IconPoint, 4> tile{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};
        for (std::size_t index = 0; index < icon_data.size(); ++index) {
            auto& glyph = icon_data[index];
            const auto symbol = static_cast<std::uint8_t>(glyph.glyph);
            glyph.glyph = symbol < equipment_metrics_count ? symbol : 0;
            if (!finite(glyph.position) || !finite(glyph.previous_position) || !finite(glyph.offset)) {
                glyph.rgba[3] = 0.f;
            }
            if (textured_icons) {
                for (const auto corner : quad_triangles) {
                    const auto [x, y] = tile[corner];
                    geometry.push_back({{x, y}, static_cast<GLuint>(index)});
                }
            } else {
                for (const auto& quad : equipment_icons::shape(symbol)) {
                    for (const auto corner : quad_triangles) {
                        const auto [x, y] = quad[corner];
                        geometry.push_back({{x / equipment_icons::tile_size, y / equipment_icons::tile_size},
                                            static_cast<GLuint>(index)});
                    }
                }
            }
        }
        if (!upload_font(gl, text, text_data) || !upload_font(gl, equipment, icon_data)) {
            return false;
        }
        const auto geometry_bytes = static_cast<GLsizei>(geometry.size() * sizeof(EquipmentVertex));
        gl.BindBuffer(array_buffer, equipment_vertices);
        if (geometry_bytes > equipment_vertex_capacity) {
            gl.BufferData(array_buffer, geometry_bytes, geometry.data(), dynamic_draw);
            equipment_vertex_capacity = geometry_bytes;
        } else if (geometry_bytes) {
            gl.BufferSubData(array_buffer, 0, geometry_bytes, geometry.data());
        }
        text.count = static_cast<GLsizei>(text_data.size());
        equipment.count = static_cast<GLsizei>(icon_data.size());
        equipment_vertex_count = static_cast<GLsizei>(geometry.size());
        plain_text_count = plain_count;
        publication = generation;
        return true;
    }

    template<class BindAtlas>
    bool render(const Gl& gl, const Billboard& world, const DroppedItemLabelPose& pose,
                const Matrix& project, const Matrix& model_view, bool have_glint,
                const BindAtlas& bind_atlas) const {
        gl.UseProgram(draw);
        gl.UniformMatrix4fv(projection, 1, GL_FALSE, project.data());
        gl.UniformMatrix4fv(view, 1, GL_FALSE, model_view.data());
        gl.Uniform1i(atlas_sampler, atlas_unit);
        gl.Uniform1i(textured, GL_TRUE);
        gl.Uniform1f(alpha_minimum, pose.eye_relative ? -1.f : 0.1f);
        gl.UseProgram(compute);
        gl.Uniform1f(partial, world.partial);
        gl.Uniform1f(eye, pose.eye_height);
        gl.Uniform1f(previous_eye, previous_eye_height(pose));
        gl.Uniform2f(pitch, pose.previous_pitch, pose.pitch);
        gl.Uniform2f(yaw, pose.previous_yaw, pose.yaw);
        gl.Uniform1i(protocol, pose.version_selection);
        for (std::size_t index = 0; index < frustum.size(); ++index) {
            gl.Uniform4fv(frustum[index], 1, world.frustum[index].data());
        }

        if (equipment.count) {
            dispatch(gl, equipment, equipment_font);
            glint.set(gl, have_glint);
            if (textured_icons && !bind_atlas(true)) {
                return false;
            }
            gl.Uniform1i(equipment_textured, textured_icons ? GL_TRUE : GL_FALSE);
            gl.BindVertexArray(equipment_vao);
            gl.Uniform1i(draw_icons, GL_TRUE);
            glDrawArrays(GL_TRIANGLES, 0, equipment_vertex_count);
        }
        if (text.count) {
            dispatch(gl, text, text_font);
            if (!bind_atlas(false)) {
                return false;
            }
            gl.BindVertexArray(text_vao);
            gl.Uniform1i(draw_icons, GL_FALSE);
            render_text(gl, 0, plain_text_count, false);
            render_text(gl, plain_text_count, text.count - plain_text_count, true);
        }
        return true;
    }

private:
    static bool upload(const Gl& gl, GLenum target, GLuint name, std::size_t bytes, const void* data, GLenum usage) {
        gl.BindBuffer(target, name);
        gl.BufferData(target, static_cast<std::ptrdiff_t>(bytes), data, usage);
        std::int64_t stored_bytes = 0;
        gl.GetBufferParameteri64v(target, buffer_size, &stored_bytes);
        return stored_bytes == static_cast<std::int64_t>(bytes);
    }

    static bool upload_font(const Gl& gl, FontBuffers& buffers, const std::vector<PlayerTagEquipmentGlyph>& data) {
        if (data.empty()) {
            return true;
        }
        const auto bytes = static_cast<GLsizei>(data.size() * sizeof(data.front()));
        gl.BindBuffer(shader_storage, buffers.names[1]);
        if (bytes > buffers.input_capacity) {
            gl.BufferData(shader_storage, bytes, data.data(), dynamic_draw);
            buffers.input_capacity = bytes;
        } else {
            gl.BufferSubData(shader_storage, 0, bytes, data.data());
        }
        if (data.size() > static_cast<std::size_t>(buffers.capacity)) {
            if (!upload(gl, shader_storage, buffers.names[2], data.size() * glyph_output_size, nullptr, dynamic_copy)) {
                return false;
            }
            buffers.capacity = static_cast<GLsizei>(data.size());
        }
        return true;
    }

    void dispatch(const Gl& gl, const FontBuffers& buffers, const WorldGlyphFont& font) const {
        gl.UseProgram(compute);
        gl.Uniform1i(glyph_count, buffers.count);
        gl.Uniform1f(padding, font.padding);
        gl.Uniform1f(font_height, font.height);
        gl.Uniform1f(font_base, font.base_size);
        gl.Uniform1f(image_width, font.image_width);
        gl.Uniform1f(image_height, font.image_height);
        for (std::size_t slot = 0; slot < glyph_storage_slots.size(); ++slot) {
            gl.BindBufferBase(shader_storage, glyph_storage_slots[slot], buffers.names[slot]);
        }
        gl.DispatchCompute((static_cast<GLuint>(buffers.count) + glyph_group_size - 1) / glyph_group_size, 1, 1);
        gl.MemoryBarrier(storage_barrier);
        gl.UseProgram(draw);
    }

    void render_text(const Gl& gl, GLint start, GLsizei count, bool shadow) const {
        if (count) {
            gl.Uniform1i(base_instance, start);
            gl.Uniform1i(draw_shadow, shadow);
            gl.DrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(glyph_indices.size()), GL_UNSIGNED_SHORT,
                                     nullptr, count);
        }
    }

    FontBuffers text, equipment;
    std::vector<PlayerTagEquipmentGlyph> text_scratch, icon_scratch;
    std::vector<EquipmentVertex> geometry_scratch;
    std::optional<std::uint64_t> publication;
    bool attempted = false, ready = false, textured_icons = false;
    GLuint compute = 0, draw = 0;
    GLuint text_vao = 0, equipment_vao = 0, text_indices = 0, equipment_vertices = 0;
    GLsizei equipment_vertex_count = 0, plain_text_count = 0, equipment_vertex_capacity = 0;
    GLint glyph_count = -1, partial = -1, eye = -1, previous_eye = -1, pitch = -1, yaw = -1, protocol = -1;
    GLint padding = -1, font_height = -1, font_base = -1, image_width = -1, image_height = -1;
    std::array<GLint, 6> frustum{};
    GLint projection = -1, view = -1, atlas_sampler = -1, textured = -1, alpha_minimum = -1;
    GlintUniforms glint;
    GLint draw_icons = -1, equipment_textured = -1, draw_shadow = -1, base_instance = -1;
};

}

struct DroppedItemLabelsGl::Resources {
    explicit Resources(HGLRC current) : context(current) {}

    ~Resources() {
        if (context == wglGetCurrentContext()) {
            world_gpu.release(gl);
            if (buffer) gl.DeleteBuffers(1, &buffer);
            if (vertex_array) gl.DeleteVertexArrays(1, &vertex_array);
            if (program) gl.DeleteProgram(program);
        }
    }

    bool initialize() {
        if (!gl.available()) {
            return false;
        }
        program = make_program(gl, {{vertex_shader, vertex_source}, {fragment_shader, world_glyph_fragment}});
        if (!program) {
            return false;
        }
        projection = gl.GetUniformLocation(program, "projection");
        model_view = gl.GetUniformLocation(program, "model_view");
        atlas_sampler = gl.GetUniformLocation(program, "atlas");
        alpha_minimum = gl.GetUniformLocation(program, "alpha_minimum");
        textured = gl.GetUniformLocation(program, "textured");
        clip_bias = gl.GetUniformLocation(program, "clip_bias");
        glGetIntegerv(context_profile_mask, &profile);
        gl.GenVertexArrays(1, &vertex_array);
        gl.GenBuffers(1, &buffer);
        if (projection < 0 || model_view < 0 || atlas_sampler < 0 || alpha_minimum < 0 ||
            textured < 0 || clip_bias < 0 || !glint.locate(gl, program) ||
            !vertex_array || !buffer) {
            return false;
        }
        const VertexBinding saved(gl);
        bind_vertices();
        attribute(0, 3, offsetof(Vertex, position));
        attribute(1, 2, offsetof(Vertex, uv));
        attribute(2, 4, offsetof(Vertex, rgba));
        attribute(3, 3, offsetof(Vertex, glyph_style));
        attribute(4, 2, offsetof(Vertex, glyph_sampling));
        return true;
    }

    template<class Atlas>
    bool bind_atlas(Atlas& atlas, WorldRasterScope* world) const {
        if (!world) {
            return atlas.bind(gl.ActiveTexture, gl.BindBuffer);
        }
        if (!atlas.prepare(gl.ActiveTexture, gl.BindBuffer)) {
            return false;
        }
        world->bind_source_texture(static_cast<int>(atlas.name()));
        return true;
    }

    bool bind_glint(std::optional<TextureBinding>& saved, bool have_equipment, WorldRasterScope* world) {
        if (!have_equipment) {
            return false;
        }
        saved.emplace(gl, glint_unit, world);
        return bind_atlas(glint_atlas, world);
    }

    void bind_vertices() const {
        gl.BindVertexArray(vertex_array);
        gl.BindBuffer(array_buffer, buffer);
    }

    void attribute(GLuint index, GLint count, size_t offset) const {
        gl.EnableVertexAttribArray(index);
        gl.VertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                               reinterpret_cast<const void*>(offset));
    }

    bool submit_world_gpu(const WorldGlyphBatch& batch, std::uint64_t generation, const Billboard& world,
                          const FireballWarningCamera& camera, const DroppedItemLabelPose& pose,
                          WorldGlyphDrawState inherited) {
        Matrix projection_matrix, view_matrix;
        std::copy(camera.projection.begin(), camera.projection.end(), projection_matrix.begin());
        std::copy(camera.model_view.begin(), camera.model_view.end(), view_matrix.begin());
        if (!finite(projection_matrix) || !finite(view_matrix) || !world_gpu.initialize(gl)) {
            return false;
        }
        const VertexBinding vertices(gl);
        auto* world_texture = world_texture_scope();
        std::optional<TextureBinding> glint_binding;
        const bool have_glint = bind_glint(glint_binding, !batch.icons().empty(), world_texture);
        const TextureBinding texture_binding(gl, atlas_unit, world_texture);
        const StorageBindings storage(gl, glyph_storage_slots);
        const DrawState state(gl, !pose.eye_relative && !(profile & core_profile_bit), DrawPass::world_glyphs, inherited);
        if ((!batch.text().empty() && !bind_atlas(text_atlas, world_texture)) ||
            !world_gpu.publish(gl, batch, generation)) {
            return false;
        }
        const auto bind_render_atlas = [&](bool equipment) {
            return equipment ? bind_atlas(equipment_atlas, world_texture)
                             : bind_atlas(text_atlas, world_texture);
        };
        return world_gpu.render(gl, world, pose, projection_matrix, view_matrix, have_glint, bind_render_atlas);
    }

    bool submit(const std::vector<Vertex>& vertices, const FireballWarningCamera& camera,
                bool legacy_alpha, DrawPass pass, float depth_bias, bool have_text, bool have_equipment = false,
                WorldGlyphDrawState inherited = {}, PlayerBlend blend = PlayerBlend::premultiplied) {
        if (vertices.empty()) {
            return true;
        }
        if (vertices.size() > static_cast<size_t>(std::numeric_limits<GLsizei>::max())) {
            return false;
        }
        Matrix projection_matrix, view_matrix;
        std::copy(camera.projection.begin(), camera.projection.end(), projection_matrix.begin());
        std::copy(camera.model_view.begin(), camera.model_view.end(), view_matrix.begin());
        if (!finite(projection_matrix) || !finite(view_matrix)) {
            return false;
        }
        const VertexBinding vertex_binding(gl);
        auto* world_texture = (have_text || have_equipment) ? world_texture_scope() : nullptr;
        std::optional<TextureBinding> glint_binding;
        const bool have_glint = bind_glint(glint_binding, have_equipment, world_texture);
        const TextureBinding texture_binding(gl, atlas_unit, world_texture);
        if (pass == DrawPass::immediate_text && world_texture) {
            world_texture->set_texture_enabled(true);
        }
        if (have_text && !bind_atlas(text_atlas, world_texture)) {
            return false;
        }
        // A context created with wglCreateContext can report a zero profile mask.
        const DrawState state(gl, legacy_alpha && !(profile & core_profile_bit), pass, inherited, blend);
        bind_vertices();
        gl.UseProgram(program);
        gl.UniformMatrix4fv(projection, 1, GL_FALSE, projection_matrix.data());
        gl.UniformMatrix4fv(model_view, 1, GL_FALSE, view_matrix.data());
        gl.Uniform1i(atlas_sampler, atlas_unit);
        gl.Uniform1i(textured, !is_background(pass));
        gl.Uniform1f(clip_bias, depth_bias);
        glint.set(gl, have_glint);
        gl.Uniform1f(alpha_minimum, pass == DrawPass::world_glyphs && legacy_alpha ? 0.1f : -1.0f);
        gl.BufferData(array_buffer, static_cast<std::ptrdiff_t>(vertices.size() * sizeof(Vertex)), vertices.data(),
                      stream_draw);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
        return true;
    }

    HGLRC context;
    Gl gl;
    WorldGlyphGpu world_gpu;
    sdf_text_atlas::SharedTexture text_atlas;
    EquipmentIconAtlas equipment_atlas;
    EquipmentGlintAtlas glint_atlas;
    GLuint program = 0;
    GLuint vertex_array = 0;
    GLuint buffer = 0;
    GLint projection = -1;
    GLint model_view = -1;
    GLint atlas_sampler = -1;
    GLint alpha_minimum = -1;
    GlintUniforms glint;
    GLint textured = -1;
    GLint clip_bias = -1;
    GLint profile = 0;
};

DroppedItemLabelsGl::DroppedItemLabelsGl() = default;
DroppedItemLabelsGl::~DroppedItemLabelsGl() = default;

bool DroppedItemLabelsGl::stop() {
    if (resources_ && resources_->context != wglGetCurrentContext()) {
        return false;
    }
    resources_.reset();
    return true;
}

bool DroppedItemLabelsGl::ready() {
    const auto context = wglGetCurrentContext();
    if (!context || (resources_ && resources_->context != context)) {
        return false;
    }
    if (!resources_) {
        auto candidate = std::make_unique<Resources>(context);
        if (!candidate->initialize()) {
            return false;
        }
        resources_ = std::move(candidate);
    }
    return true;
}

bool DroppedItemLabelsGl::draw_world_glyphs(const WorldGlyphBatch& batch, std::uint64_t publication,
                                           const FireballWarningCamera& camera, const DroppedItemLabelPose& pose,
                                           WorldGlyphDrawState inherited) {
    if (!camera.has_projection || batch.empty()) {
        return true;
    }
    const auto view = make_billboard(pose, camera);
    if (!std::isfinite(view.partial) || !finite(view.x_axis) || !finite(view.y_axis) || !std::isfinite(view.eye)) {
        return false;
    }
    if (WorldRasterScope::current()) {
        enable_world_cull_test();
    }
    set_world_blend_enabled(true);
    set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    set_world_texture_enabled(true);
    set_world_alpha_test(true);
    set_world_alpha_function(GL_GREATER, 0.1f);
    const bool resources_ready = ready();
    if (resources_ready && resources_->submit_world_gpu(batch, publication, view, camera, pose, inherited)) {
        return true;
    }
    std::vector<Vertex> vertices;
    for (const auto& glyph : batch.icons()) {
        append_equipment_glyph(vertices, view, glyph);
    }
    for (const auto& glyph : batch.text()) {
        append_text_glyph(vertices, view, glyph);
    }
    return vertices.empty() || (resources_ready && resources_->submit(
        vertices, camera, !pose.eye_relative, DrawPass::world_glyphs, 0.f, !batch.text().empty(),
        !batch.icons().empty(), inherited));
}

bool DroppedItemLabelsGl::draw_immediate_player_tags(const std::vector<PlayerTagImmediateLine>& labels,
                                                    const FireballWarningCamera& camera, bool legacy, bool shadow,
                                                    bool cull_back) {
    set_world_blend_enabled(true);
    set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    std::vector<Vertex> vertices;
    for (const auto& label : labels) {
        Point x_axis, y_axis, anchor;
        std::copy_n(label.model.begin(), 3, x_axis.begin());
        std::copy_n(label.model.begin() + 4, 3, y_axis.begin());
        std::copy_n(label.model.begin() + 12, 3, anchor.begin());
        append_tag_run(vertices, label.line, x_axis, y_axis, anchor, 0.0, 0.f, shadow);
    }
    return !vertices.empty() && ready() && resources_->submit(
        vertices, camera, legacy, DrawPass::immediate_text, 0.f, true, false, {cull_back, false});
}

bool DroppedItemLabelsGl::draw_player_tag_cpu_background(const PlayerTagBackground& tag,
                                                        const FireballWarningCamera& camera, bool legacy,
                                                        PlayerTagCpuBackgroundState state) {
    std::vector<Vertex> vertices;
    append_tag_background(vertices, tag);
    return vertices.empty() || (ready() && resources_->submit(
        vertices, camera, legacy, DrawPass::cpu_background, 0.f, false, false, {state.cull_back, false},
        state.premultiplied ? PlayerBlend::premultiplied : PlayerBlend::source_alpha));
}

bool DroppedItemLabelsGl::draw_player_tag_backgrounds(const std::vector<PlayerTagBackground>& tags,
                                                     const FireballWarningCamera& camera, float clip_bias,
                                                     bool legacy, PlayerBlend blend) {
    std::vector<Vertex> vertices;
    for (const auto& tag : tags) {
        append_tag_background(vertices, tag);
    }
    return vertices.empty() || (ready() && resources_->submit(
        vertices, camera, legacy, DrawPass::published_background, clip_bias, false, false, {}, blend));
}

}
