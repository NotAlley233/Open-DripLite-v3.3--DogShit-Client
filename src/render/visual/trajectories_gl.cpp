#include "trajectories_gl.hpp"

#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/trajectories.hpp"
#include "../world_depth_gl.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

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
constexpr GLenum stream_draw = 0x88e0;
constexpr GLenum blend_source_rgb = 0x80c9;
constexpr GLenum blend_destination_rgb = 0x80c8;
constexpr GLenum blend_source_alpha = 0x80cb;
constexpr GLenum blend_destination_alpha = 0x80ca;

constexpr char vertex_source[] = R"glsl(#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 previous;
layout(location = 2) in vec3 next;
layout(location = 3) in float side;
uniform mat4 model_view;
uniform mat4 projection;
uniform bool separate_projection;
uniform vec2 viewport;
uniform float distance_scale;
out float edge;
out float distance_mix;
out vec2 ring_uv;

vec2 projected(vec4 p, float aspect) {
    float w = p.w == 0.0 ? 0.00001 : p.w;
    return p.xy / w * vec2(aspect, 1.0);
}

void main() {
    vec4 p;
    float distance = 0.0;
    if (separate_projection) {
        // Preserve the eye-space rounding of native lines and solid markers.
        vec4 eye = model_view * vec4(position, 1.0);
        p = projection * eye;
        distance = length(eye.xyz);
    } else {
        mat4 view_projection = projection * model_view;
        p = view_projection * vec4(position, 1.0);
        if (side != 0.0) {
            float aspect = viewport.x / viewport.y;
            vec2 at = projected(p, aspect);
            vec2 tangent = at - projected(view_projection * vec4(previous, 1.0), aspect);
            if (tangent == vec2(0.0)) tangent = projected(view_projection * vec4(next, 1.0), aspect) - at;
            if (tangent != vec2(0.0)) tangent = normalize(tangent);
            vec2 normal = vec2(-tangent.y, tangent.x);
            p.xy += normal * vec2(1.0 / aspect, 1.0) * (0.005 * p.w * side);
            distance = length(position);
        }
    }
    gl_Position = p;
    edge = side * 0.5;
    distance_mix = distance_scale <= 0.0 ? 0.0 : clamp(distance / (distance_scale + 0.001), 0.0, 1.0);
    ring_uv = position.xy * 0.5 + 0.5;
}
)glsl";

constexpr char fragment_source[] = R"glsl(#version 330 core
uniform vec4 tint;
uniform vec4 distant_tint;
uniform vec2 ring;
in float edge;
in float distance_mix;
in vec2 ring_uv;
layout(location = 0) out vec4 color;
void main() {
    color = mix(tint, distant_tint, distance_mix);
    if (ring.y > 0.0) {
        float distance = length(ring_uv - vec2(0.5)) - ring.x;
        float outer = ring.x;
        float inner = ring.x - ring.y;
        color.a *= (1.0 - smoothstep(outer - 0.01, outer, distance)) * smoothstep(inner - 0.01, inner, distance);
    } else {
        color.a *= 1.0 - smoothstep(0.25, 0.55, abs(edge));
    }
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
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform2f, GLint, GLfloat, GLfloat)
    LOAD_GL(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)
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
    LOAD_GL(void, Enablei, GLenum, GLuint)
    LOAD_GL(void, Disablei, GLenum, GLuint)
    LOAD_GL(GLboolean, IsEnabledi, GLenum, GLuint)
#undef LOAD_GL

    bool available() const {
        return CreateShader && ShaderSource && CompileShader && GetShaderiv && DeleteShader &&
               CreateProgram && AttachShader && LinkProgram && GetProgramiv && DeleteProgram &&
               GetUniformLocation && UseProgram && UniformMatrix4fv &&
               Uniform1i && Uniform1f && Uniform2f && Uniform4f &&
               GenVertexArrays && DeleteVertexArrays && BindVertexArray && GenBuffers && DeleteBuffers &&
               BindBuffer && BufferData && EnableVertexAttribArray && VertexAttribPointer &&
               BlendFuncSeparate && Enablei && Disablei && IsEnabledi;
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
    explicit DrawState(const Gl& api, bool preserve_width) : gl(api), restore_width(preserve_width) {
        glGetIntegerv(current_program, &program);
        glGetIntegerv(vertex_array_binding, &vertex_array);
        glGetIntegerv(array_buffer_binding, &buffer);
        if (restore_blend) {
            glGetIntegerv(blend_source_rgb, &src_rgb);
            glGetIntegerv(blend_destination_rgb, &dst_rgb);
            glGetIntegerv(blend_source_alpha, &src_alpha);
            glGetIntegerv(blend_destination_alpha, &dst_alpha);
        }
        if (restore_width) {
            glGetFloatv(GL_LINE_WIDTH, &line_width);
        }
    }

    ~DrawState() {
        gl.UseProgram(static_cast<GLuint>(program));
        gl.BindVertexArray(static_cast<GLuint>(vertex_array));
        gl.BindBuffer(array_buffer, static_cast<GLuint>(buffer));
        if (restore_blend) {
            gl.blend(static_cast<GLenum>(src_rgb), static_cast<GLenum>(dst_rgb),
                     static_cast<GLenum>(src_alpha), static_cast<GLenum>(dst_alpha));
            blend ? gl.Enablei(GL_BLEND, 0) : gl.Disablei(GL_BLEND, 0);
        }
        if (restore_raster) {
            depth ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            cull ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        }
        if (restore_width) {
            glLineWidth(line_width);
        }
    }

    const Gl& gl;
    const bool restore_width;
    const bool restore_raster = WorldRasterScope::current() == nullptr;
    const bool restore_blend = !world_blend_tracked();
    const bool blend = restore_blend && gl.IsEnabledi(GL_BLEND, 0) == GL_TRUE;
    const bool depth = restore_raster && glIsEnabled(GL_DEPTH_TEST) != GL_FALSE;
    const bool cull = restore_raster && glIsEnabled(GL_CULL_FACE) != GL_FALSE;
    GLint program = 0;
    GLint vertex_array = 0;
    GLint buffer = 0;
    GLint src_rgb = GL_ONE;
    GLint dst_rgb = GL_ZERO;
    GLint src_alpha = GL_ONE;
    GLint dst_alpha = GL_ZERO;
    GLfloat line_width = 1.0f;
};

GLuint make_shader(const Gl& gl, GLenum type, const char* source) {
    const auto shader = gl.CreateShader(type);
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
using Color = std::array<GLfloat, 4>;

struct Vertex {
    Point position;
    Point previous{};
    Point next{};
    GLfloat side = 0.0f;
};

Point relative(const TrajectoryPosition& point, const TrajectoryPosition& camera_position) {
    return {static_cast<GLfloat>(point[0] - camera_position[0]),
            static_cast<GLfloat>(point[1] - camera_position[1]),
            static_cast<GLfloat>(point[2] - camera_position[2])};
}

bool finite_position(const Point& p) {
    return std::all_of(p.begin(), p.end(), [](float value) { return std::isfinite(value); });
}

std::array<GLfloat, 16> float_matrix(const FireballWarningMatrix& matrix) {
    std::array<GLfloat, 16> result;
    std::copy(matrix.begin(), matrix.end(), result.begin());
    return result;
}

bool finite_matrix(const std::array<GLfloat, 16>& matrix) {
    return std::all_of(matrix.begin(), matrix.end(), [](float value) { return std::isfinite(value); });
}

Point catmull_rom(const Point& previous, const Point& from, const Point& to, const Point& next, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float previous_weight = (t2 + t2) - t3 - t;
    const float from_weight = t3 * 3.0f - t2 * 5.0f + 2.0f;
    const float to_weight = t3 * -3.0f + t2 * 4.0f + t;
    const float next_weight = t3 - t2;
    Point result;
    for (size_t axis = 0; axis < result.size(); ++axis) {
        result[axis] = 0.5f * (previous[axis] * previous_weight + from[axis] * from_weight +
                              to[axis] * to_weight + next[axis] * next_weight);
    }
    return result;
}

std::vector<Point> relative_path_points(const TrajectoryPath& path, const TrajectoryPosition& camera_position,
                                        const TrajectoryRenderSettings& settings) {
    std::vector<Point> points;
    points.reserve(path.points.size() - settings.first_point);
    for (size_t index = settings.first_point; index < path.points.size(); ++index) {
        const auto& point = path.points[index];
        if (settings.world_projectile && (point.drag == -1.0 || point.position == TrajectoryPosition{})) {
            continue;
        }
        const auto position = relative(point.position, camera_position);
        if (!finite_position(position)) {
            return {};
        }
        points.push_back(position);
    }
    return points;
}

std::vector<Vertex> path_vertices(std::vector<Point> points, const TrajectoryRenderSettings& settings) {
    if (!settings.use_gl_line && !settings.world_projectile && points.size() > 1) {
        std::vector<Point> smoothed;
        constexpr size_t smooth_segments = 3;
        constexpr size_t subdivisions = 5;
        const auto segments = std::min(smooth_segments, points.size() - 1);
        smoothed.reserve(points.size() + (subdivisions - 1) * segments);
        for (size_t i = 0; i < segments; ++i) {
            const auto& from = points[i];
            const auto& to = points[i + 1];
            const auto& previous = i > 0 ? points[i - 1] : from;
            const auto& next = i + 2 < points.size() ? points[i + 2] : to;
            for (size_t subdivision = 0; subdivision < subdivisions; ++subdivision) {
                const float t = static_cast<float>(subdivision) / static_cast<float>(subdivisions);
                smoothed.push_back(catmull_rom(previous, from, to, next, t));
            }
        }
        smoothed.insert(smoothed.end(), points.begin() + segments, points.end());
        points = std::move(smoothed);
    }

    std::vector<Vertex> vertices;
    vertices.reserve(points.size() * (settings.use_gl_line ? 1 : 2));
    for (size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        if (settings.use_gl_line) {
            vertices.push_back({p});
        } else {
            const auto& previous = i > 0 ? points[i - 1] : p;
            const auto& next = i + 1 < points.size() ? points[i + 1] : p;
            vertices.push_back({p, previous, next, -1.0f});
            vertices.push_back({p, previous, next, 1.0f});
        }
    }
    return vertices;
}

// The unit box faces wind inward.
constexpr std::array<unsigned char, 36> box_indices{
    1, 0, 4, 1, 4, 5,
    2, 3, 7, 2, 7, 6,
    2, 6, 4, 2, 4, 0,
    1, 5, 7, 1, 7, 3,
    4, 6, 7, 7, 5, 4,
    2, 0, 1, 2, 1, 3,
};

constexpr auto unit_box_vertices() {
    std::array<Vertex, box_indices.size()> vertices{};
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto corner = box_indices[i];
        vertices[i] = {{(corner & 1) ? 1.0f : 0.0f,
                       (corner & 2) ? 1.0f : 0.0f,
                       (corner & 4) ? 1.0f : 0.0f}};
    }
    return vertices;
}

FireballWarningMatrix translated_view(FireballWarningMatrix view, const TrajectoryPosition& origin,
                                      const TrajectoryPosition& camera_position) {
    const double x = origin[0] - camera_position[0];
    const double y = origin[1] - camera_position[1];
    const double z = origin[2] - camera_position[2];
    for (size_t row = 0; row < 4; ++row) {
        view[12 + row] += view[row] * x + view[4 + row] * y + view[8 + row] * z;
    }
    return view;
}

void scale_view(FireballWarningMatrix& view, const TrajectoryPosition& size) {
    for (size_t axis = 0; axis < size.size(); ++axis) {
        for (size_t row = 0; row < 4; ++row) {
            view[axis * 4 + row] *= size[axis];
        }
    }
}

std::array<GLfloat, 16> box_model_view(const FireballWarningCamera& camera, const TrajectoryPosition& minimum,
                                      const TrajectoryPosition& maximum) {
    auto view = translated_view(camera.model_view, minimum, camera.position);
    scale_view(view, {maximum[0] - minimum[0], maximum[1] - minimum[1], maximum[2] - minimum[2]});
    return float_matrix(view);
}

void rotate_view(FireballWarningMatrix& view, size_t first, size_t second, double degrees) {
    constexpr double radians_per_degree = 0.017453292519943295;
    const double radians = degrees * radians_per_degree;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    for (size_t row = 0; row < 4; ++row) {
        const double a = view[first * 4 + row];
        const double b = view[second * 4 + row];
        view[first * 4 + row] = a * cosine + b * sine;
        view[second * 4 + row] = b * cosine - a * sine;
    }
}

std::array<GLfloat, 16> ring_model_view(const FireballWarningMatrix& model_view, const TrajectoryPosition& center,
                                       const TrajectoryPosition& camera_position, const TrajectoryPosition& normal,
                                       GLfloat scale) {
    auto view = translated_view(model_view, center, camera_position);
    rotate_view(view, 1, 2, 90.0);
    if (normal[1] == -1.0) {
        rotate_view(view, 1, 2, 180.0);
    } else if (normal[2] == -1.0 || normal[2] == 1.0) {
        rotate_view(view, 1, 2, -normal[2] * 90.0);
    } else if (normal[0] == -1.0 || normal[0] == 1.0) {
        rotate_view(view, 2, 0, normal[0] * 90.0);
    }
    scale_view(view, {scale, scale, scale});
    return float_matrix(view);
}

GLfloat entity_ring_scale(const TrajectoryBounds& bounds) {
    const double x = bounds.minimum[0] - bounds.maximum[0];
    const double y = bounds.minimum[1] - bounds.maximum[1];
    const double z = bounds.minimum[2] - bounds.maximum[2];
    return static_cast<GLfloat>(std::sqrt(y * y + x * x + z * z)) * 0.5f;
}

constexpr std::array<Vertex, 6> ring_vertices{{
    {{-1.0f, -1.0f, 0.0f}}, {{1.0f, -1.0f, 0.0f}}, {{1.0f, 1.0f, 0.0f}},
    {{1.0f, 1.0f, 0.0f}}, {{-1.0f, 1.0f, 0.0f}}, {{-1.0f, -1.0f, 0.0f}},
}};

}

struct TrajectoryGl::Resources {
    explicit Resources(HGLRC current) : context(current) {}

    ~Resources() {
        if (context == wglGetCurrentContext()) {
            if (buffer) {
                gl.DeleteBuffers(1, &buffer);
            }
            if (vertex_array) {
                gl.DeleteVertexArrays(1, &vertex_array);
            }
            if (program) {
                gl.DeleteProgram(program);
            }
        }
    }

    bool initialize() {
        if (!gl.available()) {
            return false;
        }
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
        model_view = gl.GetUniformLocation(program, "model_view");
        projection = gl.GetUniformLocation(program, "projection");
        separate_projection = gl.GetUniformLocation(program, "separate_projection");
        viewport = gl.GetUniformLocation(program, "viewport");
        tint = gl.GetUniformLocation(program, "tint");
        distant_tint = gl.GetUniformLocation(program, "distant_tint");
        distance_scale = gl.GetUniformLocation(program, "distance_scale");
        ring = gl.GetUniformLocation(program, "ring");
        gl.GenVertexArrays(1, &vertex_array);
        gl.GenBuffers(1, &buffer);
        if (model_view < 0 || projection < 0 || separate_projection < 0 || viewport < 0 ||
            tint < 0 || distant_tint < 0 || distance_scale < 0 || ring < 0 || !vertex_array || !buffer) {
            return false;
        }
        const VertexBinding saved(gl);
        bind_vertices();
        attribute(0, 3, offsetof(Vertex, position));
        attribute(1, 3, offsetof(Vertex, previous));
        attribute(2, 3, offsetof(Vertex, next));
        attribute(3, 1, offsetof(Vertex, side));
        return true;
    }

    void attribute(GLuint index, GLint count, size_t offset) const {
        gl.EnableVertexAttribArray(index);
        gl.VertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                               reinterpret_cast<const void*>(offset));
    }

    void bind_vertices() const {
        gl.BindVertexArray(vertex_array);
        gl.BindBuffer(array_buffer, buffer);
    }

    void submit(GLenum mode, const Vertex* vertices, size_t count, const Color& color) const {
        gl.Uniform4f(tint, color[0], color[1], color[2], color[3]);
        gl.BufferData(array_buffer, static_cast<std::ptrdiff_t>(count * sizeof(Vertex)), vertices, stream_draw);
        glDrawArrays(mode, 0, static_cast<GLsizei>(count));
    }

    void draw_box(const FireballWarningCamera& camera, const TrajectoryPosition& minimum,
                  const TrajectoryPosition& maximum, const Color& color) const {
        const auto matrix = box_model_view(camera, minimum, maximum);
        if (!finite_matrix(matrix)) {
            return;
        }
        enable_world_cull_test();
        gl.Uniform1i(separate_projection, GL_TRUE);
        gl.UniformMatrix4fv(model_view, 1, GL_FALSE, matrix.data());
        gl.Uniform1f(distance_scale, -1.0f);
        static constexpr auto vertices = unit_box_vertices();
        submit(GL_TRIANGLES, vertices.data(), vertices.size(), color);
    }

    void draw_rings(const std::array<GLfloat, 16>& matrix, const std::array<float, 3>& rgb,
                    uint64_t frame_millis) const {
        if (!finite_matrix(matrix)) {
            return;
        }
        set_world_cull_test(false);
        gl.Uniform1i(separate_projection, GL_FALSE);
        gl.UniformMatrix4fv(model_view, 1, GL_FALSE, matrix.data());
        gl.Uniform1f(distance_scale, -1.0f);
        const double clock = static_cast<double>(frame_millis);
        constexpr std::array<double, 3> offsets{2000.0, 1800.0, 1600.0};
        constexpr std::array<GLfloat, 3> widths{0.021f, 0.024f, 0.03f};
        set_world_depth_write(false);
        for (size_t index = 0; index < offsets.size(); ++index) {
            const float phase = static_cast<float>(std::fmod(clock + offsets[index], 2000.0) / 2000.0);
            const float alpha = std::min(1.0f, 2.0f * (1.0f - phase));
            gl.Uniform2f(ring, phase * 0.25f, widths[index]);
            submit(GL_TRIANGLES, ring_vertices.data(), ring_vertices.size(), {rgb[0], rgb[1], rgb[2], alpha});
        }
        set_world_depth_write(true);
    }

    HGLRC context;
    Gl gl;
    GLuint program = 0;
    GLuint vertex_array = 0;
    GLuint buffer = 0;
    GLint model_view = -1;
    GLint projection = -1;
    GLint separate_projection = -1;
    GLint viewport = -1;
    GLint tint = -1;
    GLint distant_tint = -1;
    GLint distance_scale = -1;
    GLint ring = -1;
};

TrajectoryGl::TrajectoryGl() = default;
TrajectoryGl::~TrajectoryGl() = default;

bool TrajectoryGl::stop() {
    if (resources_ && resources_->context != wglGetCurrentContext()) {
        return false;
    }
    resources_.reset();
    return true;
}

void TrajectoryGl::begin_world_draw() {
    set_world_blend_enabled(true);
    set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

bool TrajectoryGl::draw(const TrajectoryPath& path, const FireballWarningCamera& camera,
                        const TrajectoryRenderSettings& settings, const std::array<float, 2>& viewport_size,
                        bool legacy, uint64_t frame_millis, bool held_cache_nonempty) {
    const bool scoped = WorldRasterScope::current() != nullptr;
    const bool local = scoped && !settings.world_projectile && (held_cache_nonempty || !path.points.empty());
    if (!camera.has_projection || (!local && path.points.empty())) {
        return true;
    }
    const auto& line_camera_position = settings.line_camera_position ? *settings.line_camera_position : camera.position;
    std::vector<Point> points;
    if ((local || settings.show_line) && settings.first_point < path.points.size() &&
        path.points.size() <= static_cast<size_t>(std::numeric_limits<GLsizei>::max() / 2 - 12)) {
        points = relative_path_points(path, line_camera_position, settings);
    }
    const bool has_points = !points.empty();
    const auto* hit = path.hit && (!local || has_points) ? &*path.hit : nullptr;
    const bool show_entity = hit && settings.show_entity && hit->entity_bounds.has_value();
    const bool show_block = hit && settings.show_block && hit->block.has_value();
    const bool show_line = settings.show_line && (local || (scoped ? has_points : points.size() > 1));
    const auto finish_local_path = [&] {
        enable_world_depth_test();
        if (has_points) {
            set_world_cull_test(settings.solid_marker);
        }
    };
    if (!show_line && !show_entity && !show_block) {
        if (local) {
            set_world_cull_test(false);
            disable_world_depth_test();
            finish_local_path();
        }
        return true;
    }
    const auto context = wglGetCurrentContext();
    if (!context || (resources_ && resources_->context != context)) {
        return false;
    }
    const auto model_view = float_matrix(camera.model_view);
    const auto projection = float_matrix(camera.projection);
    if (!finite_matrix(model_view) || !finite_matrix(projection)) {
        return false;
    }
    if (!resources_) {
        auto candidate = std::make_unique<Resources>(context);
        if (!candidate->initialize()) {
            return false;
        }
        resources_ = std::move(candidate);
    }

    const auto& renderer = *resources_;
    const auto& gl = renderer.gl;
    const bool unit_width = show_line && legacy && settings.use_gl_line;
    const DrawState saved(gl, unit_width && !scoped);
    gl.UseProgram(renderer.program);
    renderer.bind_vertices();
    gl.UniformMatrix4fv(renderer.model_view, 1, GL_FALSE, model_view.data());
    gl.UniformMatrix4fv(renderer.projection, 1, GL_FALSE, projection.data());
    gl.Uniform2f(renderer.viewport, viewport_size[0], viewport_size[1]);
    gl.Uniform2f(renderer.ring, 0.0f, 0.0f);
    if (saved.restore_blend) {
        gl.Enablei(GL_BLEND, 0);
        gl.blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    if (show_line || local) {
        set_world_cull_test(false);
        disable_world_depth_test();
    }
    if (show_line) {
        const auto vertices = path_vertices(std::move(points), settings);
        if (unit_width) {
            glLineWidth(1.0f);
        }
        const auto& rgb = settings.line_rgb;
        const auto& distant = settings.distant_rgb ? *settings.distant_rgb : rgb;
        gl.Uniform1i(renderer.separate_projection, settings.use_gl_line);
        gl.Uniform1f(renderer.distance_scale, settings.distance_scale);
        gl.Uniform4f(renderer.distant_tint, distant[0], distant[1], distant[2], 1.0f);
        renderer.submit(settings.use_gl_line ? GL_LINE_STRIP : GL_TRIANGLE_STRIP,
                        vertices.data(), vertices.size(), {rgb[0], rgb[1], rgb[2], settings.line_alpha});
    }

    if (local) {
        finish_local_path();
    }
    if (show_entity || show_block) {
        if (!local) {
            enable_world_depth_test();
        }
        if (settings.solid_marker && show_entity) {
            const auto& bounds = *hit->entity_bounds;
            const auto color = settings.solid_rgb
                ? std::array{(*settings.solid_rgb)[0], (*settings.solid_rgb)[1], (*settings.solid_rgb)[2], 0.33f}
                : std::array{1.0f, 0.0f, 1.0f, 0.33f};
            renderer.draw_box(camera, bounds.minimum, bounds.maximum, color);
        } else if (settings.solid_marker) {
            const auto& cell = hit->block->cell;
            const TrajectoryPosition low{static_cast<double>(cell[0]), static_cast<double>(cell[1]),
                                         static_cast<double>(cell[2])};
            const TrajectoryPosition high{low[0] + 1.0, low[1] + 1.0, low[2] + 1.0};
            const auto color = settings.solid_rgb
                ? std::array{(*settings.solid_rgb)[0], (*settings.solid_rgb)[1], (*settings.solid_rgb)[2], 0.33f}
                : std::array{1.0f, 0.0f, 0.0f, 0.33f};
            renderer.draw_box(camera, low, high, color);
        } else if (show_block) {
            const auto matrix = ring_model_view(camera.model_view, hit->position, line_camera_position,
                                                hit->block->normal, 0.375f);
            renderer.draw_rings(matrix, settings.marker_rgb, frame_millis);
        } else {
            const auto& bounds = *hit->entity_bounds;
            const auto position = hit->entity_position.value_or(hit->position);
            const auto matrix = ring_model_view(camera.model_view, position, line_camera_position,
                                                {0.0, -1.0, 0.0}, entity_ring_scale(bounds));
            const auto& entity_rgb = settings.entity_rgb ? *settings.entity_rgb : settings.line_rgb;
            renderer.draw_rings(matrix, entity_rgb, frame_millis);
        }
    }
    return true;
}

}
