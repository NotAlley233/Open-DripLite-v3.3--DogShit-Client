#pragma once

#include "body_height.hpp"
#include "jni_objects.hpp"
#include "minecraft.hpp"
#include "world_entity_frame.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

namespace opendrip::world_entities {

using Axes = std::array<const char*, 3>;
using CoordinateFields = std::array<jfieldID, 3>;

struct EntityProfile {
    const char* entity_type;
    const char* fireball_type;
    const char* position_type;
    const char* position_field;
    const char* position_descriptor;
    Axes current;
    Axes previous;
};

inline EntityProfile entity_profile(GameVersion version) {
    if (version == GameVersion::legacy) {
        const auto current = Axes{
            host_name("s", "posX", "field_70165_t", "d", "x"),
            host_name("t", "posY", "field_70163_u", "e", "y"),
            host_name("u", "posZ", "field_70161_v", "f", "z")};
        const auto previous = Axes{
            host_name("P", "lastTickPosX", "field_70142_S", "K", "xo"),
            host_name("Q", "lastTickPosY", "field_70137_T", "L", "yo"),
            host_name("R", "lastTickPosZ", "field_70136_U", "M", "zo")};
        return EntityProfile{"pk", "ws", nullptr, nullptr, nullptr, current, previous};
    }
    return EntityProfile{
        "bum", "cpl", "fbb", host_name("t", "t", "t", "t", "position"),
        host_name("Lfbb;", "Lfbb;", "Lfbb;", "Lfbb;", "Lnet/minecraft/world/phys/Vec3;"),
        Axes{host_name("d", "d", "d", "d", "x"), host_name("e", "e", "e", "e", "y"),
             host_name("f", "f", "f", "f", "z")},
        Axes{host_name("K", "K", "K", "K", "xo"), host_name("L", "L", "L", "L", "yo"),
             host_name("M", "M", "M", "M", "zo")}};
}

inline jfieldID get_field(JNIEnv* env, jclass owner, const char* name, const char* descriptor) {
    return checked_jni(env, host_get_field_id(env, owner, name, descriptor));
}

inline jmethodID get_method(JNIEnv* env, jclass owner, const char* name, const char* descriptor) {
    return checked_jni(env, host_get_method_id(env, owner, name, descriptor));
}

template <typename Handle>
std::optional<Handle> optional_angle_handle(JNIEnv* env, Handle handle, const char* missing_error) {
    if (!env->ExceptionCheck()) {
        return handle;
    }
    const auto error = env->ExceptionOccurred();
    env->ExceptionClear();
    const auto missing_type = checked_jni(env, host_find_class(env, missing_error));
    if (error && missing_type && env->IsInstanceOf(error, missing_type)) {
        return Handle{};
    }
    return std::nullopt;
}

inline jfieldID bind_death_flag(JNIEnv* env, GameVersion version, jclass entity_type, jclass living_type) {
    if (version == GameVersion::legacy) {
        return get_field(env, entity_type, host_name("I", "isDead", "field_70128_L", "be", "dead"), "Z");
    }
    return get_field(env, living_type, host_name("I", "isDead", "field_70128_L", "be", "dead"), "Z");
}

inline std::optional<jint> read_entity_age(JNIEnv* env, GameVersion, jobject entity) {
    const LocalFrame refs(env);
    const auto type = refs && entity ? checked_jni(env, env->GetObjectClass(entity)) : nullptr;
    const auto age = type
        ? get_field(env, type, host_name("W", "ticksExisted", "field_70173_aa", "af", "tickCount"), "I")
        : nullptr;
    if (!age) {
        return std::nullopt;
    }
    const auto value = env->GetIntField(entity, age);
    return clear_jni_error(env) ? std::nullopt : std::optional(value);
}

class EntityVitality {
public:
    bool bind(JNIEnv* env, GameVersion version, jclass entity_type, jclass living_type) {
        if (!entity_type || !living_type) {
            return false;
        }
        dead_ = bind_death_flag(env, version, entity_type, living_type);
        health_ = get_method(env, living_type, host_name("bn", "getHealth", "func_110143_aJ", "eD", "getHealth"),
                             "()F");
        return dead_ && health_;
    }

private:
    friend class EntitySample;

    jfieldID dead_ = nullptr;
    jmethodID health_ = nullptr;
};

inline jobject get_static_object(JNIEnv* env, jclass owner, const char* name, const char* descriptor) {
    const auto field = owner ? checked_jni(env, host_get_static_field_id(env, owner, name, descriptor)) : nullptr;
    return field ? checked_jni(env, env->GetStaticObjectField(owner, field)) : nullptr;
}

inline bool bind_axes(JNIEnv* env, jclass owner, const Axes& names, CoordinateFields& fields) {
    for (std::size_t index = 0; index < fields.size(); ++index) {
        fields[index] = get_field(env, owner, names[index], "D");
        if (!fields[index]) {
            return false;
        }
    }
    return true;
}

template <typename Position>
bool read_axes(JNIEnv* env, jobject owner, const CoordinateFields& fields, Position& position) {
    std::array<double, 3> values;
    for (std::size_t index = 0; index < values.size(); ++index) {
        values[index] = env->GetDoubleField(owner, fields[index]);
        if (clear_jni_error(env)) {
            return false;
        }
    }
    position = {values[0], values[1], values[2]};
    return true;
}

inline std::optional<jobject> coordinate_owner(JNIEnv* env, jobject entity, jfieldID source) {
    if (!entity) {
        return std::nullopt;
    }
    if (!source) {
        return entity;
    }
    const auto owner = env->GetObjectField(entity, source);
    return clear_jni_error(env) ? std::nullopt : std::optional<jobject>{owner};
}

template <typename Position>
bool read_coordinate_vector(JNIEnv* env, jobject entity, jfieldID source, const CoordinateFields& fields,
                            Position& position) {
    const auto owner = coordinate_owner(env, entity, source);
    if (!owner) {
        return false;
    }
    if (!*owner) {
        position = {};
        return true;
    }
    const bool read = read_axes(env, *owner, fields, position);
    if (source) {
        env->DeleteLocalRef(*owner);
    }
    return read;
}

class Coordinates {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass entity, const EntityProfile& profile) {
        return bind_current(env, lookup, entity, profile) && bind_axes(env, entity, profile.previous, previous_);
    }

    bool bind_current(JNIEnv* env, const JniClassLookup& lookup, jclass entity, const EntityProfile& profile) {
        auto current_type = entity;
        if (profile.position_type) {
            position_ = get_field(env, entity, profile.position_field, profile.position_descriptor);
            current_type = lookup.find(profile.position_type);
            if (!position_ || !current_type) {
                return false;
            }
        }
        return bind_axes(env, current_type, profile.current, current_);
    }

    template <typename Position>
    bool current(JNIEnv* env, jobject entity, Position& position) const {
        return read_coordinate_vector(env, entity, position_, current_, position);
    }

    template <typename Position>
    bool previous(JNIEnv* env, jobject entity, Position& position) const {
        return read_axes(env, entity, previous_, position);
    }

private:
    friend class EntitySample;

    static bool fill_axis(JNIEnv* env, jobject entity, jfieldID source, jfieldID field, double& value) {
        if (value != unread_coordinate) {
            return true;
        }
        const auto owner = coordinate_owner(env, entity, source);
        if (!owner) {
            return false;
        }
        if (!*owner) {
            value = 0.0;
            return true;
        }
        const double sample = env->GetDoubleField(*owner, field);
        if (source) {
            env->DeleteLocalRef(*owner);
        }
        if (clear_jni_error(env)) {
            return false;
        }
        value = sample;
        return true;
    }

    static bool fill_axes(JNIEnv* env, jobject entity, jfieldID source, const CoordinateFields& fields,
                          std::array<double, 3>& values) {
        for (std::size_t axis = 0; axis < values.size(); ++axis) {
            if (!fill_axis(env, entity, source, fields[axis], values[axis])) {
                return false;
            }
        }
        return true;
    }

    jfieldID position_ = nullptr;
    CoordinateFields current_{};
    CoordinateFields previous_{};
};

class Velocities {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass entity, const EntityProfile& profile) {
        if (!profile.position_type) {
            velocity_ = nullptr;
            return bind_axes(env, entity,
                             {host_name("v", "motionX", "field_70159_w", "dy", "getDeltaMovement"),
                              host_name("w", "motionY", "field_70181_x", "dy", "getDeltaMovement"),
                              host_name("x", "motionZ", "field_70179_y", "dy", "getDeltaMovement")},
                             axes_);
        }
        velocity_ = get_field(env, entity, host_name("v", "motionX", "field_70159_w", "az", "deltaMovement"),
                              profile.position_descriptor);
        const auto velocity_type = velocity_ ? lookup.find(profile.position_type) : nullptr;
        return velocity_type && bind_axes(env, velocity_type, profile.current, axes_);
    }

    template <typename Position>
    bool read(JNIEnv* env, jobject entity, Position& velocity) const {
        return read_coordinate_vector(env, entity, velocity_, axes_, velocity);
    }

private:
    friend class EntitySample;

    jfieldID velocity_ = nullptr;
    CoordinateFields axes_{};
};

inline jobject read_entities(JNIEnv* env, jclass world_type, jobject world, GameVersion version) {
    if (version == GameVersion::legacy) {
        const auto field = get_field(env, world_type, host_name("f", "loadedEntityList", "field_72996_f",
                                                               "f", "loadedEntityList"), "Ljava/util/List;");
        return field ? checked_jni(env, env->GetObjectField(world, field)) : nullptr;
    }
    const auto method = get_method(env, world_type,
                                   host_name("d", "d", "d", "d", "entitiesForRendering", "d"),
                                   "()Ljava/lang/Iterable;");
    return method ? checked_jni(env, env->CallObjectMethod(world, method)) : nullptr;
}

class EntityTraversal {
public:
    bool bind(JNIEnv* env, GameVersion version) {
        if (version == GameVersion::legacy) {
            const auto list = checked_jni(env, host_find_class(env, "java/util/List"));
            to_array_ = list ? get_method(env, list, "toArray", "()[Ljava/lang/Object;") : nullptr;
            return to_array_ != nullptr;
        }
        const auto iterable = checked_jni(env, host_find_class(env, "java/lang/Iterable"));
        const auto iterator = checked_jni(env, host_find_class(env, "java/util/Iterator"));
        if (!iterable || !iterator) {
            return false;
        }
        iterator_ = get_method(env, iterable, "iterator", "()Ljava/util/Iterator;");
        has_next_ = get_method(env, iterator, "hasNext", "()Z");
        next_ = get_method(env, iterator, "next", "()Ljava/lang/Object;");
        return iterator_ && has_next_ && next_;
    }

    template <typename Visitor>
    bool visit(JNIEnv* env, jobject entities, Visitor visitor) const {
        if (to_array_) {
            const auto array = static_cast<jobjectArray>(checked_jni(env, env->CallObjectMethod(entities, to_array_)));
            if (!array) {
                return false;
            }
            const auto count = env->GetArrayLength(array);
            if (clear_jni_error(env)) {
                return false;
            }
            for (jsize index = 0; index < count; ++index) {
                const LocalFrame entity_frame(env, 8);
                if (!entity_frame) {
                    return false;
                }
                const auto entity = env->GetObjectArrayElement(array, index);
                if (clear_jni_error(env) || (entity && !visitor(entity))) {
                    return false;
                }
            }
            return true;
        }
        const auto iterator = checked_jni(env, env->CallObjectMethod(entities, iterator_));
        if (!iterator) {
            return false;
        }
        for (;;) {
            const bool more = env->CallBooleanMethod(iterator, has_next_);
            if (clear_jni_error(env)) {
                return false;
            }
            if (!more) {
                return true;
            }
            const LocalFrame entity_frame(env, 8);
            if (!entity_frame) {
                return false;
            }
            const auto entity = env->CallObjectMethod(iterator, next_);
            if (clear_jni_error(env) || (entity && !visitor(entity))) {
                return false;
            }
        }
    }

private:
    jmethodID to_array_ = nullptr;
    jmethodID iterator_ = nullptr;
    jmethodID has_next_ = nullptr;
    jmethodID next_ = nullptr;
};

inline std::optional<jint> EntitySample::id(JNIEnv* env, jfieldID field) {
    if (id_ == -1) {
        const auto id = env->GetIntField(entity, field);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        id_ = id;
    }
    return id_;
}

template <typename Reader>
std::optional<jobject> read_cached_reference(JNIEnv* env, jobject& cached, Reader read) {
    if (!cached) {
        const auto object = read();
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (object) {
            cached = checked_jni(env, env->NewGlobalRef(object));
            env->DeleteLocalRef(object);
            if (!cached) {
                return std::nullopt;
            }
        }
    }
    return cached;
}

inline std::optional<jobject> EntitySample::object_field(JNIEnv* env, jfieldID field, jobject& cached) {
    return read_cached_reference(env, cached, [&] { return env->GetObjectField(entity, field); });
}

inline std::optional<bool> EntitySample::below_name_score(JNIEnv* env, const JniClassLookup& lookup,
                                                          jclass player, bool legacy) {
    if (below_name_score_) {
        return below_name_score_;
    }
    const LocalFrame refs(env, 8);
    if (!refs) {
        return std::nullopt;
    }
    if (!scoreboard_) {
        const auto getter = get_method(env, player,
                                       host_name("cp", "getWorldScoreboard", "func_96123_co", "gy", "getScoreboard"),
                                       host_name("()Lauo;", "()Lnet/minecraft/scoreboard/Scoreboard;",
                                                 "()Lnet/minecraft/scoreboard/Scoreboard;",
                                                 "()Lfcg;", "()Lnet/minecraft/world/scores/Scoreboard;"));
        if (!getter) {
            return false;
        }
        const auto scoreboard = read_cached_reference(env, scoreboard_, [&] {
            return env->CallObjectMethod(entity, getter);
        });
        if (!scoreboard) {
            return std::nullopt;
        }
        if (!*scoreboard) {
            return false;
        }
    }
    const auto type = checked_jni(env, env->GetObjectClass(scoreboard_));
    if (!type) {
        return std::nullopt;
    }
    const auto objective = get_method(env, type,
                                      host_name("a", "getObjectiveInDisplaySlot", "func_96539_a",
                                                "a", "getDisplayObjective"),
                                      host_name("(I)Lauk;", "(I)Lnet/minecraft/scoreboard/ScoreObjective;",
                                                "(I)Lnet/minecraft/scoreboard/ScoreObjective;",
                                                "(Lfbx;)Lfby;",
                                                "(Lnet/minecraft/world/scores/DisplaySlot;)Lnet/minecraft/world/scores/Objective;"));
    if (!objective) {
        return below_name_score_ = false;
    }

    jobject below_name = nullptr;
    if (!legacy) {
        const auto slots = lookup.find("fbx");
        const auto field = slots
            ? checked_jni(env, host_get_static_field_id(env, slots,
                                                     host_name("c", "c", "c", "c", "BELOW_NAME"),
                                                     host_name("Lfbx;", "Lfbx;", "Lfbx;", "Lfbx;",
                                                               "Lnet/minecraft/world/scores/DisplaySlot;")))
            : nullptr;
        if (field) {
            below_name = env->GetStaticObjectField(slots, field);
            if (clear_jni_error(env)) {
                return std::nullopt;
            }
        }
        if (!below_name) {
            return below_name_score_ = false;
        }
    }

    const auto result = legacy ? env->CallObjectMethod(scoreboard_, objective, 2)
                               : env->CallObjectMethod(scoreboard_, objective, below_name);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    return below_name_score_ = (result != nullptr);
}

inline std::optional<jobject> EntitySample::bounding_box(JNIEnv* env, jfieldID field) {
    return object_field(env, field, bounding_box_);
}

inline std::optional<double> EntitySample::box_coordinate(JNIEnv* env, jobject box, jfieldID field,
                                                          std::size_t axis, bool maximum) {
    auto& value = (maximum ? box_maximum_ : box_minimum_)[axis];
    return Coordinates::fill_axis(env, box, nullptr, field, value) ? std::optional(value) : std::nullopt;
}

inline bool EntitySample::dropped_box_corner(JNIEnv* env, jobject box, const CoordinateFields& fields, bool maximum,
                                              std::array<double, 3>& corner) {
    auto& cached = maximum ? box_maximum_ : box_minimum_;
    auto& sampled = dropped_corners_read_[maximum];
    if (!sampled || cached.front() == -1.0) {
        if (!read_axes(env, box, fields, cached)) {
            return false;
        }
        sampled = true;
    }
    corner = cached;
    return true;
}

inline std::optional<jobject> EntitySample::vehicle(JNIEnv* env, jfieldID field) {
    return object_field(env, field, vehicle_);
}

inline std::optional<DroppedItemStack*> EntitySample::dropped_stack(JNIEnv* env, jmethodID method) {
    const auto stack = read_cached_reference(env, dropped_stack_.stack, [&] {
        return env->CallObjectMethod(entity, method);
    });
    if (!stack) {
        return std::nullopt;
    }
    return *stack ? &dropped_stack_ : nullptr;
}

inline std::optional<float> EntitySample::health(JNIEnv* env, const EntityVitality& vitality) {
    if (health_ == (std::numeric_limits<float>::max)()) {
        float value = env->CallFloatMethod(entity, vitality.health_);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (std::isnan(value)) {
            value = 20.0f;
        } else if (value < 0.0f) {
            value = 0.0f;
        }
        health_ = value;
    }
    return health_;
}

inline std::optional<float> EntitySample::maximum_health(JNIEnv* env, jmethodID method) {
    if (maximum_health_ == unread_float) {
        const auto value = method ? env->CallFloatMethod(entity, method) : 0.0f;
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        maximum_health_ = std::isnan(value) ? 20.0f : value;
    }
    return maximum_health_;
}

inline std::optional<float> EntitySample::absorption(JNIEnv* env, jmethodID method) {
    if (absorption_ == unread_float) {
        const auto value = method ? env->CallFloatMethod(entity, method) : 0.0f;
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        absorption_ = value >= 0.0f ? value : 0.0f;
    }
    return absorption_;
}

inline std::optional<bool> EntitySample::unavailable(JNIEnv* env, const EntityVitality& vitality) {
    if (unavailable_) {
        return unavailable_;
    }
    const bool dead = env->GetBooleanField(entity, vitality.dead_);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (dead) {
        unavailable_ = true;
    } else if (const auto life = health(env, vitality)) {
        unavailable_ = *life <= 0.0f;
    }
    return unavailable_;
}

inline bool EntitySample::is_fireball(JNIEnv* env, jclass type) {
    if (!type) {
        return false;
    }
    if (!fireball_) {
        fireball_ = env->IsInstanceOf(entity, type) == JNI_TRUE;
    }
    return *fireball_;
}

template <typename Reader>
std::optional<float> EntitySample::body_height(Reader read) {
    if (body_height_ == unread_float) {
        const auto height = read();
        if (!height) {
            return std::nullopt;
        }
        body_height_ = *height;
    }
    return body_height_;
}

inline std::optional<float> EntitySample::eye_height(JNIEnv* env, jmethodID method) {
    return eye_height([&] {
        const auto value = method ? env->CallFloatMethod(entity, method) : 0.0f;
        return clear_jni_error(env) ? std::nullopt : std::optional(value);
    });
}

template <typename Reader>
std::optional<float> EntitySample::eye_height(Reader read) {
    if (eye_height_ == unread_float) {
        const auto height = read();
        if (!height) {
            return std::nullopt;
        }
        eye_height_ = *height;
    }
    return eye_height_;
}

inline std::optional<float> EntitySample::angle(JNIEnv* env, jfieldID field, float& value) {
    if (value == unread_float) {
        const auto sample = env->GetFloatField(entity, field);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        value = sample;
    }
    return value;
}

inline std::optional<float> EntitySample::yaw(JNIEnv* env, jfieldID field) {
    return angle(env, field, yaw_);
}

inline std::optional<float> EntitySample::pitch(JNIEnv* env, jfieldID field) {
    return angle(env, field, pitch_);
}

inline std::optional<float> EntitySample::angle_field(JNIEnv* env, jclass type, const char* name, float& value) {
    if (value != unread_float) {
        return value;
    }
    const auto field = optional_angle_handle(env, host_get_field_id(env, type, name, "F"), "java/lang/NoSuchFieldError");
    if (!field) {
        return std::nullopt;
    }
    if (!*field) {
        value = 0.0f;
        return value;
    }
    return angle(env, *field, value);
}

inline std::optional<float> EntitySample::body_yaw(JNIEnv* env, GameVersion, jclass type) {
    return angle_field(env, type,
                       host_name("y", "rotationYaw", "field_70177_z", "aA", "yRot"), body_yaw_);
}

inline std::optional<float> EntitySample::body_pitch(JNIEnv* env, GameVersion, jclass type) {
    return angle_field(env, type,
                       host_name("z", "rotationPitch", "field_70125_A", "aB", "xRot"), body_pitch_);
}

inline std::optional<std::array<float, 2>> EntitySample::body_angles(
    JNIEnv* env, GameVersion version, jclass type, float partial) {
    const auto previous_yaw = angle_field(
        env, type, host_name("A", "prevRotationYaw", "field_70126_B", "N", "yRotO"), previous_body_yaw_);
    const auto yaw = body_yaw(env, version, type);
    const auto previous_pitch = angle_field(
        env, type, host_name("B", "prevRotationPitch", "field_70127_C", "O", "xRotO"), previous_body_pitch_);
    const auto pitch = body_pitch(env, version, type);
    if (!previous_yaw || !yaw || !previous_pitch || !pitch) {
        return std::nullopt;
    }
    return std::array{*previous_yaw + (*yaw - *previous_yaw) * partial,
                      *previous_pitch + (*pitch - *previous_pitch) * partial};
}

inline std::optional<float> EntitySample::interpolated_yaw(JNIEnv* env, GameVersion version,
                                                           const JniClassLookup& lookup, jclass type, float partial) {
    if (interpolated_yaw_ != unread_float) {
        return interpolated_yaw_;
    }
    const bool legacy = version == GameVersion::legacy;
    bool passenger = false;
    if (!legacy) {
        const auto method = optional_angle_handle(
            env,
            host_get_method_id(env, type, host_name("bZ", "bZ", "bZ", "bZ", "isPassenger"), "()Z"),
            "java/lang/NoSuchMethodError");
        if (!method) {
            return std::nullopt;
        }
        if (*method) {
            passenger = env->CallBooleanMethod(entity, *method) == JNI_TRUE;
            if (clear_jni_error(env)) {
                return std::nullopt;
            }
        }
    }
    const auto yaw_type = passenger ? lookup.find("bvi") : type;
    if (!yaw_type || (passenger && !env->IsInstanceOf(entity, yaw_type))) {
        return std::nullopt;
    }
    float head_yaw = unread_float, previous_head_yaw = unread_float;
    const auto current = passenger
        ? angle_field(env, yaw_type, host_name("aZ", "aZ", "aZ", "aZ", "yHeadRot"), head_yaw)
        : body_yaw(env, version, yaw_type);
    if (!current) {
        return std::nullopt;
    }
    const auto previous = passenger
        ? angle_field(env, yaw_type, host_name("ba", "ba", "ba", "ba", "yHeadRotO"), previous_head_yaw)
        : angle_field(env, yaw_type, host_name("A", "prevRotationYaw", "field_70126_B", "N", "yRotO"),
                      previous_body_yaw_);
    if (!previous) {
        return std::nullopt;
    }
    interpolated_yaw_ = *previous + (*current - *previous) * partial;
    return interpolated_yaw_;
}

inline std::optional<float> EntitySample::interpolated_pitch(JNIEnv* env, GameVersion, jclass type, float partial) {
    if (interpolated_pitch_ != unread_float) {
        return interpolated_pitch_;
    }
    float previous_pitch = unread_float, current_pitch = unread_float;
    const auto previous = angle_field(
        env, type, host_name("B", "prevRotationPitch", "field_70127_C", "O", "xRotO"), previous_pitch);
    if (!previous) {
        return std::nullopt;
    }
    const auto current = angle_field(
        env, type, host_name("z", "rotationPitch", "field_70125_A", "aB", "xRot"), current_pitch);
    if (!current) {
        return std::nullopt;
    }
    interpolated_pitch_ = *previous + (*current - *previous) * partial;
    return interpolated_pitch_;
}

inline void EntitySample::clear_angles() noexcept {
    yaw_ = pitch_ = unread_float;
}

template <typename Reader>
std::optional<jint> EntitySample::counter(EntityCounter counter, Reader read) {
    auto& cached = counters_[static_cast<std::size_t>(counter)];
    if (cached != -1) {
        return cached;
    }
    const auto value = read();
    if (value) {
        cached = *value;
    }
    return value;
}

inline std::optional<jint> read_remaining_use_ticks(JNIEnv* env, GameVersion version, jclass client_type,
                                                   jobject player, EntitySample* sample = nullptr) {
    const auto read = [&]() -> std::optional<jint> {
        if (!env || !client_type || !player || env->ExceptionCheck()) {
            return std::nullopt;
        }
        const LocalFrame refs(env);
        if (!refs) {
            return std::nullopt;
        }
        const bool modern = version == GameVersion::modern;
        const auto type = JniClassLookup(env, client_type).find(modern ? "bvi" : "wn");
        const auto method = type && env->IsInstanceOf(player, type)
            ? get_method(env, type, host_name("bR", "getItemInUseCount", "func_71052_bv",
                                              "fC", "getUseItemRemainingTicks"), "()I")
            : nullptr;
        const auto ticks = method ? env->CallIntMethod(player, method) : 0;
        return clear_jni_error(env) ? std::nullopt : std::optional(ticks);
    };
    return sample ? sample->counter(EntityCounter::remaining_use_ticks, read) : read();
}

template <typename Reader>
std::optional<bool> EntitySample::flag(EntityFlag flag, Reader read) {
    auto& cached = flags_[static_cast<std::size_t>(flag)];
    if (!cached) {
        cached = read();
    }
    return cached;
}

inline std::optional<bool> EntitySample::sneaking(JNIEnv* env, jmethodID method) {
    return flag(EntityFlag::sneaking, [&] {
        const bool value = method && env->CallBooleanMethod(entity, method) == JNI_TRUE;
        return clear_jni_error(env) ? std::nullopt : std::optional{value};
    });
}

inline bool EntitySample::profile_name(JNIEnv* env, jmethodID method, const std::string*& name) {
    name = nullptr;
    if (!profile_name_) {
        const LocalFrame refs(env, 4);
        if (!refs) {
            return false;
        }
        const auto string = static_cast<jstring>(env->CallObjectMethod(entity, method));
        if (clear_jni_error(env)) {
            return false;
        }
        if (!string) {
            return true;
        }
        const auto release = [env, string](const char* bytes) { env->ReleaseStringUTFChars(string, bytes); };
        const std::unique_ptr<const char, decltype(release)> bytes(env->GetStringUTFChars(string, nullptr), release);
        if (clear_jni_error(env) || !bytes) {
            return false;
        }
        profile_name_.emplace(bytes.get());
    }
    name = &*profile_name_;
    return true;
}

template <typename Reader>
std::optional<std::uint64_t> EntitySample::classification_key(Reader read) {
    if (classification_key_ != 0) {
        return classification_key_;
    }
    const auto key = read();
    if (key) {
        classification_key_ = *key;
    }
    return key;
}

template <typename Position>
bool EntitySample::current(JNIEnv* env, const Coordinates& coordinates, Position& position) {
    if (!Coordinates::fill_axes(env, entity, coordinates.position_, coordinates.current_, current_)) {
        return false;
    }
    position = {current_[0], current_[1], current_[2]};
    return true;
}

template <typename Position>
bool EntitySample::previous(JNIEnv* env, const Coordinates& coordinates, Position& position) {
    if (!Coordinates::fill_axes(env, entity, nullptr, coordinates.previous_, previous_)) {
        return false;
    }
    position = {previous_[0], previous_[1], previous_[2]};
    return true;
}

inline std::optional<double> EntitySample::current_axis(JNIEnv* env, const Coordinates& coordinates, std::size_t axis) {
    auto& value = current_[axis];
    return Coordinates::fill_axis(env, entity, coordinates.position_, coordinates.current_[axis], value)
        ? std::optional(value) : std::nullopt;
}

inline std::optional<double> EntitySample::interpolated_axis(JNIEnv* env, const Coordinates& coordinates,
                                                            float partial, std::size_t axis) {
    auto& value = interpolated_[axis];
    if (value == unread_coordinate) {
        auto& previous = previous_[axis];
        if (!Coordinates::fill_axis(env, entity, nullptr, coordinates.previous_[axis], previous)) {
            return std::nullopt;
        }
        const auto current = current_axis(env, coordinates, axis);
        if (!current) {
            return std::nullopt;
        }
        const double delta = *current - previous;
        value = static_cast<double>(partial) * delta + previous;
    }
    return value;
}

template <typename Position>
bool EntitySample::interpolated(JNIEnv* env, const Coordinates& coordinates, float partial, Position& position) {
    for (std::size_t axis = 0; axis < interpolated_.size(); ++axis) {
        if (!interpolated_axis(env, coordinates, partial, axis)) {
            return false;
        }
    }
    position = {interpolated_[0], interpolated_[1], interpolated_[2]};
    return true;
}

template <typename Position>
bool EntitySample::velocity(JNIEnv* env, const Velocities& velocities, Position& velocity) {
    for (std::size_t axis = 0; axis < velocity_.size(); ++axis) {
        auto& component = velocity_[axis];
        if (component == unread_float) {
            double value = unread_coordinate;
            if (!Coordinates::fill_axis(env, entity, velocities.velocity_, velocities.axes_[axis], value)) {
                return false;
            }
            component = static_cast<float>(value);
        }
    }
    velocity = {velocity_[0], velocity_[1], velocity_[2]};
    return true;
}

template <typename Visitor>
bool WorldEntityFrame::visit(JNIEnv* env, Visitor visitor, EntityGroup group) {
    if (!env || env->ExceptionCheck()) {
        return false;
    }
    visited_ = true;
    for (auto& sample : entities_) {
        if (!sample.in_group(group)) {
            continue;
        }
        const LocalFrame locals(env, 8);
        if (!locals || !visitor(sample)) {
            return false;
        }
    }
    return true;
}

inline EntitySample* WorldEntityFrame::find_by_id(JNIEnv* env, jfieldID field, jint id, EntityGroup group) {
    EntitySample* found = nullptr;
    visit(env, [&](EntitySample& sample) {
        const auto candidate = sample.id(env, field);
        if (!candidate) {
            return false;
        }
        if (*candidate == id) {
            found = &sample;
            return false;
        }
        return true;
    }, group);
    return found;
}

template <typename Visitor>
bool visit_world_entities(JNIEnv* env, GameVersion version, jobject world, WorldEntityFrame* frame, Visitor visitor) {
    if (frame) {
        return frame->visit(env, std::move(visitor));
    }
    if (!env || !world || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame locals(env, 8);
    if (!locals) {
        return false;
    }
    const auto world_type = checked_jni(env, env->GetObjectClass(world));
    EntityTraversal traversal;
    if (!world_type || !traversal.bind(env, version)) {
        return false;
    }
    const auto collection = read_entities(env, world_type, world, version);
    return collection && traversal.visit(env, collection, [&](jobject entity) {
        EntitySample sample(entity);
        return visitor(sample);
    });
}

inline bool WorldEntityFrame::capture(JNIEnv* env, GameVersion version, jobject world) {
    if (!env) {
        return false;
    }
    clear(env);
    const LocalFrame refs(env, 8);
    const auto world_type = refs && world ? checked_jni(env, env->GetObjectClass(world)) : nullptr;
    if (!world_type) {
        return false;
    }
    const bool legacy = version == GameVersion::legacy;
    const JniClassLookup lookup(env, world_type);
    const auto living_type = lookup.find(legacy ? "pr" : "bvi");
    if (!living_type) {
        return false;
    }
    const auto player_type = lookup.find(legacy ? "wn" : "coy");
    const auto armor_stand = lookup.find(legacy ? "um" : "cks");
    try {
        if (visit_world_entities(env, version, world, nullptr, [&](const EntitySample& sample) {
                EntityGroup group = EntityGroup::other;
                if (player_type && env->IsInstanceOf(sample.entity, player_type)) {
                    group = EntityGroup::players;
                } else if (env->IsInstanceOf(sample.entity, living_type)) {
                    if (armor_stand && env->IsInstanceOf(sample.entity, armor_stand)) {
                        return true;
                    }
                    group = EntityGroup::living;
                }
                auto& retained = entities_.emplace_back(nullptr, group);
                retained.entity = env->NewGlobalRef(sample.entity);
                return !clear_jni_error(env) && retained.entity;
            })) {
            return true;
        }
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    clear(env);
    return false;
}

inline void EntitySample::clear_derived(JNIEnv* env) noexcept {
    if (bounding_box_) {
        env->DeleteGlobalRef(std::exchange(bounding_box_, nullptr));
        box_minimum_.fill(unread_coordinate);
        box_maximum_.fill(unread_coordinate);
        dropped_corners_read_.fill(false);
    }
    if (vehicle_) {
        env->DeleteGlobalRef(std::exchange(vehicle_, nullptr));
    }
    if (scoreboard_) {
        env->DeleteGlobalRef(std::exchange(scoreboard_, nullptr));
    }
    below_name_score_.reset();
    const auto release_stack = [env](const auto& stack) {
        if (stack.item) {
            env->DeleteGlobalRef(stack.item);
        }
        if (stack.stack) {
            env->DeleteGlobalRef(stack.stack);
        }
    };
    release_stack(dropped_stack_);
    dropped_stack_ = {};
    if (main_stacks_) {
        for (const auto& stack : main_stacks_->stacks) {
            release_stack(stack);
        }
        main_stacks_.reset();
    }
    selected_empty_ = false;
    selected_slot_ = -1;
    first_weapon_slots_.fill(-2);
    for (auto& armor : armor_stacks_) {
        release_stack(armor.value);
        armor = {};
    }
    release_stack(offhand_stack_.value);
    offhand_stack_ = {};
    interpolated_yaw_ = interpolated_pitch_ = unread_float;
    interpolated_.fill(unread_coordinate);
}

inline void EntitySample::clear_references(JNIEnv* env) noexcept {
    clear_derived(env);
    if (inventory_) {
        env->DeleteGlobalRef(std::exchange(inventory_, nullptr));
    }
}

inline void WorldEntityFrame::clear_derived(JNIEnv* env) noexcept {
    if (!std::exchange(visited_, false)) {
        return;
    }
    for (auto& sample : entities_) {
        sample.clear_derived(env);
    }
}

inline void WorldEntityFrame::clear(JNIEnv* env) noexcept {
    if (!env) {
        return;
    }
    for (auto& sample : entities_) {
        sample.clear_references(env);
        if (sample.entity) {
            env->DeleteGlobalRef(sample.entity);
        }
    }
    entities_.clear();
    visited_ = false;
}

}
