#include "player_esp_skeleton_gpu.hpp"

#include "player_esp_compute.hpp"
#include "../shader_storage_bindings.hpp"
#include "../world_frustum.hpp"
#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/name_tags_background.hpp"
#include "../../modules/visual/player_esp_boxes.hpp"
#include "../../modules/visual/outlines.hpp"
#include "../../modules/visual/player_esp_skeleton.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>

namespace opendrip {
namespace {

constexpr GLenum compute_shader = 0x91b9;
constexpr GLenum vertex_shader = 0x8b31;
constexpr GLenum fragment_shader = 0x8b30;
constexpr GLenum compile_status = 0x8b81;
constexpr GLenum link_status = 0x8b82;
constexpr GLenum current_program = 0x8b8d;
constexpr GLenum storage_barrier = 0x2000;
constexpr GLenum max_compute_storage_blocks = 0x90db;
constexpr GLenum max_storage_bindings = 0x90dd;
constexpr GLenum dynamic_draw = 0x88e8;
constexpr GLenum dynamic_copy = 0x88ea;
constexpr std::array<GLuint, 9> compute_slots{0, 1, 2, 3, 4, 5, 6, 7, 8};
constexpr std::array<GLuint, 2> draw_slots{5, 6};
constexpr std::array<GLuint, 4> part_counts{6, 1, 7, 1};
constexpr std::size_t maximum_players = 10000;
constexpr GLuint group_size = 64;

constexpr char skeleton_vertex[] = R"glsl(#version 430 core
layout(location = 0) in vec3 position;
layout(std430, binding = 5) readonly buffer Transforms { mat4 transforms[]; };
layout(std430, binding = 6) readonly buffer Colors { vec4 colors[]; };
uniform mat4 projection, model_view;
uniform int part;
uniform int part_count = 7;
uniform bool tag_quad;
out vec4 vertex_color;
void main() {
    vertex_color = colors[gl_InstanceID];
    if (vertex_color.a == 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    mat4 model = transforms[gl_InstanceID * part_count + part];
    vec3 vertex = tag_quad ? position : position + vec3(0.5);
    gl_Position = projection * model_view * model * vec4(vertex, 1.0);
    gl_Position.z += 0.0051;
    if (!tag_quad) {
        gl_Position.z += 1e-4 * gl_InstanceID;
    }
}
)glsl";

constexpr char skeleton_fragment[] = R"glsl(#version 430 core
in vec4 vertex_color;
out vec4 color;
void main() { color = vertex_color; }
)glsl";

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
    LOAD_GL(void, Uniform1f, GLint, GLfloat)
    LOAD_GL(void, Uniform1i, GLint, GLint)
    LOAD_GL(void, GenBuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteBuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
    LOAD_GL(void, BindBufferBase, GLenum, GLuint, GLuint)
    LOAD_GL(void, BindBufferRange, GLenum, GLuint, GLuint, std::ptrdiff_t, std::ptrdiff_t)
    LOAD_GL(void, GetIntegeri_v, GLenum, GLuint, GLint*)
    LOAD_GL(void, GetInteger64i_v, GLenum, GLuint, std::int64_t*)
    LOAD_GL(void, DispatchCompute, GLuint, GLuint, GLuint)
    LOAD_GL(void, MemoryBarrier, GLbitfield)
    LOAD_GL(void, BindVertexArray, GLuint)
    LOAD_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void*, GLsizei)
#undef LOAD_GL

    bool available() const {
        return CreateShader && ShaderSource && CompileShader && GetShaderiv && DeleteShader &&
               CreateProgram && AttachShader && LinkProgram && GetProgramiv && DeleteProgram &&
               GetUniformLocation && UseProgram && UniformMatrix4fv && Uniform4fv && Uniform1f && Uniform1i &&
               GenBuffers && DeleteBuffers && BindBuffer && BufferData && BindBufferBase && BindBufferRange &&
               GetIntegeri_v && GetInteger64i_v && DispatchCompute && MemoryBarrier && BindVertexArray &&
               DrawElementsInstanced;
    }
};

struct GpuPlayer {
    std::array<float, 4> model_color, box_color, skeleton_color;
    std::array<float, 4> position, previous, angles;
    std::array<float, 4> body_yaw, motion, age_and_walk;
    float height;
    std::uint32_t sneaking, left_hand, right_hand, aiming_bow;
    std::array<std::uint32_t, 3> tag_fields;
};
static_assert(sizeof(GpuPlayer) == 0xb0 && offsetof(GpuPlayer, position) == 0x30 &&
              offsetof(GpuPlayer, motion) == 0x70 && offsetof(GpuPlayer, age_and_walk) == 0x80 &&
              offsetof(GpuPlayer, sneaking) == 0x94 && offsetof(GpuPlayer, tag_fields) == 0xa4);

const std::array<float, 3>* skeleton_tint(const PlayerSkeletonRecord& record, const PlayerSkeletonSettings& settings) {
    if (record.roster_match && settings.roster_rgb) {
        return &*settings.roster_rgb;
    }
    if (record.teammate && settings.teammate_rgb) {
        return &*settings.teammate_rgb;
    }
    if (record.associated) {
        return &settings.associated_rgb;
    }
    switch (settings.gpu_color) {
    case PlayerSkeletonGpuColor::dynamic: return &record.dynamic_rgb;
    case PlayerSkeletonGpuColor::fixed: return &settings.gpu_rgb;
    case PlayerSkeletonGpuColor::overrides_only: return nullptr;
    }
    return nullptr;
}

std::array<float, 4> pack_position(const std::array<double, 3>& position) {
    return {static_cast<float>(position[0]), static_cast<float>(position[1]), static_cast<float>(position[2]), 0.0f};
}

bool supports_compute(const Gl& gl) {
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
    glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
    return (major > 4 || (major == 4 && minor >= 3)) && gl.available();
}

std::array<float, 16> float_matrix(const FireballWarningMatrix& input) {
    std::array<float, 16> result;
    std::copy(input.begin(), input.end(), result.begin());
    return result;
}

template<std::size_t Count>
GLuint build_program(const Gl& gl, const std::array<std::pair<GLenum, const char*>, Count>& sources) {
    const GLuint program = gl.CreateProgram();
    if (program == 0) {
        return 0;
    }
    for (const auto& [type, source] : sources) {
        const GLuint shader = gl.CreateShader(type);
        if (shader == 0) {
            gl.DeleteProgram(program);
            return 0;
        }
        gl.ShaderSource(shader, 1, &source, nullptr);
        gl.CompileShader(shader);
        GLint compiled = GL_FALSE;
        gl.GetShaderiv(shader, compile_status, &compiled);
        if (compiled == GL_FALSE) {
            gl.DeleteShader(shader);
            gl.DeleteProgram(program);
            return 0;
        }
        gl.AttachShader(program, shader);
        gl.DeleteShader(shader);
    }
    gl.LinkProgram(program);
    GLint linked = GL_FALSE;
    gl.GetProgramiv(program, link_status, &linked);
    if (linked == GL_FALSE) {
        gl.DeleteProgram(program);
        return 0;
    }
    return program;
}

}

struct PlayerSkeletonGpu::InputBuffer {
    explicit InputBuffer(HGLRC current) : context(current) {
        if (supports_compute(gl)) {
            gl.GenBuffers(1, &name);
        }
    }

    ~InputBuffer() {
        if (name && context == wglGetCurrentContext()) {
            gl.DeleteBuffers(1, &name);
        }
    }

    HGLRC context;
    Gl gl;
    GLuint name = 0;
    std::vector<GpuPlayer> packed;
    float eye_height = 0.f, previous_eye_height = 0.f;
};

struct PlayerSkeletonGpu::Resources {
    explicit Resources(HGLRC current) : context(current) {
        if (!supports_compute(gl)) {
            return;
        }
        GLint blocks = 0, bindings = 0;
        glGetIntegerv(max_compute_storage_blocks, &blocks);
        glGetIntegerv(max_storage_bindings, &bindings);
        const auto required = static_cast<GLint>(compute_slots.size());
        if (blocks >= required && bindings >= required) {
            compute = build_program(gl, std::array{std::pair{compute_shader, player_compute}});
            if (compute) {
                output_count = part_counts.size();
            }
        }
        if (!compute) {
            std::string source = player_compute;
            source.insert(source.find('\n') + 1, "#define OPENDRIP_NO_TAG_BACKGROUNDS\n");
            compute = build_program(gl, std::array{std::pair{compute_shader, source.c_str()}});
        }
        if (!compute) {
            return;
        }
        draw = build_program(gl, std::array{std::pair{vertex_shader, skeleton_vertex},
                                            std::pair{fragment_shader, skeleton_fragment}});
        if (!draw) {
            return;
        }
        count = gl.GetUniformLocation(compute, "player_count");
        protocol = gl.GetUniformLocation(compute, "protocol_version");
        partial = gl.GetUniformLocation(compute, "partial");
        eye_height = gl.GetUniformLocation(compute, "eye_height");
        previous_eye_height = gl.GetUniformLocation(compute, "previous_eye_height");
        model_enabled = gl.GetUniformLocation(compute, "model_enabled");
        box_enabled = gl.GetUniformLocation(compute, "box_enabled");
        skeleton_enabled = gl.GetUniformLocation(compute, "skeleton_enabled");
        box_range = gl.GetUniformLocation(compute, "box_range_squared");
        skeleton_range = gl.GetUniformLocation(compute, "skeleton_range_squared");
        frustum = gl.GetUniformLocation(compute, "frustum[0]");
        if (supports_tags()) {
            tag_enabled = gl.GetUniformLocation(compute, "tag_enabled");
            tag_range = gl.GetUniformLocation(compute, "tag_range_squared");
            tag_alpha = gl.GetUniformLocation(compute, "tag_alpha");
            tag_yaw = gl.GetUniformLocation(compute, "tag_yaw");
            tag_pitch = gl.GetUniformLocation(compute, "tag_pitch");
        }
        projection = gl.GetUniformLocation(draw, "projection");
        view = gl.GetUniformLocation(draw, "model_view");
        part = gl.GetUniformLocation(draw, "part");
        draw_part_count = gl.GetUniformLocation(draw, "part_count");
        draw_tag_quad = gl.GetUniformLocation(draw, "tag_quad");
        gl.GenBuffers(static_cast<GLsizei>(output_count * 2), buffers.data());
        ready = std::all_of(buffers.begin(), buffers.begin() + output_count * 2,
                            [](GLuint buffer) { return buffer != 0; });
    }

    ~Resources() {
        if (context != wglGetCurrentContext()) {
            return;
        }
        if (gl.DeleteBuffers) {
            gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        }
        if (compute) {
            gl.DeleteProgram(compute);
        }
        if (draw) {
            gl.DeleteProgram(draw);
        }
    }

    bool supports_tags() const { return output_count == part_counts.size(); }
    void dispatch(const InputBuffer& input, const FireballWarningCamera& camera, std::int32_t version_selection,
                  const PlayerBoxSettings* boxes, const PlayerSkeletonSettings* skeleton, bool model,
                  const PlayerTagGpuDraw* tags);
    void render(Geometry geometry, const FireballWarningCamera& camera, GLuint vao);

    HGLRC context;
    Gl gl;
    GLuint compute = 0, draw = 0;
    GLint count = -1, protocol = -1, partial = -1, eye_height = -1, previous_eye_height = -1, frustum = -1;
    GLint model_enabled = -1, box_enabled = -1, skeleton_enabled = -1, box_range = -1, skeleton_range = -1;
    GLint tag_enabled = -1, tag_range = -1, tag_alpha = -1, tag_yaw = -1, tag_pitch = -1;
    GLint projection = -1, view = -1, part = -1, draw_part_count = -1, draw_tag_quad = -1;
    std::array<GLuint, part_counts.size() * 2> buffers{};
    bool ready = false;
    std::size_t output_count = part_counts.size() - 1;
    std::size_t instance_count = 0;
    std::size_t allocated_count = 0;
};

PlayerSkeletonGpu::PlayerSkeletonGpu() = default;
PlayerSkeletonGpu::~PlayerSkeletonGpu() = default;

void PlayerSkeletonGpu::initialize_input() {
    const HGLRC context = wglGetCurrentContext();
    if (context && (!input_ || input_->context != context || !input_->name)) {
        input_ = std::make_unique<InputBuffer>(context);
    }
}

void PlayerSkeletonGpu::publish(const std::vector<PlayerSkeletonRecord>& records, const PlayerSkeletonSettings& skeleton,
                                const PlayerBoxSettings& boxes, const PlayerModelSettings& model,
                                float eye_height, float previous_eye_height, const PlayerTagGpuPublication* tags) {
    if (!input_ || !input_->name || input_->context != wglGetCurrentContext()) {
        return;
    }
    auto& packed = input_->packed;
    const auto count = std::min(records.size(), maximum_players);
    packed.reserve(count);
    packed.clear();
    const PlayerTagSettings tags_disabled{};
    const auto& tag_settings = tags ? tags->settings : tags_disabled;
    for (std::size_t index = 0; index < count; ++index) {
        const auto& record = records[index];
        const auto* tint = skeleton_tint(record, skeleton);
        const auto* tag = tags && index < tags->records.size() ? &tags->records[index] : nullptr;
        const auto dimensions = player_tag_gpu_dimensions(tag ? tag->words : PlayerTagWords{}, tag_settings);
        GpuPlayer player{
            player_model_gpu_color(record, model),
            player_box_gpu_color(record, record.dynamic_rgb, boxes),
            tint ? std::array{(*tint)[0], (*tint)[1], (*tint)[2], 1.0f} : std::array<float, 4>{},
            pack_position(record.position), pack_position(record.previous_position),
            {record.pitch, record.previous_pitch, record.yaw, record.previous_yaw},
            {record.body_yaw, record.previous_body_yaw, record.yaw, record.previous_yaw},
            {record.walk_speed, record.previous_walk_speed, record.swing_progress, record.previous_swing_progress},
            {static_cast<float>(record.ticks_existed), record.walk_position, dimensions.half_width, dimensions.half_height},
            record.height, record.sneaking, record.left_hand_holding_item, record.right_hand_holding_item,
            record.aiming_bow, {tag && tag->scoreboard, tags && tags->settings.fixed_scale, 0},
        };
        if (record.excluded) {
            // The DLL exposes per-overlay filters on top of the shared player group.
            if (skeleton.hide_excluded) player.skeleton_color[3] = 0.0f;
            if (boxes.hide_excluded) player.box_color[3] = 0.0f;
            if (model.hide_excluded) player.model_color[3] = 0.0f;
        }
        packed.push_back(player);
    }
    const auto& gl = input_->gl;
    GLint previous = 0;
    glGetIntegerv(shader_storage_binding, &previous);
    gl.BindBuffer(shader_storage, input_->name);
    gl.BufferData(shader_storage, static_cast<std::ptrdiff_t>(packed.size() * sizeof(GpuPlayer)),
                  packed.empty() ? nullptr : packed.data(), dynamic_draw);
    gl.BindBuffer(shader_storage, static_cast<GLuint>(previous));
    input_->eye_height = eye_height;
    input_->previous_eye_height = previous_eye_height != -1.f ? previous_eye_height : eye_height;
}

std::size_t PlayerSkeletonGpu::published_count() const noexcept {
    return input_ && input_->context == wglGetCurrentContext() ? input_->packed.size() : 0;
}

std::vector<PlayerTagBackground> PlayerSkeletonGpu::tag_backgrounds(PlayerTagView view,
                                                                     const PlayerTagSettings& settings,
                                                                     bool translucent) const {
    std::vector<PlayerTagBackground> backgrounds;
    const auto count = published_count();
    if (!count) {
        return backgrounds;
    }
    view.eye_height = input_->eye_height;
    view.previous_eye_height = input_->previous_eye_height;
    backgrounds.reserve(count);
    for (const auto& player : input_->packed) {
        const PlayerTagGpuBackgroundInput tag{
            player.position, player.previous, {player.age_and_walk[2], player.age_and_walk[3]},
            player.height, player.sneaking != 0, player.tag_fields[0] != 0, player.tag_fields[1] != 0,
        };
        if (tag.dimensions.half_width == 0.f) {
            continue;
        }
        if (const auto background = layout_player_tag_gpu_background(tag, view, settings, translucent)) {
            backgrounds.push_back(*background);
        }
    }
    return backgrounds;
}

void PlayerSkeletonGpu::prepare_frame(const FireballWarningCamera& camera, std::int32_t version_selection,
                                     const PlayerBoxSettings* boxes, const PlayerSkeletonSettings* skeleton, bool model,
                                     const PlayerTagGpuDraw* tags) {
    frame_ready_ = false;
    tag_frame_ready_ = false;
    const HGLRC context = wglGetCurrentContext();
    if (!context || (!boxes && !skeleton && !model && !tags)) {
        return;
    }
    if (!resources_ || resources_->context != context) {
        resources_ = std::make_unique<Resources>(context);
    }
    if (!resources_->ready) {
        return;
    }
    auto& resources = *resources_;
    resources.instance_count = published_count();
    tag_frame_ready_ = resources.supports_tags() && tags;
    if (resources.instance_count && (boxes || skeleton || model || tag_frame_ready_)) {
        resources.dispatch(*input_, camera, version_selection, boxes, skeleton, model, tags);
    }
    frame_ready_ = true;
}

bool PlayerSkeletonGpu::tag_frame_ready() const noexcept {
    return tag_frame_ready_ && resources_->context == wglGetCurrentContext();
}

bool PlayerSkeletonGpu::can_draw(Geometry geometry, GLuint vao) const noexcept {
    return frame_ready_ && resources_->context == wglGetCurrentContext() && vao != 0 &&
           (geometry != Geometry::tag || tag_frame_ready_);
}

bool PlayerSkeletonGpu::draw(Geometry geometry, const FireballWarningCamera& camera, GLuint vao) {
    if (!can_draw(geometry, vao)) {
        return false;
    }
    if (resources_->instance_count) {
        resources_->render(geometry, camera, vao);
    }
    return true;
}

void PlayerSkeletonGpu::Resources::dispatch(const InputBuffer& input, const FireballWarningCamera& camera,
                                            std::int32_t version_selection, const PlayerBoxSettings* boxes,
                                            const PlayerSkeletonSettings* skeleton, bool model,
                                            const PlayerTagGpuDraw* tags) {
    const StorageBindings bindings(gl, compute_slots, output_count * 2 + 1);
    if (instance_count != allocated_count) {
        for (std::size_t output = 0; output < output_count; ++output) {
            gl.BindBuffer(shader_storage, buffers[output * 2]);
            gl.BufferData(shader_storage, static_cast<std::ptrdiff_t>(instance_count * part_counts[output] * 16 * sizeof(float)),
                          nullptr, dynamic_copy);
            gl.BindBuffer(shader_storage, buffers[output * 2 + 1]);
            gl.BufferData(shader_storage, static_cast<std::ptrdiff_t>(instance_count * 4 * sizeof(float)),
                          nullptr, dynamic_copy);
        }
        allocated_count = instance_count;
    }
    gl.BindBufferBase(shader_storage, compute_slots[0], input.name);
    for (std::size_t index = 0; index < output_count * 2; ++index) {
        gl.BindBufferBase(shader_storage, compute_slots[index + 1], buffers[index]);
    }

    const auto planes = world_frustum(camera.model_view, camera.projection);
    std::array<float, 24> packed_frustum;
    for (std::size_t index = 0; index < planes.size(); ++index) {
        std::copy(planes[index].begin(), planes[index].end(), packed_frustum.begin() + index * 4);
    }
    GLint previous_program = 0;
    glGetIntegerv(current_program, &previous_program);
    gl.UseProgram(compute);
    gl.Uniform1i(count, static_cast<GLint>(instance_count));
    gl.Uniform1i(protocol, version_selection);
    gl.Uniform1f(partial, camera.partial);
    gl.Uniform1f(eye_height, input.eye_height);
    gl.Uniform1f(previous_eye_height, input.previous_eye_height);
    gl.Uniform1i(model_enabled, model);
    gl.Uniform1i(box_enabled, boxes != nullptr);
    gl.Uniform1i(skeleton_enabled, skeleton != nullptr);
    gl.Uniform1f(box_range, boxes ? static_cast<float>(player_box_range_squared(boxes->distance_limit)) : 0.0f);
    gl.Uniform1f(skeleton_range, skeleton ? static_cast<float>(player_box_range_squared(skeleton->distance_limit)) : 0.0f);
    if (supports_tags()) {
        gl.Uniform1i(tag_enabled, tags != nullptr);
        if (tags) {
            gl.Uniform1f(tag_range, static_cast<float>(player_box_range_squared(tags->range_limit)));
            gl.Uniform1f(tag_alpha, tags->translucent ? 0.5f : 1.0f);
            gl.Uniform1f(tag_yaw, tags->yaw);
            gl.Uniform1f(tag_pitch, tags->pitch);
        }
    }
    gl.Uniform4fv(frustum, static_cast<GLsizei>(planes.size()), packed_frustum.data());
    gl.DispatchCompute((static_cast<GLuint>(instance_count) + group_size - 1) / group_size, 1, 1);
    gl.MemoryBarrier(storage_barrier);
    gl.UseProgram(static_cast<GLuint>(previous_program));
}

void PlayerSkeletonGpu::Resources::render(Geometry geometry, const FireballWarningCamera& camera, GLuint vao) {
    const StorageBindings bindings(gl, draw_slots);
    const auto output = static_cast<std::size_t>(geometry);
    const auto part_count = part_counts[output];
    gl.BindBufferBase(shader_storage, draw_slots[0], buffers[output * 2]);
    gl.BindBufferBase(shader_storage, draw_slots[1], buffers[output * 2 + 1]);
    const auto projection_matrix = float_matrix(camera.projection);
    const auto view_matrix = float_matrix(camera.model_view);
    gl.UseProgram(draw);
    gl.BindVertexArray(vao);
    gl.UniformMatrix4fv(projection, 1, GL_FALSE, projection_matrix.data());
    gl.UniformMatrix4fv(view, 1, GL_FALSE, view_matrix.data());
    gl.Uniform1i(draw_part_count, static_cast<GLint>(part_count));
    const bool tag = geometry == Geometry::tag;
    gl.Uniform1i(draw_tag_quad, tag);
    const auto index_count = tag ? static_cast<GLsizei>(player_tag_background_indices.size()) : 36;
    for (GLuint index = 0; index < part_count; ++index) {
        gl.Uniform1i(part, static_cast<GLint>(index));
        gl.DrawElementsInstanced(GL_TRIANGLES, index_count, GL_UNSIGNED_SHORT, nullptr,
                                 static_cast<GLsizei>(instance_count));
    }
}

}
