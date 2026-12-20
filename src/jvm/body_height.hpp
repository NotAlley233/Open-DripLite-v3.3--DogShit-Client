#pragma once

#include "jni_objects.hpp"

#include <cmath>
#include <optional>

namespace opendrip::world_entities {

class BodyHeight {
public:
    BodyHeight(JNIEnv* env, const JniClassLookup& lookup, jclass entity, bool legacy) : legacy_(legacy) {
        const auto type = legacy ? entity : lookup.find("bup");
        if (type) {
            height_ = checked_jni(env, host_get_field_id(env, 
                type, host_name("K", "height", "field_70131_O", "b", "height"), "F"));
        }
        if (!legacy && height_) {
            dimensions_ = checked_jni(env, host_get_field_id(env, 
                entity, host_name("bb", "bb", "bb", "bb", "dimensions"),
                host_name("Lbup;", "Lbup;", "Lbup;", "Lbup;",
                          "Lnet/minecraft/world/entity/EntityDimensions;")));
        }
    }

    std::optional<float> read(JNIEnv* env, jobject entity) const {
        if (!entity || env->ExceptionCheck()) {
            return std::nullopt;
        }
        if (!height_) {
            return 1.8f;
        }
        if (legacy_) {
            const auto height = env->GetFloatField(entity, height_);
            return clear_jni_error(env) ? std::nullopt : std::optional(height);
        }
        const auto dimensions = dimensions_ ? env->GetObjectField(entity, dimensions_) : nullptr;
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (!dimensions) {
            return 0.0f;
        }
        const auto height = env->GetFloatField(dimensions, height_);
        env->DeleteLocalRef(dimensions);
        return clear_jni_error(env) ? std::nullopt : std::optional(height);
    }

    std::optional<float> read_finite(JNIEnv* env, jobject entity) const {
        const auto height = read(env, entity);
        return height && std::isfinite(*height) ? height : std::nullopt;
    }

private:
    bool legacy_;
    jfieldID height_ = nullptr;
    jfieldID dimensions_ = nullptr;
};

}
