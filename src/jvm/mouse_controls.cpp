#include "host_names.hpp"
#include "mouse_controls.hpp"

#include "world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

std::optional<float> read_legacy_sensitivity(JNIEnv* env, jclass type, jobject settings) {
    for (const auto* name : {"a", "mouseSensitivity", "field_74341_c"}) {
        if (const auto field = get_field(env, type, name, "F")) {
            const float value = env->GetFloatField(settings, field);
            return clear_jni_error(env) ? std::nullopt : std::optional(value);
        }
    }
    return 0.0f;
}

std::optional<float> read_modern_sensitivity(JNIEnv* env, jclass type, jobject settings) {
    const auto field = get_field(env, type, "ao", "Lfln;");
    if (!field) {
        return 0.0f;
    }
    const auto option = env->GetObjectField(settings, field);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!option) {
        return 0.0f;
    }
    const auto option_type = checked_jni(env, env->GetObjectClass(option));
    if (!option_type) {
        return std::nullopt;
    }
    const auto value_field = get_field(env, option_type, "k", "Ljava/lang/Object;");
    if (!value_field) {
        return 0.0f;
    }
    const auto value = env->GetObjectField(option, value_field);
    const bool failed = clear_jni_error(env);
    env->DeleteLocalRef(option);
    if (failed) {
        return std::nullopt;
    }
    if (!value) {
        return 0.0f;
    }

    const auto double_type = checked_jni(env, host_find_class(env, "java/lang/Double"));
    if (!double_type || !env->IsInstanceOf(value, double_type)) {
        return std::nullopt;
    }
    const auto number = get_field(env, double_type, "value", "D");
    if (!number) {
        return 0.0f;
    }
    const auto sensitivity = env->GetDoubleField(value, number);
    return clear_jni_error(env) ? std::nullopt : std::optional(static_cast<float>(sensitivity));
}

}

std::optional<float> MouseSensitivityCache::read(JNIEnv* env, GameVersion version, jobject settings) {
    if (sensitivity_ != unread) {
        return sensitivity_;
    }
    if (!env || env->ExceptionCheck()) {
        return std::nullopt;
    }
    if (!settings) {
        sensitivity_ = 0.0f;
        return sensitivity_;
    }
    const LocalFrame refs(env, 5);
    const auto type = refs ? checked_jni(env, env->GetObjectClass(settings)) : nullptr;
    if (!type) {
        return std::nullopt;
    }
    const auto value = version == GameVersion::modern ? read_modern_sensitivity(env, type, settings)
                                                       : read_legacy_sensitivity(env, type, settings);
    if (value) {
        sensitivity_ = *value;
    }
    return value;
}

jmethodID bind_entity_turn(JNIEnv* env, GameVersion version, jclass entity) {
    const bool modern = version == GameVersion::modern;
    return get_method(env, entity, modern ? "b" : "c", modern ? "(DD)V" : "(FF)V");
}

bool call_entity_turn(JNIEnv* env, GameVersion version, jobject entity, jmethodID turn, float x, float y) {
    jvalue arguments[2]{};
    if (version == GameVersion::modern) {
        arguments[0].d = x;
        arguments[1].d = y;
    } else {
        arguments[0].f = x;
        arguments[1].f = y;
    }
    env->CallVoidMethodA(entity, turn, arguments);
    return !clear_jni_error(env);
}

}
