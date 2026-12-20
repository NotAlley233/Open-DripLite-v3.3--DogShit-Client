#include "fireballs_camera.hpp"

#include "../jni_objects.hpp"
#include "../minecraft.hpp"
#include "../world_entities.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

using AxisNames = std::array<const char*, 3>;

constexpr AxisNames legacy_position{"s", "t", "u"};
constexpr AxisNames legacy_previous{"P", "Q", "R"};
constexpr AxisNames modern_position{"d", "e", "f"};
constexpr AxisNames modern_previous{"K", "L", "M"};
constexpr double radians_per_degree = 0.017453292519943295;
constexpr double third_person_distance = 4.0;

bool finite(double value) {
    return std::isfinite(value);
}

bool valid_projection(const FireballWarningMatrix& matrix) {
    return std::all_of(matrix.begin(), matrix.end(), finite) &&
           (matrix[3] != 0.0 || matrix[7] != 0.0 || matrix[11] != 0.0 || matrix[15] != 0.0);
}

jobject object_field(JNIEnv* env, jclass type, jobject object, const char* name, const char* descriptor) {
    const auto field = checked_jni(env, host_get_field_id(env, type, name, descriptor));
    return field ? checked_jni(env, env->GetObjectField(object, field)) : nullptr;
}

jobject object_field(JNIEnv* env, jobject object, const char* name, const char* descriptor) {
    const auto type = object ? checked_jni(env, env->GetObjectClass(object)) : nullptr;
    return type ? object_field(env, type, object, name, descriptor) : nullptr;
}

jobject static_object_field(JNIEnv* env, jclass type, const char* name, const char* descriptor) {
    const auto field = checked_jni(env, host_get_static_field_id(env, type, name, descriptor));
    return field ? checked_jni(env, env->GetStaticObjectField(type, field)) : nullptr;
}

std::optional<float> float_field(JNIEnv* env, jclass type, jobject object, const char* name,
                                 std::optional<float> missing_field = std::nullopt) {
    const auto field = checked_jni(env, host_get_field_id(env, type, name, "F"));
    if (!field) {
        return missing_field;
    }
    const float value = env->GetFloatField(object, field);
    return !clear_jni_error(env) && finite(value) ? std::optional(value) : std::nullopt;
}

std::optional<FireballWarningPosition> read_axes(JNIEnv* env, jclass type, jobject object, const AxisNames& names) {
    FireballWarningPosition values;
    for (size_t axis = 0; axis < names.size(); ++axis) {
        const auto field = checked_jni(env, host_get_field_id(env, type, names[axis], "D"));
        if (!field) {
            return std::nullopt;
        }
        values[axis] = env->GetDoubleField(object, field);
        if (clear_jni_error(env) || !finite(values[axis])) {
            return std::nullopt;
        }
    }
    return values;
}

std::optional<WorldViewEndpoints> read_endpoints(JNIEnv* env, GameVersion version, jclass camera_type, jobject camera) {
    const bool legacy = version == GameVersion::legacy;
    const auto coords = legacy ? camera : object_field(env, camera_type, camera, "t", "Lfbb;");
    const auto coord_type = legacy ? camera_type : (coords ? checked_jni(env, env->GetObjectClass(coords)) : nullptr);
    if (!coord_type) {
        return std::nullopt;
    }
    const auto position = read_axes(env, coord_type, coords, legacy ? legacy_position : modern_position);
    const auto previous = read_axes(env, camera_type, camera, legacy ? legacy_previous : modern_previous);
    return position && previous ? std::optional(WorldViewEndpoints{*position, *previous}) : std::nullopt;
}

std::optional<FireballWarningPosition> interpolate_center(const WorldViewEndpoints& endpoints, float partial,
                                                         WorldViewHistory* history) {
    if (history) {
        history->current = endpoints.current;
        history->previous = endpoints.previous;
    }
    auto position = endpoints.previous;
    for (size_t axis = 0; axis < position.size(); ++axis) {
        position[axis] += (endpoints.current[axis] - position[axis]) * partial;
    }
    return std::all_of(position.begin(), position.end(), finite) ? std::optional(position) : std::nullopt;
}

bool read_direct_matrix(JNIEnv* env, jclass active_render_info, const char* name, FireballWarningMatrix& output) {
    const auto buffer = static_object_field(env, active_render_info, name, "Ljava/nio/FloatBuffer;");
    if (!buffer) {
        return false;
    }
    const auto capacity = env->GetDirectBufferCapacity(buffer);
    if (clear_jni_error(env) || capacity < static_cast<jlong>(output.size())) {
        return false;
    }
    const auto* address = env->GetDirectBufferAddress(buffer);
    if (clear_jni_error(env) || !address) {
        return false;
    }
    std::array<float, 16> matrix;
    std::memcpy(matrix.data(), address, sizeof(matrix));
    std::copy(matrix.begin(), matrix.end(), output.begin());
    return std::all_of(output.begin(), output.end(), finite);
}

bool read_legacy_matrices(JNIEnv* env, const JniClassLookup& lookup, FireballWarningCamera& camera) {
    const auto render_info = lookup.find("auz");
    if (render_info && read_direct_matrix(env, render_info, "b", camera.model_view) &&
        read_direct_matrix(env, render_info, "c", camera.projection) &&
        camera.model_view[15] != 0.0 && valid_projection(camera.projection)) {
        return true;
    }
    if (!wglGetCurrentContext()) {
        return false;
    }
    camera.projection = {};
    camera.model_view = {};
    glGetDoublev(GL_PROJECTION_MATRIX, camera.projection.data());
    glGetDoublev(GL_MODELVIEW_MATRIX, camera.model_view.data());
    return valid_projection(camera.projection) && camera.model_view[15] != 0.0 &&
           std::all_of(camera.model_view.begin(), camera.model_view.end(), finite);
}

std::optional<std::array<float, 2>> billboard_angles(JNIEnv* env, GameVersion version, jclass camera_type,
                                                    world_entities::EntitySample& camera, float partial, int mode) {
    auto angles = camera.body_angles(env, version, camera_type, partial);
    if (!angles || !finite((*angles)[0]) || !finite((*angles)[1])) {
        return std::nullopt;
    }
    if (mode == 2) {
        (*angles)[0] += 180.0f;
        (*angles)[1] = -(*angles)[1];
    }
    return angles;
}

double clip_distance(JNIEnv* env, const JniClassLookup& lookup, jclass client_type, jobject client,
                     const FireballWarningPosition& from, const FireballWarningPosition& to) {
    const auto world = object_field(env, client_type, client, "s", "Lgga;");
    const auto player = object_field(env, client_type, client, "t", "Lgkx;");
    const auto world_type = world ? checked_jni(env, env->GetObjectClass(world)) : nullptr;
    const auto clip = world_type ? checked_jni(env, host_get_method_id(env, world_type, "a", "(Ldfr;)Lfax;")) : nullptr;
    const auto vec = lookup.find("fbb");
    const auto context = lookup.find("dfr");
    const auto block = lookup.find("dfr$a");
    const auto fluid = lookup.find("dfr$b");
    if (!clip || !player || !vec || !context || !block || !fluid) {
        return third_person_distance;
    }
    const auto vec_init = checked_jni(env, host_get_method_id(env, vec, "<init>", "(DDD)V"));
    const auto context_init = checked_jni(env, host_get_method_id(env, 
        context, "<init>", "(Lfbb;Lfbb;Ldfr$a;Ldfr$b;Lbum;)V"));
    const auto visual = static_object_field(env, block, "c", "Ldfr$a;");
    const auto none = static_object_field(env, fluid, "a", "Ldfr$b;");
    if (!vec_init || !context_init || !visual || !none) {
        return third_person_distance;
    }
    const auto origin = checked_jni(env, env->NewObject(vec, vec_init, from[0], from[1], from[2]));
    const auto end = checked_jni(env, env->NewObject(vec, vec_init, to[0], to[1], to[2]));
    if (!origin || !end) {
        return third_person_distance;
    }
    const auto query = checked_jni(env, env->NewObject(context, context_init, origin, end, visual, none, player));
    const auto hit = query ? checked_jni(env, env->CallObjectMethod(world, clip, query)) : nullptr;
    const auto point = object_field(env, hit, "a", "Lfbb;");
    const auto location = point ? read_axes(env, vec, point, modern_position) : std::nullopt;
    if (!location) {
        return third_person_distance;
    }
    const double dx = (*location)[0] - from[0];
    const double dy = (*location)[1] - from[1];
    const double dz = (*location)[2] - from[2];
    return std::sqrt(std::min(third_person_distance * third_person_distance, dx * dx + dy * dy + dz * dz));
}

bool read_modern_view(JNIEnv* env, const JniClassLookup& lookup, jclass client_type, jobject client, jobject options,
                      jclass camera_type, world_entities::EntitySample& camera, FireballWarningCamera& output,
                      WorldViewHistory* history, const WorldEyeHistory& eye, std::optional<float>& fallback_eye) {
    const auto eye_height = read_world_eye_height(env, camera.entity, output.partial, eye, fallback_eye, history);
    if (!eye_height) {
        return false;
    }
    output.eye_height = *eye_height;
    // The world-pass origin uses eye history only after the first sample.
    if (eye.initialized()) {
        output.position[1] += output.eye_height;
    }
    if (!output.has_projection) {
        return true;
    }
    auto pitch = camera.interpolated_pitch(env, GameVersion::modern, camera_type, output.partial);
    auto yaw = camera.interpolated_yaw(env, GameVersion::modern, lookup, camera_type, output.partial);
    const auto mode = read_world_camera_mode(env, GameVersion::modern, options);
    if (!mode || !pitch || !yaw || !finite(*pitch) || !finite(*yaw)) {
        return false;
    }
    if (*mode == 2) {
        *pitch = -*pitch;
        *yaw += 180.0f;
    }
    double distance = 0.0;
    if (*mode > 0) {
        constexpr float ray_radians = static_cast<float>(radians_per_degree);
        const float pitch_rad = *pitch * ray_radians;
        const float yaw_rad = *yaw * ray_radians;
        const auto from = output.position;
        const double cos_pitch = std::cos(pitch_rad);
        const FireballWarningPosition to{
            from[0] + std::sin(yaw_rad) * cos_pitch * third_person_distance,
            from[1] + std::sin(pitch_rad) * third_person_distance,
            from[2] - std::cos(yaw_rad) * cos_pitch * third_person_distance
        };
        distance = clip_distance(env, lookup, client_type, client, from, to);
    }
    const double pitch_rad = *pitch * radians_per_degree;
    const double yaw_rad = (*yaw + 180.0f) * radians_per_degree;
    const double cx = std::cos(pitch_rad);
    const double sx = std::sin(pitch_rad);
    const double cy = std::cos(yaw_rad);
    const double sy = std::sin(yaw_rad);
    // Column-major Tz(-distance) * Rx(pitch) * Ry(yaw + 180).
    output.model_view = {
        cy, sx * sy, -cx * sy, 0.0,
        0.0, cx, sx, 0.0,
        sy, -sx * cy, cx * cy, 0.0,
        0.0, 0.0, -distance, 1.0
    };
    if (history) {
        history->perspective = *mode;
        history->yaw_pitch = billboard_angles(env, GameVersion::modern, camera_type, camera, output.partial, *mode);
    }
    return true;
}

}

std::optional<float> read_render_partial_tick(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                              std::optional<float> missing_timer) {
    const bool legacy = version == GameVersion::legacy;
    const auto timer = client ? object_field(env, client_type, client, legacy ? "Y" : "T", legacy ? "Lavl;" : "Lfla$b;")
                              : nullptr;
    if (!timer) {
        return missing_timer;
    }
    const auto type = checked_jni(env, env->GetObjectClass(timer));
    const auto missing_partial = missing_timer ? std::optional(0.0f) : std::nullopt;
    return type ? float_field(env, type, timer, legacy ? "c" : "d", missing_partial) : std::nullopt;
}

std::optional<WorldViewEndpoints> read_world_view_endpoints(JNIEnv* env, GameVersion version, jobject camera) {
    if (!env || !camera || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const auto camera_type = checked_jni(env, env->GetObjectClass(camera));
    return camera_type ? read_endpoints(env, version, camera_type, camera) : std::nullopt;
}

std::optional<float> read_entity_eye_height(JNIEnv* env, GameVersion version, jobject entity) {
    if (!env || !entity || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const auto type = checked_jni(env, env->GetObjectClass(entity));
    const auto method = type ? checked_jni(env, host_get_method_id(env, type, version == GameVersion::legacy ? "aS" : "cS",
                                                               "()F")) : nullptr;
    if (!method) {
        return std::nullopt;
    }
    const auto height = env->CallFloatMethod(entity, method);
    return !clear_jni_error(env) && finite(height) ? std::optional(height) : std::nullopt;
}

std::optional<float> read_world_eye_height(JNIEnv* env, jobject camera, float partial, const WorldEyeHistory& eye,
                                          std::optional<float>& fallback_eye, WorldViewHistory* history) {
    if (!eye.initialized()) {
        if (!fallback_eye) {
            fallback_eye = read_entity_eye_height(env, GameVersion::modern, camera);
        }
        if (fallback_eye && history) {
            history->eye_height = *fallback_eye;
            history->previous_eye_height = *fallback_eye;
        }
        return fallback_eye;
    }
    const float height = eye.previous + (eye.current - eye.previous) * partial;
    if (!finite(height)) {
        return std::nullopt;
    }
    if (history) {
        history->eye_height = eye.current;
        history->previous_eye_height = eye.previous;
    }
    return height;
}

std::optional<int> read_world_camera_mode(JNIEnv* env, GameVersion version, jobject options) {
    const auto type = options ? checked_jni(env, env->GetObjectClass(options)) : nullptr;
    if (!type) {
        return std::nullopt;
    }
    if (version == GameVersion::legacy) {
        const auto mode = checked_jni(env, host_get_field_id(env, type, "aB", "I"));
        if (!mode) {
            return std::nullopt;
        }
        const int value = env->GetIntField(options, mode);
        return clear_jni_error(env) ? std::nullopt : std::optional(value);
    }
    const auto get_camera_type = checked_jni(env, host_get_method_id(env, type, "aE", "()Lfkt;"));
    const auto mode = get_camera_type ? checked_jni(env, env->CallObjectMethod(options, get_camera_type)) : nullptr;
    const auto mode_type = mode ? checked_jni(env, env->GetObjectClass(mode)) : nullptr;
    const auto ordinal = mode_type ? checked_jni(env, host_get_method_id(env, mode_type, "ordinal", "()I")) : nullptr;
    if (!ordinal) {
        return std::nullopt;
    }
    const int value = env->CallIntMethod(mode, ordinal);
    return clear_jni_error(env) ? std::nullopt : std::optional(value);
}

bool capture_fireball_warning_projection(JNIEnv* env, jclass client_type, FireballWarningMatrix& projection) {
    if (!env || !client_type || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return false;
    }
    const auto render_system = JniClassLookup(env, client_type).find("com.mojang.blaze3d.systems.RenderSystem");
    const auto object = render_system ? static_object_field(
        env, render_system, "projectionMatrix", "Lorg/joml/Matrix4f;") : nullptr;
    const auto type = object ? checked_jni(env, env->GetObjectClass(object)) : nullptr;
    if (!type) {
        return false;
    }
    FireballWarningMatrix matrix;
    for (size_t index = 0; index < matrix.size(); ++index) {
        const char field[] = {'m', static_cast<char>('0' + index / 4), static_cast<char>('0' + index % 4), '\0'};
        const auto component = float_field(env, type, object, field);
        if (!component) {
            return false;
        }
        matrix[index] = *component;
    }
    if (!valid_projection(matrix)) {
        return false;
    }
    projection = matrix;
    return true;
}

std::optional<FireballWarningCamera> read_fireball_warning_camera(
    JNIEnv* env, GameVersion version, jclass client_type, jobject client, world_entities::EntitySample& camera,
    jobject options, const FireballWarningMatrix* modern_projection, const WorldViewEndpoints& endpoints,
    const WorldEyeHistory& eye, std::optional<float>& fallback_eye, WorldViewHistory* history) {
    if (!env || !client_type || !client || !camera.entity || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env, 32);
    if (!locals) {
        return std::nullopt;
    }
    const auto partial = read_render_partial_tick(env, version, client_type, client);
    const JniClassLookup lookup(env, client_type);
    const auto camera_type = lookup.find(world_entities::entity_profile(version).entity_type);
    if (!partial || !camera_type || !env->IsInstanceOf(camera.entity, camera_type)) {
        return std::nullopt;
    }
    const auto center = interpolate_center(endpoints, *partial, history);
    if (!center) {
        return std::nullopt;
    }
    FireballWarningCamera output{*center, {}, {}, *partial};
    if (version == GameVersion::legacy) {
        output.has_projection = read_legacy_matrices(env, lookup, output);
        if (history && output.has_projection) {
            const auto mode = read_world_camera_mode(env, version, options);
            history->perspective = mode.value_or(0);
            history->yaw_pitch = mode ? billboard_angles(env, version, camera_type, camera, *partial, *mode)
                                      : std::nullopt;
        }
        return output;
    }
    output.has_projection = modern_projection && valid_projection(*modern_projection);
    if (output.has_projection) {
        output.projection = *modern_projection;
    }
    return read_modern_view(env, lookup, client_type, client, options, camera_type, camera, output, history, eye,
                            fallback_eye)
        ? std::optional(output) : std::nullopt;
}

std::optional<FireballWarningCamera> read_fireball_warning_draw_camera(
    JNIEnv* env, GameVersion version, float partial, jobject camera,
    const WorldViewMatrices* matrices, const WorldViewEndpoints& endpoints, const WorldEyeHistory& eye,
    std::optional<float>& fallback_eye) {
    const auto center = interpolate_center(endpoints, partial, nullptr);
    if (!center) {
        return std::nullopt;
    }
    FireballWarningCamera output{*center, {}, {}, partial, matrices != nullptr};
    if (version == GameVersion::modern) {
        const auto eye_height = read_world_eye_height(env, camera, partial, eye, fallback_eye);
        if (!eye_height) {
            return std::nullopt;
        }
        output.eye_height = *eye_height;
        output.position[1] += *eye_height;
    }
    if (matrices) {
        output.model_view = matrices->model_view;
        output.projection = matrices->projection;
    }
    return output;
}

}
