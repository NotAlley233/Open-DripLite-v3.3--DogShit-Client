#include "trajectories_inputs.hpp"

#include "../player_inventory.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

bool finite_position(const TrajectoryPosition& position) {
    return std::all_of(position.begin(), position.end(), [](double axis) { return std::isfinite(axis); });
}

std::optional<TrajectoryPosition> read_position(JNIEnv* env, GameVersion version, jclass entity_type,
                                                jobject entity, float partial) {
    using namespace world_entities;

    const auto& profile = entity_profile(version);
    const auto position_field = profile.position_type
        ? get_field(env, entity_type, profile.position_field, profile.position_descriptor) : nullptr;
    const auto position = !profile.position_type ? entity : (position_field
        ? checked_jni(env, env->GetObjectField(entity, position_field)) : nullptr);
    const auto position_type = !profile.position_type ? entity_type : (position
        ? checked_jni(env, env->GetObjectClass(position)) : nullptr);
    CoordinateFields axes;
    TrajectoryPosition current;
    if (!position_type || !bind_axes(env, position_type, profile.current, axes) ||
        !read_axes(env, position, axes, current) || !finite_position(current)) {
        return std::nullopt;
    }

    TrajectoryPosition previous;
    if (!bind_axes(env, entity_type, profile.previous, axes) ||
        !read_axes(env, entity, axes, previous) || !finite_position(previous)) {
        return std::nullopt;
    }
    for (std::size_t axis = 0; axis < current.size(); ++axis) {
        current[axis] = previous[axis] + (current[axis] - previous[axis]) * static_cast<double>(partial);
    }
    return finite_position(current) ? std::optional(current) : std::nullopt;
}

std::optional<TrajectoryPose> read_player_pose(JNIEnv* env, GameVersion version, world_entities::EntitySample& player,
                                               std::optional<float> partial) {
    if (!env || !player.entity || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const auto player_type = checked_jni(env, env->GetObjectClass(player.entity));
    if (!player_type) {
        return std::nullopt;
    }
    const auto& profile = world_entities::entity_profile(version);
    const JniClassLookup lookup(env, player_type);
    const auto type = lookup.find(profile.entity_type);
    if (!type || !env->IsInstanceOf(player.entity, type)) {
        return std::nullopt;
    }
    const auto yaw = partial ? player.interpolated_yaw(env, version, lookup, type, *partial)
                             : player.body_yaw(env, version, type);
    const auto pitch = partial ? player.interpolated_pitch(env, version, type, *partial)
                               : player.body_pitch(env, version, type);
    const auto eye = player.eye_height(env, get_method(env, type, version == GameVersion::legacy ? "aS" : "cS", "()F"));
    if (!yaw || !pitch || !eye || !std::isfinite(*yaw) || !std::isfinite(*pitch) || !std::isfinite(*eye)) {
        return std::nullopt;
    }
    world_entities::Coordinates coordinates;
    TrajectoryPosition position;
    const bool sampled = partial
        ? coordinates.bind(env, lookup, type, profile) && player.interpolated(env, coordinates, *partial, position)
        : coordinates.bind_current(env, lookup, type, profile) && player.current(env, coordinates, position);
    return sampled && finite_position(position) ? std::optional(TrajectoryPose{position, *yaw, *pitch, *eye})
                                                : std::nullopt;
}

struct ProjectileTypes {
    jclass projectile;
    jclass arrow;
    jclass fireball;
    jclass throwable;

    std::optional<TrajectoryProjectileKind> kind(JNIEnv* env, world_entities::EntitySample& sample) const {
        const auto entity = sample.entity;
        if (arrow && env->IsInstanceOf(entity, arrow)) {
            return TrajectoryProjectileKind::arrow;
        }
        if (fireball && sample.is_fireball(env, fireball)) {
            return TrajectoryProjectileKind::fireball;
        }
        if (throwable && env->IsInstanceOf(entity, throwable)) {
            return TrajectoryProjectileKind::throwable;
        }
        return std::nullopt;
    }
};

}

std::optional<TrajectoryHeldItem> read_trajectory_item(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& sample) {
    const auto player = sample.entity;
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env, 16);
    if (!locals) {
        return std::nullopt;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto inventory = world_entities::PlayerInventoryView::read(env, version, client_type, sample);
    const auto held = inventory ? inventory->selected_stack() : std::nullopt;
    if (!held || !held->stack) {
        return std::nullopt;
    }

    TrajectoryHeldItem result{};
    result.id = held->id;
    if (result.id == (legacy ? 261 : 832)) {
        const auto remaining = world_entities::read_remaining_use_ticks(env, version, client_type, player, &sample);
        if (!remaining) {
            return std::nullopt;
        }
        result.remaining = *remaining;
        return result;
    }
    if (legacy) {
        const auto stack_type = checked_jni(env, env->GetObjectClass(held->stack));
        const auto metadata = stack_type ? get_method(env, stack_type, "i", "()I") : nullptr;
        if (!metadata) {
            return std::nullopt;
        }
        constexpr jint splash_mask = 1 << 14;
        result.splash = (env->CallIntMethod(held->stack, metadata) & splash_mask) != 0;
    } else {
        const auto splash_type = JniClassLookup(env, client_type).find("cyb");
        if (!splash_type) {
            return std::nullopt;
        }
        result.splash = env->IsInstanceOf(held->item, splash_type) == JNI_TRUE;
    }
    return clear_jni_error(env) ? std::nullopt : std::optional(result);
}

std::optional<TrajectoryPose> read_trajectory_pose(JNIEnv* env, GameVersion version, world_entities::EntitySample& player) {
    return read_player_pose(env, version, player, std::nullopt);
}

std::optional<TrajectoryPose> read_trajectory_draw_pose(
    JNIEnv* env, GameVersion version, world_entities::EntitySample& player, float partial) {
    return std::isfinite(partial) ? read_player_pose(env, version, player, partial) : std::nullopt;
}

std::optional<TrajectoryPosition> read_trajectory_interpolated_position(
    JNIEnv* env, GameVersion version, jobject entity, float partial) {
    if (!env || !entity || !std::isfinite(partial) || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const auto type = checked_jni(env, env->GetObjectClass(entity));
    return type ? read_position(env, version, type, entity, partial) : std::nullopt;
}

std::optional<TrajectoryPosition> read_trajectory_interpolated_position(
    JNIEnv* env, GameVersion version, jclass entity_type, world_entities::EntitySample& entity, float partial) {
    if (!std::isfinite(partial)) {
        return std::nullopt;
    }
    const LocalFrame locals(env);
    if (!locals) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, entity_type);
    world_entities::Coordinates coordinates;
    TrajectoryPosition position;
    if (!coordinates.bind(env, lookup, entity_type, world_entities::entity_profile(version)) ||
        !entity.interpolated(env, coordinates, partial, position) || !finite_position(position)) {
        return std::nullopt;
    }
    return position;
}

bool read_trajectory_projectiles(JNIEnv* env, GameVersion version, jclass client_type,
                                 bool arrows, bool fireballs, bool throwables,
                                 std::vector<TrajectoryProjectile>& out, world_entities::WorldEntityFrame& frame,
                                 const std::function<bool(int32_t)>& has_cached_path) {
    using namespace world_entities;

    out.clear();
    if (!arrows && !fireballs && !throwables) {
        return true;
    }
    if (!env || !client_type || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame locals(env, 24);
    if (!locals) {
        return false;
    }
    const bool legacy = version == GameVersion::legacy;
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    if (!entity_type) {
        return false;
    }
    const ProjectileTypes types{
        lookup.find(legacy ? "wv" : "cpr"),
        lookup.find(legacy ? "wq" : "cpf"),
        fireballs || !legacy ? lookup.find(profile.fireball_type) : nullptr,
        lookup.find(legacy ? "wy" : "cpz"),
    };
    const auto id = get_field(env, entity_type, legacy ? "c" : "p", "I");
    const auto on_ground = arrows ? get_field(env, entity_type, legacy ? "C" : "aD", "Z") : nullptr;
    const auto age = fireballs ? get_field(env, entity_type, legacy ? "W" : "af", "I") : nullptr;
    Coordinates coordinates;
    Velocities velocities;
    if (!id || (arrows && (!types.arrow || !on_ground)) ||
        (fireballs && (!types.fireball || !age)) || (throwables && !types.throwable) ||
        !coordinates.bind(env, lookup, entity_type, profile) || !velocities.bind(env, lookup, entity_type, profile)) {
        return false;
    }
    const auto append = [&](EntitySample& sample) {
        const auto entity = sample.entity;
        const auto kind = types.kind(env, sample);
        if (!kind) {
            return true;
        }
        const bool is_fireball = *kind == TrajectoryProjectileKind::fireball;
        const bool common = types.projectile ? env->IsInstanceOf(entity, types.projectile) == JNI_TRUE : !is_fireball;
        if (!common && !(is_fireball && fireballs)) {
            return true;
        }

        TrajectoryProjectile projectile{};
        const auto entity_id = sample.id(env, id);
        if (!entity_id) {
            return false;
        }
        projectile.id = *entity_id;
        projectile.kind = *kind;
        if (has_cached_path && has_cached_path(projectile.id)) {
            out.push_back(projectile);
            return true;
        }

        switch (*kind) {
        case TrajectoryProjectileKind::arrow:
            projectile.eligible = arrows && env->GetBooleanField(entity, on_ground) == JNI_FALSE;
            break;
        case TrajectoryProjectileKind::fireball:
            projectile.cache_ineligible = !fireballs || env->GetIntField(entity, age) > 4;
            projectile.eligible = fireballs && projectile.cache_ineligible;
            break;
        case TrajectoryProjectileKind::throwable:
            projectile.eligible = throwables;
            break;
        }
        if (clear_jni_error(env)) {
            return false;
        }

        if (projectile.eligible) {
            if (!sample.velocity(env, velocities, projectile.velocity)) {
                return false;
            }
            constexpr double max_speed = std::numeric_limits<float>::max();
            for (auto& axis : projectile.velocity) {
                if (!std::isfinite(axis) || std::abs(axis) > max_speed) {
                    return false;
                }
                axis = static_cast<float>(axis);
            }
            projectile.eligible = projectile.velocity != TrajectoryPosition{};
        }
        if (projectile.eligible &&
            (!sample.current(env, coordinates, projectile.position) || !finite_position(projectile.position))) {
            return false;
        }
        out.push_back(projectile);
        return true;
    };
    const bool sampled = frame.visit(env, append, EntityGroup::other);
    if (!sampled) {
        out.clear();
    }
    return sampled;
}

}
