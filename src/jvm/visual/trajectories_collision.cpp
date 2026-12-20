#include "../host_names.hpp"
#include "trajectories_collision.hpp"

#include "../world_entities.hpp"

#include <cmath>
#include <cstdint>
#include <limits>

namespace opendrip {
namespace {

using namespace world_entities;

constexpr std::array<TrajectoryPosition, 6> face_normals{{
    {0.0, -1.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, -1.0},
    {0.0, 0.0, 1.0}, {-1.0, 0.0, 0.0}, {1.0, 0.0, 0.0}
}};

jint block_coordinate(double coordinate) {
    const double floored = std::floor(coordinate);
    constexpr jint minimum = (std::numeric_limits<jint>::min)();
    constexpr jint maximum = (std::numeric_limits<jint>::max)();
    return floored >= minimum && floored <= maximum ? static_cast<jint>(floored) : minimum;
}

jobject enum_constant(JNIEnv* env, jclass type, const char* descriptor) {
    const auto field = checked_jni(env, host_get_static_field_id(env, type, "a", descriptor));
    return field ? checked_jni(env, env->GetStaticObjectField(type, field)) : nullptr;
}

}

bool TrajectoryBoundingBoxes::bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version,
                                   jfieldID legacy_hit_point) {
    env_ = env;
    const bool modern = version == GameVersion::modern;
    legacy_hit_point_ = modern ? nullptr : legacy_hit_point;
    const auto box_class = lookup.find(modern ? "faw" : "aug");
    if (!box_class || (!modern && !legacy_hit_point_)) {
        return false;
    }
    if (modern) {
        const auto optional = checked_jni(env_, host_find_class(env_, "java/util/Optional"));
        if (!optional) {
            return false;
        }
        optional_present_ = get_method(env_, optional, "isPresent", "()Z");
        optional_value_ = get_method(env_, optional, "get", "()Ljava/lang/Object;");
        if (!optional_present_ || !optional_value_) {
            return false;
        }
    }
    expand_ = get_method(env_, box_class, modern ? "c" : "b", modern ? "(DDD)Lfaw;" : "(DDD)Laug;");
    clip_ = modern ? get_method(env_, box_class, "b", "(Lfbb;Lfbb;)Ljava/util/Optional;")
                   : get_method(env_, box_class, "a", "(Laui;Laui;)Lauh;");
    contains_ = get_method(env_, box_class, modern ? "d" : "a", modern ? "(Lfbb;)Z" : "(Laui;)Z");
    return expand_ && clip_ && contains_ && bind_axes(env_, box_class, {"a", "b", "c"}, minimum_) &&
           bind_axes(env_, box_class, {"d", "e", "f"}, maximum_);
}

std::optional<jobject> TrajectoryBoundingBoxes::expand(jobject bounds, double margin) const {
    const auto box = env_->CallObjectMethod(bounds, expand_, margin, margin, margin);
    return clear_jni_error(env_) ? std::nullopt : std::optional<jobject>{box};
}

std::optional<jobject> TrajectoryBoundingBoxes::intersection(jobject box, jobject start, jobject end) const {
    const auto hit = env_->CallObjectMethod(box, clip_, start, end);
    if (clear_jni_error(env_)) {
        return std::nullopt;
    }
    jobject point = nullptr;
    if (hit && legacy_hit_point_) {
        point = env_->GetObjectField(hit, legacy_hit_point_);
    } else if (hit) {
        const auto present = env_->CallBooleanMethod(hit, optional_present_);
        if (clear_jni_error(env_)) {
            return std::nullopt;
        }
        if (present) {
            point = env_->CallObjectMethod(hit, optional_value_);
        }
    }
    return clear_jni_error(env_) ? std::nullopt : std::optional<jobject>{point};
}

std::optional<bool> TrajectoryBoundingBoxes::contains(jobject box, jobject point) const {
    const auto inside = env_->CallBooleanMethod(box, contains_, point);
    return clear_jni_error(env_) ? std::nullopt : std::optional<bool>{inside != JNI_FALSE};
}

bool TrajectoryBoundingBoxes::read(jobject box, TrajectoryBounds& bounds) const {
    return read_axes(env_, box, minimum_, bounds.minimum) && read_axes(env_, box, maximum_, bounds.maximum);
}

bool TrajectoryCollision::bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
                               WorldEntityFrame& entities) {
    if (!bind_block_ray(env, version, client_type, world, player)) {
        return false;
    }
    const auto world_type = checked_jni(env_, env_->GetObjectClass(world_));
    entities_ = &entities;
    failed_ = !(world_type && bind_world(client_type, world_type) && bind_entities(version, client_type));
    return !failed_;
}

bool TrajectoryCollision::bind_block_ray(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                                          jobject player) {
    *this = TrajectoryCollision{};
    if (!env || !client_type || !world || !player || env->ExceptionCheck()) {
        return false;
    }
    env_ = env;
    world_ = world;
    player_ = player;
    modern_ = version == GameVersion::modern;
    const auto world_type = checked_jni(env_, env_->GetObjectClass(world_));
    const JniClassLookup lookup(env_, client_type);
    const auto enum_type = checked_jni(env_, host_find_class(env_, "java/lang/Enum"));
    vector_class_ = lookup.find(modern_ ? "fbb" : "aui");
    const auto hit_type = lookup.find(modern_ ? "fax" : "auh");
    if (!world_type || !enum_type || !vector_class_ || !hit_type) {
        return false;
    }
    ordinal_ = get_method(env_, enum_type, "ordinal", "()I");
    vector_constructor_ = get_method(env_, vector_class_, "<init>", "(DDD)V");
    world_clip_ = get_method(env_, world_type, "a", modern_ ? "(Ldfr;)Lfax;" : "(Laui;Laui;)Lauh;");
    if (!ordinal_ || !vector_constructor_ || !world_clip_ ||
        !bind_axes(env_, vector_class_, modern_ ? Axes{"d", "e", "f"} : Axes{"a", "b", "c"}, vector_axes_)) {
        return false;
    }
    if (!modern_) {
        hit_type_field_ = get_field(env_, hit_type, "a", "Lauh$a;");
        hit_point_field_ = get_field(env_, hit_type, "c", "Laui;");
        failed_ = !hit_type_field_ || !hit_point_field_;
        return !failed_;
    }
    hit_type_method_ = get_method(env_, hit_type, "d", "()Lfaz$a;");
    hit_point_method_ = get_method(env_, hit_type, "g", "()Lfbb;");
    context_class_ = lookup.find("dfr");
    const auto block_clip = lookup.find("dfr$a");
    const auto fluid_clip = lookup.find("dfr$b");
    if (!hit_type_method_ || !hit_point_method_ || !context_class_ || !block_clip || !fluid_clip) {
        return false;
    }
    context_constructor_ = get_method(env_, context_class_, "<init>", "(Lfbb;Lfbb;Ldfr$a;Ldfr$b;Lbum;)V");
    collider_ = enum_constant(env_, block_clip, "Ldfr$a;");
    fluid_none_ = enum_constant(env_, fluid_clip, "Ldfr$b;");
    failed_ = !(context_constructor_ && collider_ && fluid_none_);
    return !failed_;
}

TrajectoryQueries TrajectoryCollision::queries() {
    return {
        this,
        [](void* context, const TrajectoryPosition& from, const TrajectoryPosition& to, double diameter) {
            return static_cast<TrajectoryCollision*>(context)->hit(from, to, diameter);
        },
        [](void* context, const TrajectoryPosition& position) {
            return static_cast<TrajectoryCollision*>(context)->water(position);
        }
    };
}

bool TrajectoryCollision::check() {
    if (clear_jni_error(env_)) {
        failed_ = true;
        return false;
    }
    return true;
}

bool TrajectoryCollision::bind_world(jclass client_type, jclass world_type) {
    const JniClassLookup lookup(env_, client_type);
    const auto hit_type = lookup.find(modern_ ? "fax" : "auh");
    cell_class_ = lookup.find(modern_ ? "ji" : "cj");
    const auto state_type = lookup.find(modern_ ? "dwy" : "alz");
    block_class_ = lookup.find(modern_ ? "djn" : "afh");
    if (!hit_type || !cell_class_ || !state_type || !block_class_) {
        return false;
    }
    cell_constructor_ = get_method(env_, cell_class_, "<init>", "(III)V");
    hit_cell_ = get_method(env_, hit_type, modern_ ? "b" : "a", modern_ ? "()Lji;" : "()Lcj;");
    const Axes cell_names = modern_ ? Axes{"u", "v", "w"} : Axes{"n", "o", "p"};
    for (std::size_t axis = 0; axis < cell_names.size(); ++axis) {
        cell_axes_[axis] = get_method(env_, cell_class_, cell_names[axis], "()I");
        if (!cell_axes_[axis]) {
            return false;
        }
    }
    block_state_ = get_method(env_, world_type, modern_ ? "a_" : "p", modern_ ? "(Lji;)Ldwy;" : "(Lcj;)Lalz;");
    state_block_ = get_method(env_, state_type, modern_ ? "b" : "c", modern_ ? "()Ldjn;" : "()Lafh;");
    if (!cell_constructor_ || !hit_cell_ || !block_state_ || !state_block_) {
        return false;
    }
    if (!modern_) {
        hit_face_field_ = get_field(env_, hit_type, "b", "Lcq;");
        block_id_ = checked_jni(env_, host_get_static_method_id(env_, block_class_, "a", "(Lafh;)I"));
        return hit_face_field_ && block_id_;
    }
    hit_face_method_ = get_method(env_, hit_type, "c", "()Ljn;");
    block_id_ = get_method(env_, block_class_, "v", "()Ljava/lang/String;");
    return hit_face_method_ && block_id_;
}

bool TrajectoryCollision::bind_entities(GameVersion version, jclass client_type) {
    const JniClassLookup lookup(env_, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_class = lookup.find(profile.entity_type);
    if (!entity_class) {
        return false;
    }
    entity_box_ = get_field(env_, entity_class, modern_ ? "aC" : "f", modern_ ? "Lfaw;" : "Laug;");
    entity_id_ = get_field(env_, entity_class, modern_ ? "p" : "c", "I");
    return entity_box_ && entity_id_ && boxes_.bind(env_, lookup, version, hit_point_field_) &&
           entity_coordinates_.bind_current(env_, lookup, entity_class, profile);
}

std::optional<TrajectoryHit> TrajectoryCollision::hit(const TrajectoryPosition& from, const TrajectoryPosition& to,
                                                      double diameter) {
    if (failed_) {
        return std::nullopt;
    }
    const LocalFrame frame(env_, 12);
    if (!frame) {
        failed_ = true;
        return std::nullopt;
    }
    const auto start = checked(env_->NewObject(vector_class_, vector_constructor_, from[0], from[1], from[2]));
    const auto end = checked(env_->NewObject(vector_class_, vector_constructor_, to[0], to[1], to[2]));
    if (!start || !end) {
        failed_ = true;
        return std::nullopt;
    }
    auto entity = entity_hit(start, end, to, diameter * 0.5);
    return entity || failed_ ? entity : block_hit(start, end);
}

std::optional<TrajectoryHit> TrajectoryCollision::entity_hit(jobject start, jobject end, const TrajectoryPosition& to,
                                                             double radius) {
    std::optional<TrajectoryHit> result;
    bool accepted = false;
    const bool completed = entities_->visit(env_, [&](EntitySample& entity) {
        if (env_->IsSameObject(entity.entity, player_)) {
            return true;
        }
        const auto bounds = entity.bounding_box(env_, entity_box_);
        if (!bounds) {
            return false;
        }
        if (!*bounds) {
            return true;
        }
        const auto box = boxes_.expand(*bounds, radius);
        if (!box) {
            return false;
        }
        if (!*box) {
            return true;
        }
        const auto point = boxes_.intersection(*box, start, end);
        if (!point) {
            return false;
        }
        const auto contains = *point ? std::optional<bool>(true) : boxes_.contains(*box, end);
        if (!contains) {
            return false;
        }
        if (!*contains) {
            return true;
        }
        accepted = true;
        result = read_entity_hit(entity, *bounds, *point, to);
        return false;
    }, EntityGroup::living);
    if (!completed && !accepted) {
        failed_ = true;
    }
    return result;
}

std::optional<TrajectoryHit> TrajectoryCollision::read_entity_hit(EntitySample& entity, jobject bounds, jobject point,
                                                                  const TrajectoryPosition& to) {
    const auto id = entity.id(env_, entity_id_);
    if (!id) {
        failed_ = true;
        return std::nullopt;
    }

    TrajectoryHit hit{};
    hit.entity_id = *id;
    hit.position = to;
    if (point) {
        TrajectoryPosition position;
        if (!read_axes(env_, point, vector_axes_, position)) {
            failed_ = true;
            return std::nullopt;
        }
        if (position != trajectory_missing_hit) {
            hit.position = position;
        }
    }
    TrajectoryPosition origin;
    TrajectoryBounds box;
    if (!entity.current(env_, entity_coordinates_, origin) || !boxes_.read(bounds, box)) {
        failed_ = true;
        return std::nullopt;
    }
    hit.entity_bounds = box;
    hit.entity_position = origin;
    return origin != trajectory_missing_hit ? std::optional(hit) : std::nullopt;
}

jobject TrajectoryCollision::clip_block(jobject start, jobject end) {
    jobject result;
    if (modern_) {
        const auto context = checked(env_->NewObject(context_class_, context_constructor_, start, end,
                                                     collider_, fluid_none_, player_));
        if (!context) {
            failed_ = true;
            return nullptr;
        }
        result = checked(env_->CallObjectMethod(world_, world_clip_, context));
    } else {
        result = checked(env_->CallObjectMethod(world_, world_clip_, start, end));
    }
    if (!result) {
        return nullptr;
    }
    const auto type = modern_ ? checked(env_->CallObjectMethod(result, hit_type_method_))
                              : checked(env_->GetObjectField(result, hit_type_field_));
    if (!type) {
        return nullptr;
    }
    const jint kind = env_->CallIntMethod(type, ordinal_);
    return check() && kind == 1 ? result : nullptr;
}

jobject TrajectoryCollision::block_point(jobject result) {
    return modern_ ? checked(env_->CallObjectMethod(result, hit_point_method_))
                   : checked(env_->GetObjectField(result, hit_point_field_));
}

std::optional<TrajectoryPosition> TrajectoryCollision::reclip_block(const TrajectoryPosition& from,
                                                                  const TrajectoryPosition& to) {
    if (failed_) {
        return std::nullopt;
    }
    const LocalFrame frame(env_, 8);
    if (!frame) {
        return std::nullopt;
    }
    const auto start = checked(env_->NewObject(vector_class_, vector_constructor_, from[0], from[1], from[2]));
    const auto end = checked(env_->NewObject(vector_class_, vector_constructor_, to[0], to[1], to[2]));
    const auto result = start && end ? clip_block(start, end) : nullptr;
    const auto point = result ? block_point(result) : nullptr;
    TrajectoryPosition position;
    return point && read_axes(env_, point, vector_axes_, position) ? std::optional(position) : std::nullopt;
}

std::optional<TrajectoryHit> TrajectoryCollision::block_hit(jobject start, jobject end) {
    const auto result = clip_block(start, end);
    if (!result) {
        return std::nullopt;
    }
    const auto point = block_point(result);
    const auto cell = checked(env_->CallObjectMethod(result, hit_cell_));
    const auto face = modern_ ? checked(env_->CallObjectMethod(result, hit_face_method_))
                              : checked(env_->GetObjectField(result, hit_face_field_));
    TrajectoryHit hit{};
    if (!point || !cell || !face || !read_axes(env_, point, vector_axes_, hit.position)) {
        failed_ = true;
        return std::nullopt;
    }
    TrajectoryBlockHit block{};
    for (std::size_t axis = 0; axis < block.cell.size(); ++axis) {
        block.cell[axis] = env_->CallIntMethod(cell, cell_axes_[axis]);
        if (!check()) {
            return std::nullopt;
        }
    }
    const jint side = env_->CallIntMethod(face, ordinal_);
    if (!check()) {
        return std::nullopt;
    }
    if (side >= 0 && static_cast<std::size_t>(side) < face_normals.size()) {
        block.normal = face_normals[static_cast<std::size_t>(side)];
    }
    hit.block = block;
    return hit;
}

bool TrajectoryCollision::water(const TrajectoryPosition& position) {
    if (failed_) {
        return false;
    }
    const LocalFrame frame(env_, 5);
    if (!frame) {
        failed_ = true;
        return false;
    }
    const auto cell = checked(env_->NewObject(cell_class_, cell_constructor_, block_coordinate(position[0]),
                                              block_coordinate(position[1]), block_coordinate(position[2])));
    if (!cell) {
        failed_ = true;
        return false;
    }
    const auto state = checked(env_->CallObjectMethod(world_, block_state_, cell));
    const auto block = state ? checked(env_->CallObjectMethod(state, state_block_)) : nullptr;
    if (!block) {
        return false;
    }
    if (!modern_) {
        const jint id = env_->CallStaticIntMethod(block_class_, block_id_, block);
        return check() && (id & ~1) == 8;
    }
    const auto description = static_cast<jstring>(checked(env_->CallObjectMethod(block, block_id_)));
    if (!description) {
        return false;
    }
    const jsize length = env_->GetStringLength(description);
    if (!check()) {
        return false;
    }
    const auto units = checked(env_->GetStringChars(description, nullptr));
    if (!units) {
        return false;
    }
    constexpr jsize prefix_length = 16;
    std::uint64_t key = 0x811c9dc5;
    for (jsize i = length >= prefix_length ? prefix_length : 0; i < length; ++i) {
        key = (key ^ units[i]) * 0x1000193;
    }
    env_->ReleaseStringChars(description, units);
    return key == 0xbd6e62f349c69a10;
}

}
