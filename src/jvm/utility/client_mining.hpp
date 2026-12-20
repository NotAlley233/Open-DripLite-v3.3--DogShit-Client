#pragma once

#include "../world_entities.hpp"

#include <optional>

namespace opendrip {
namespace client_mining {

struct Binding {
    jobject controller = nullptr;
    jfieldID field = nullptr;
};

inline Binding bind(JNIEnv* env, GameVersion version, jclass client_type, jobject client) {
    const bool modern = version == GameVersion::modern;
    const auto controller_field = world_entities::get_field(
        env, client_type, modern ? "r" : "c", modern ? "Lggk;" : "Lbda;");
    const auto controller = controller_field ?
        checked_jni(env, env->GetObjectField(client, controller_field)) : nullptr;
    if (!controller) {
        return {};
    }
    const auto controller_type = JniClassLookup(env, client_type).find(modern ? "ggk" : "bda");
    return {controller, controller_type ?
        world_entities::get_field(env, controller_type, modern ? "i" : "h", "Z") : nullptr};
}

}

inline bool read_client_mining(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                               std::optional<bool>* cache) {
    if (cache && cache->has_value()) {
        return **cache;
    }

    bool active = false;
    if (env && client_type && client && !env->ExceptionCheck()) {
        const LocalFrame refs(env);
        const auto binding = refs ? client_mining::bind(env, version, client_type, client) : client_mining::Binding{};
        if (binding.field) {
            const auto value = env->GetBooleanField(binding.controller, binding.field);
            active = !clear_jni_error(env) && value != JNI_FALSE;
        }
    }
    if (cache) {
        *cache = active;
    }
    return active;
}

inline void cancel_client_mining(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                 std::optional<bool>* cache) {
    if (env && client_type && client && !env->ExceptionCheck()) {
        const LocalFrame refs(env);
        const auto binding = refs ? client_mining::bind(env, version, client_type, client) : client_mining::Binding{};
        if (binding.field) {
            env->SetBooleanField(binding.controller, binding.field, JNI_FALSE);
            clear_jni_error(env);
        }
    }
    if (cache) {
        *cache = false;
    }
}

}
