#include "freelook_inputs.hpp"

#include "../jni_objects.hpp"
#include "trajectories_collision.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

struct ViewFields {
    const char* entity_class;
    const char* timer_class;
    const char* timer_signature;
    const char* timer;
    const char* partial;
    const char* perspective;
    const char* yaw;
    const char* pitch;
    const char* previous_yaw;
    const char* previous_pitch;
    const char* terrain_class;
    const char* terrain_signature;
    const char* terrain_renderer;
    const char* terrain_yaw;
    const char* terrain_pitch;
};

constexpr ViewFields profiles[] = {
    {"pk", "avl", "Lavl;", "Y", "c", "aB", "y", "z", "A", "B", "bfr", "Lbfr;", "g", "M", "L"},
    {"net.minecraft.entity.Entity", "net.minecraft.util.Timer", "Lnet/minecraft/util/Timer;",
     "timer", "renderPartialTicks", "thirdPersonView",
     "rotationYaw", "rotationPitch", "prevRotationYaw", "prevRotationPitch",
     "net.minecraft.client.renderer.RenderGlobal", "Lnet/minecraft/client/renderer/RenderGlobal;",
     "renderGlobal", "lastViewEntityYaw", "lastViewEntityPitch"},
    {"net.minecraft.entity.Entity", "net.minecraft.util.Timer", "Lnet/minecraft/util/Timer;",
     "field_71428_T", "field_74281_c", "field_74320_O",
     "field_70177_z", "field_70125_A", "field_70126_B", "field_70127_C",
     "net.minecraft.client.renderer.RenderGlobal", "Lnet/minecraft/client/renderer/RenderGlobal;",
     "field_71438_f", "field_174994_L", "field_175000_K"}
};

jfieldID field(JNIEnv* env, jclass type, const char* name, const char* descriptor) {
    return checked_jni(env, host_get_field_id(env, type, name, descriptor));
}

std::optional<float> read_float(JNIEnv* env, jobject owner, jfieldID id) {
    const float value = env->GetFloatField(owner, id);
    return !clear_jni_error(env) && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

bool can_access(JNIEnv* env, jobject owner) {
    return env && owner && !env->ExceptionCheck();
}

bool write_float(JNIEnv* env, jobject owner, jfieldID id, float value) {
    env->SetFloatField(owner, id, value);
    return !clear_jni_error(env);
}

}

bool LegacyViewOverrideInputs::bind(JNIEnv* env, jclass client_class, jclass settings_class) {
    *this = {};
    if (!can_access(env, client_class) || !settings_class) {
        return false;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return false;
    }
    const JniClassLookup lookup(env, client_class);
    for (const auto& profile : profiles) {
        const auto timer = field(env, client_class, profile.timer, profile.timer_signature);
        if (!timer) {
            continue;
        }
        const auto entity_class = lookup.find(profile.entity_class);
        const auto timer_class = lookup.find(profile.timer_class);
        if (!entity_class || !timer_class) {
            continue;
        }
        const auto partial = field(env, timer_class, profile.partial, "F");
        const auto perspective = field(env, settings_class, profile.perspective, "I");
        const auto yaw = field(env, entity_class, profile.yaw, "F");
        const auto pitch = field(env, entity_class, profile.pitch, "F");
        const auto previous_yaw = field(env, entity_class, profile.previous_yaw, "F");
        const auto previous_pitch = field(env, entity_class, profile.previous_pitch, "F");
        if (partial && perspective && yaw && pitch && previous_yaw && previous_pitch) {
            timer_ = timer;
            partial_ = partial;
            perspective_ = perspective;
            yaw_ = yaw;
            pitch_ = pitch;
            previous_yaw_ = previous_yaw;
            previous_pitch_ = previous_pitch;
            if (const auto manager = lookup.find("biu")) {
                render_manager_ = field(env, client_class, "aa", "Lbiu;");
                renderer_yaw_ = field(env, manager, "e", "F");
                renderer_pitch_ = field(env, manager, "f", "F");
            }
            terrain_renderer_ = field(env, client_class, profile.terrain_renderer, profile.terrain_signature);
            if (terrain_renderer_) {
                if (const auto terrain = lookup.find(profile.terrain_class)) {
                    terrain_yaw_ = field(env, terrain, profile.terrain_yaw, "D");
                    terrain_pitch_ = field(env, terrain, profile.terrain_pitch, "D");
                }
            }
            const auto& entity_profile = world_entities::entity_profile(GameVersion::legacy);
            if (world_entities::bind_axes(env, entity_class, entity_profile.current, position_) &&
                world_entities::bind_axes(env, entity_class, entity_profile.previous, previous_position_)) {
                eye_height_ = world_entities::get_method(env, entity_class, "aS", "()F");
            }
            return true;
        }
    }
    return false;
}

std::optional<LegacyViewOverrideFrame> LegacyViewOverrideInputs::sample(
    JNIEnv* env, jobject client, jobject settings, jobject camera) const {
    if (!*this || !can_access(env, client) || !settings || !camera) {
        return std::nullopt;
    }
    const LocalFrame locals(env, 1);
    if (!locals) {
        return std::nullopt;
    }
    const auto timer = checked_jni(env, env->GetObjectField(client, timer_));
    if (!timer) {
        return std::nullopt;
    }
    const auto partial = read_float(env, timer, partial_);
    const auto perspective = env->GetIntField(settings, perspective_);
    if (clear_jni_error(env) || !partial) {
        return std::nullopt;
    }
    const auto camera_angles = read_angles(env, camera);
    return camera_angles
        ? std::optional(LegacyViewOverrideFrame{*camera_angles, *partial, perspective}) : std::nullopt;
}

std::optional<ViewDistances> LegacyViewOverrideInputs::sample_distances(
    JNIEnv* env, jclass client_type, jobject world, jobject camera, const LegacyViewOverrideFrame& frame,
    ViewRotation display, float multiplier, bool bypass_display_collision, ViewOverrideDistance& distance) const {
    if (!eye_height_ || !can_access(env, camera) || !world || !client_type) {
        return std::nullopt;
    }
    ViewPosition current, previous;
    if (!world_entities::read_axes(env, camera, position_, current) ||
        !world_entities::read_axes(env, camera, previous_position_, previous)) {
        return std::nullopt;
    }
    const float eye_height = env->CallFloatMethod(camera, eye_height_);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    ViewPosition eye;
    for (std::size_t axis = 0; axis < eye.size(); ++axis) {
        eye[axis] = previous[axis] + (current[axis] - previous[axis]) * frame.partial;
    }
    eye[1] += eye_height;
    if (!std::all_of(eye.begin(), eye.end(), [](double coordinate) { return std::isfinite(coordinate); })) {
        return std::nullopt;
    }

    const LocalFrame locals(env);
    TrajectoryCollision collision;
    if (!locals || !collision.bind_block_ray(env, GameVersion::legacy, client_type, world, camera)) {
        return std::nullopt;
    }
    const ViewRayQuery queries{
        &collision,
        [](void* context, const ViewPosition& from, const ViewPosition& to) {
            return static_cast<TrajectoryCollision*>(context)->reclip_block(from, to);
        }
    };
    const ViewRotation physical{frame.camera.yaw, frame.camera.pitch};
    const auto distances = distance.sample(eye, physical, display, multiplier, bypass_display_collision, queries);
    return collision.failed() ? std::nullopt : std::optional(distances);
}

std::optional<LegacyViewOverrideAngles> LegacyViewOverrideInputs::read_angles(JNIEnv* env, jobject entity) const {
    if (!*this || !can_access(env, entity)) {
        return std::nullopt;
    }
    const auto yaw = read_float(env, entity, yaw_);
    const auto pitch = read_float(env, entity, pitch_);
    const auto previous_yaw = read_float(env, entity, previous_yaw_);
    const auto previous_pitch = read_float(env, entity, previous_pitch_);
    if (!yaw || !pitch || !previous_yaw || !previous_pitch) {
        return std::nullopt;
    }
    return LegacyViewOverrideAngles{*yaw, *pitch, *previous_yaw, *previous_pitch};
}

bool LegacyViewOverrideInputs::set_perspective(JNIEnv* env, jobject settings, int32_t perspective) const {
    if (!*this || !can_access(env, settings)) {
        return false;
    }
    env->SetIntField(settings, perspective_, perspective);
    return !clear_jni_error(env);
}

bool LegacyViewOverrideInputs::set_angles(JNIEnv* env, jobject entity, const LegacyViewOverrideAngles& angles) const {
    if (!*this || !can_access(env, entity) || !std::isfinite(angles.yaw) || !std::isfinite(angles.pitch) ||
        !std::isfinite(angles.previous_yaw) || !std::isfinite(angles.previous_pitch)) {
        return false;
    }
    return write_float(env, entity, yaw_, angles.yaw) &&
           write_float(env, entity, previous_yaw_, angles.previous_yaw) &&
           write_float(env, entity, pitch_, angles.pitch) &&
           write_float(env, entity, previous_pitch_, angles.previous_pitch);
}

bool LegacyViewOverrideInputs::set_angle(JNIEnv* env, jobject entity, ViewRotationAxis axis, float value) const {
    if (!*this || !can_access(env, entity) || !std::isfinite(value)) {
        return false;
    }
    const bool yaw = axis == ViewRotationAxis::yaw;
    return write_float(env, entity, yaw ? yaw_ : pitch_, value) &&
           write_float(env, entity, yaw ? previous_yaw_ : previous_pitch_, value);
}

bool LegacyViewOverrideInputs::set_renderer_angles(JNIEnv* env, jobject client, ViewRotation angles,
                                                 std::optional<ViewRotationAxis> axis) const {
    if (!client || !render_manager_ || !renderer_yaw_ || !renderer_pitch_) {
        return true;
    }
    const LocalFrame locals(env, 1);
    if (!locals) {
        return false;
    }
    const auto manager = env->GetObjectField(client, render_manager_);
    if (clear_jni_error(env)) {
        return false;
    }
    return !manager || ((axis == ViewRotationAxis::yaw || write_float(env, manager, renderer_pitch_, angles.pitch)) &&
                        (axis == ViewRotationAxis::pitch || write_float(env, manager, renderer_yaw_, angles.yaw)));
}

bool LegacyViewOverrideInputs::set_terrain_angle(JNIEnv* env, jobject client, ViewRotationAxis axis, float value) const {
    const auto field_id = axis == ViewRotationAxis::yaw ? terrain_yaw_ : terrain_pitch_;
    if (!client || !terrain_renderer_ || !field_id) {
        return true;
    }
    const LocalFrame locals(env, 1);
    if (!locals) {
        return false;
    }
    const auto renderer = env->GetObjectField(client, terrain_renderer_);
    if (clear_jni_error(env)) {
        return false;
    }
    if (!renderer) {
        return true;
    }

    jdouble previous = env->GetDoubleField(renderer, field_id);
    if (clear_jni_error(env)) {
        return false;
    }
    // The original float setter changes the low word of this double on x64 HotSpot.
    std::uint64_t bits;
    std::uint32_t angle_bits;
    static_assert(sizeof(bits) == sizeof(previous) && sizeof(angle_bits) == sizeof(value));
    std::memcpy(&bits, &previous, sizeof(bits));
    std::memcpy(&angle_bits, &value, sizeof(angle_bits));
    bits = (bits & 0xffffffff00000000ull) | angle_bits;
    std::memcpy(&previous, &bits, sizeof(previous));
    env->SetDoubleField(renderer, field_id, previous);
    return !clear_jni_error(env);
}

}
