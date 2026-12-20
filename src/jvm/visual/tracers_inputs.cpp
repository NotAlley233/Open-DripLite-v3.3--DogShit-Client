#include "../minecraft.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace opendrip {
namespace {

bool has_fixed_function_matrices() {
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    int major = 0, minor = 0;
    if (!version || std::sscanf(version, "%d.%d", &major, &minor) != 2) {
        return false;
    }
    if (major < 3) {
        return true;
    }
    if (major == 3 && minor < 2) {
        constexpr GLenum context_flags = 0x821e;
        GLint flags = 0;
        glGetIntegerv(context_flags, &flags);
        return minor == 0 && (flags & 1) == 0;
    }
    constexpr GLenum context_profile_mask = 0x9126;
    GLint profile = 0;
    glGetIntegerv(context_profile_mask, &profile);
    return (profile & 1) == 0;
}

bool modern_view_bobbing(JNIEnv* env, jobject settings, jclass settings_type) {
    const auto method = checked_jni(env, host_get_method_id(env, settings_type, "ae", "()Lfln;"));
    const auto option = method ? checked_jni(env, env->CallObjectMethod(settings, method)) : nullptr;
    const auto type = option ? checked_jni(env, env->GetObjectClass(option)) : nullptr;
    const auto get = type ? checked_jni(env, host_get_method_id(env, type, "k", "()Ljava/lang/Object;")) : nullptr;
    const auto value = get ? checked_jni(env, env->CallObjectMethod(option, get)) : nullptr;
    const auto boolean_type = value ? checked_jni(env, host_find_class(env, "java/lang/Boolean")) : nullptr;
    const auto unbox = boolean_type && env->IsInstanceOf(value, boolean_type)
        ? checked_jni(env, host_get_method_id(env, boolean_type, "booleanValue", "()Z")) : nullptr;
    if (!unbox) {
        return false;
    }
    const auto enabled = env->CallBooleanMethod(value, unbox);
    return !clear_jni_error(env) && enabled;
}

void read_modern_bobbing(JNIEnv* env, jobject camera, PlayerTracerView& view) {
    const auto type = checked_jni(env, env->GetObjectClass(camera));
    const auto current = type ? checked_jni(env, host_get_field_id(env, type, "ci", "F")) : nullptr;
    const auto previous = current ? checked_jni(env, host_get_field_id(env, type, "ch", "F")) : nullptr;
    if (!previous) {
        return;
    }
    const float amount = env->GetFloatField(camera, current);
    const float previous_amount = env->GetFloatField(camera, previous);
    if (!clear_jni_error(env) && std::isfinite(amount) && std::isfinite(previous_amount)) {
        view.bob_amount = amount;
        view.previous_bob_amount = previous_amount;
        view.view_bobbing = true;
    }
}

}

LegacyTracerCamera::~LegacyTracerCamera() {
    restore();
}

void LegacyTracerCamera::restore() noexcept {
    if (!settings_) {
        return;
    }
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixd(projection_.data());
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixd(model_view_.data());
    glMatrixMode(static_cast<GLenum>(matrix_mode_));
    clear_jni_error(env_);
    env_->SetBooleanField(settings_, option_, JNI_TRUE);
    clear_jni_error(env_);
    settings_ = nullptr;
}

std::optional<FireballWarningMatrix> LegacyTracerCamera::capture(JNIEnv* env, jclass client_type, jobject client,
                                                                  jobject settings, jfieldID option, float partial,
                                                                  LegacyCameraSetup setup) {
    const auto renderer_field = checked_jni(env, host_get_field_id(env, client_type, "o", "Lbfk;"));
    const auto renderer = renderer_field ? checked_jni(env, env->GetObjectField(client, renderer_field)) : nullptr;
    const auto renderer_type = renderer ? checked_jni(env, env->GetObjectClass(renderer)) : nullptr;
    const auto setup_camera = renderer_type ? checked_jni(env, host_get_method_id(env, renderer_type, "a", "(FI)V")) : nullptr;
    if (!setup_camera || !has_fixed_function_matrices()) {
        return std::nullopt;
    }

    glGetIntegerv(GL_MATRIX_MODE, &matrix_mode_);
    glGetDoublev(GL_MODELVIEW_MATRIX, model_view_.data());
    glGetDoublev(GL_PROJECTION_MATRIX, projection_.data());
    env_ = env;
    settings_ = settings;
    option_ = option;
    env->SetBooleanField(settings, option, JNI_FALSE);
    if (clear_jni_error(env)) {
        restore();
        return std::nullopt;
    }

    setup(env, renderer, setup_camera, partial);
    if (clear_jni_error(env)) {
        restore();
        return std::nullopt;
    }
    FireballWarningMatrix unbobbed{};
    glGetDoublev(GL_MODELVIEW_MATRIX, unbobbed.data());
    if (unbobbed[15] == 0.0 ||
        !std::all_of(unbobbed.begin(), unbobbed.end(), [](double value) { return std::isfinite(value); })) {
        restore();
        return std::nullopt;
    }
    return unbobbed;
}

std::optional<PlayerTracerView> Minecraft::player_tracer_view(JNIEnv* env, GameVersion version,
                                                               const FireballWarningCamera& camera,
                                                               const WorldViewHistory& history, LegacyCameraSetup setup,
                                                               LegacyTracerCamera& legacy_camera) {
    const bool legacy = version == GameVersion::legacy;
    PlayerTracerView view{};
    view.model_view = camera.model_view;
    view.partial_tick = camera.partial;
    view.eye_height = camera.eye_height;
    view.version = host_selection();
    view.perspective = history.perspective;
    if (history.yaw_pitch) {
        view.yaw = (*history.yaw_pitch)[0];
        view.pitch = (*history.yaw_pitch)[1];
    }
    if (view_override_active()) {
        const auto angles = view_override_.display();
        view.yaw = angles.yaw;
        view.pitch = angles.pitch;
    }

    legacy_camera.restore();
    const auto& locals = legacy_camera.locals_.emplace(env, 16);
    const auto camera_entity = world_view_camera_.entity;
    if (!locals || !camera_entity || !player_skeleton_view_ ||
        !env->IsSameObject(camera_entity, player_skeleton_view_)) {
        return std::nullopt;
    }
    if (legacy) {
        view.eye_height = read_entity_eye_height(env, version, camera_entity).value_or(0.0f);
    }
    if (!legacy && view.perspective != 0) {
        return view;
    }
    const JniClassLookup lookup(env, client_class_);
    const auto player_type = lookup.find(legacy ? "wn" : "coy");
    if (!player_type || !env->IsInstanceOf(camera_entity, player_type)) {
        return view;
    }
    const auto client = checked_jni(env, env->GetStaticObjectField(client_class_, instance_));
    const auto settings = client && settings_ ? checked_jni(env, env->GetObjectField(client, settings_)) : nullptr;
    const auto settings_type = settings ? checked_jni(env, env->GetObjectClass(settings)) : nullptr;
    if (!settings_type) {
        return view;
    }
    if (legacy) {
        const auto option = checked_jni(env, host_get_field_id(env, settings_type, "d", "Z"));
        const auto enabled = option ? env->GetBooleanField(settings, option) : JNI_FALSE;
        if (!clear_jni_error(env) && enabled) {
            view.legacy_unbobbed_model_view = legacy_camera.capture(env, client_class_, client, settings, option,
                                                                   view.partial_tick, setup);
            if (!view.legacy_unbobbed_model_view) {
                return std::nullopt;
            }
            view.view_bobbing = true;
        }
    } else if (modern_view_bobbing(env, settings, settings_type)) {
        // Selection 54 supplies zero for both walk-phase endpoints.
        read_modern_bobbing(env, camera_entity, view);
    }
    return view;
}

}
